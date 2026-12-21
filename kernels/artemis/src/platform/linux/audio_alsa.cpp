// audio_alsa.cpp — Linux desktop ALSA backend for the Artemis compat engine.
//
// Structure mirrors the OpenSL (audio.cpp) and OHAudio/Apple backends:
//   * one decode-ahead feed thread fills each voice's SPSC PcmRing, so the
//     playback thread never decodes Vorbis;
//   * one PCM output thread per voice drains the ring into ALSA in
//     S16_LE interleaved stereo chunks (snd_pcm_writei supplies the pace);
//   * the writer applies the voice's gain/pan atomics and publishes a
//     presentation clock (written frames minus snd_pcm_delay) for PlaybackMs;
//   * retired voices are stopped and closed on a releaser thread so Stop() /
//     StopAll() never block the engine's frame thread on device teardown.
//
// The device is selected by ARTC_ALSA_DEVICE (default "default"). Opening is
// lazy: a voice that cannot open the device fails PlayStream loudly instead of
// pretending to play.
#include "audio/audio.h"
#include "audio/pcm_ring.h"
#include "audio/vorbis_stream.h"

#include <alsa/asoundlib.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "log/logger.h"
#include "pack/pack_manager.h"

namespace artc {

namespace {

constexpr size_t kChunkFrames = 1024;          // ALSA period (~21 ms at 48 kHz)
constexpr size_t kChunkSamples = kChunkFrames * 2;
constexpr size_t kDecodeFrames = 2048;         // per Vorbis read
constexpr size_t kDecodeSamples = kDecodeFrames * 2;
constexpr size_t kRingSamples = kDecodeSamples * 8;

const char *AlsaDevice() {
    const char *env = std::getenv("ARTC_ALSA_DEVICE");
    return env && *env ? env : "default";
}

float VolumeToGain(int vol1000) {
    if (vol1000 <= 0) return 0.0f;
    if (vol1000 >= 1000) return 1.0f;
    return static_cast<float>(vol1000) / 1000.0f;
}

struct Voice {
    std::string key;
    std::unique_ptr<PcmStream> source;
    int sample_rate = 0;
    uint64_t total_frames = 0;
    std::atomic<int> vol1000{1000};
    std::atomic<int> pan1000{0};
    std::atomic<uint64_t> submitted_frames{0};
    std::atomic<uint64_t> presented_frames{0};
    std::atomic<bool> finished{false};
    std::atomic<bool> started{false};   // output thread ran; clock is valid
    std::atomic<bool> running{true};
    std::atomic<bool> paused{false};
    std::atomic<bool> source_ended{false};
    PcmRing ring{kRingSamples};
    snd_pcm_t *pcm = nullptr;
    bool pcm_paused = false;            // hardware pause applied
    bool pcm_dropped = false;           // pause fallback discarded the buffer
    std::mutex state_mutex;
    std::condition_variable state_cv;
    std::mutex pcm_mutex;               // serializes PCM handle operations
    std::thread player;

    // Producer side: only the feed thread (or the one-shot prime before the
    // voice is published) may call this.
    size_t Feed() {
        int16_t scratch[kDecodeSamples];
        size_t produced = 0;
        while (ring.Space() >= kDecodeSamples && !source->Ended()) {
            const size_t frames = source->ReadStereo(scratch, kDecodeFrames);
            if (!frames) break;
            ring.Write(scratch, frames * 2);
            produced += frames * 2;
        }
        if (source->Ended()) source_ended.store(true, std::memory_order_release);
        return produced;
    }

    void UpdatePresentedLocked() {
        // Caller holds pcm_mutex. snd_pcm_delay is the frames still buffered
        // ahead of the speaker, so subtracting it yields the presentation clock.
        const uint64_t written = submitted_frames.load(std::memory_order_relaxed);
        snd_pcm_sframes_t delay = 0;
        if (pcm && snd_pcm_delay(pcm, &delay) == 0 && delay >= 0) {
            const uint64_t pending = static_cast<uint64_t>(delay);
            presented_frames.store(written > pending ? written - pending : 0,
                                   std::memory_order_release);
        }
    }

    void WaitWhilePaused(std::unique_lock<std::mutex> &pcm_lock) {
        pcm_lock.unlock();
        {
            std::unique_lock<std::mutex> lk(state_mutex);
            state_cv.wait(lk, [this] {
                return !running.load(std::memory_order_acquire) ||
                       !paused.load(std::memory_order_acquire);
            });
        }
        pcm_lock.lock();
    }

    // Returns false when the voice was stopped (or the device failed) while
    // writing this chunk.
    bool Write(const int16_t *samples, size_t frames) {
        size_t offset = 0;
        std::unique_lock<std::mutex> lk(pcm_mutex);
        while (offset < frames) {
            while (paused.load(std::memory_order_acquire) &&
                   running.load(std::memory_order_acquire)) {
                WaitWhilePaused(lk);
                UpdatePresentedLocked();
            }
            if (!running.load(std::memory_order_acquire) || !pcm) return false;
            if (pcm_dropped) {
                // Resume after a non-pausable device dropped its buffer.
                if (snd_pcm_prepare(pcm) < 0) return false;
                pcm_dropped = false;
            }
            const snd_pcm_sframes_t n = snd_pcm_writei(
                pcm, samples + offset * 2, static_cast<snd_pcm_uframes_t>(frames - offset));
            if (n < 0) {
                if (n == -EAGAIN) {
                    snd_pcm_wait(pcm, 100);
                    continue;
                }
                if (snd_pcm_recover(pcm, static_cast<int>(n), 1) < 0) {
                    Log(kLogError, std::string("audio: ALSA write failed: ") +
                                       snd_strerror(static_cast<int>(n)) + " (" + key + ")");
                    return false;
                }
                continue;
            }
            if (n == 0) {
                snd_pcm_wait(pcm, 100);
                continue;
            }
            offset += static_cast<size_t>(n);
            submitted_frames.fetch_add(static_cast<uint64_t>(n), std::memory_order_relaxed);
            UpdatePresentedLocked();
        }
        return true;
    }

    void FinishDrain() {
        std::lock_guard<std::mutex> lk(pcm_mutex);
        if (pcm) snd_pcm_drain(pcm);
        presented_frames.store(submitted_frames.load(std::memory_order_relaxed),
                               std::memory_order_release);
        finished.store(true, std::memory_order_release);
    }

    void PlayerLoop() {
        std::vector<int16_t> buf(kChunkSamples);
        for (;;) {
            {
                std::unique_lock<std::mutex> lk(state_mutex);
                state_cv.wait(lk, [this] {
                    if (!running.load(std::memory_order_acquire)) return true;
                    if (paused.load(std::memory_order_acquire)) return false;
                    return ring.Available() > 0 ||
                           source_ended.load(std::memory_order_acquire);
                });
                if (!running.load(std::memory_order_acquire)) break;
            }
            const size_t got = ring.Read(buf.data(), kChunkSamples) / 2;
            if (got == 0) {
                if (!source_ended.load(std::memory_order_acquire)) continue;
                FinishDrain();
                break;
            }
            size_t frames = got;
            if (got < kChunkFrames && source_ended.load(std::memory_order_acquire)) {
                // End of stream: pad the final partial chunk with silence.
                std::fill(buf.begin() + got * 2, buf.end(), 0);
                frames = kChunkFrames;
            }
            ApplyStereoPan(buf.data(), frames, pan1000.load(std::memory_order_relaxed));
            const float gain = VolumeToGain(vol1000.load(std::memory_order_relaxed));
            if (gain < 1.0f) {
                for (size_t i = 0; i < frames * 2; ++i)
                    buf[i] = static_cast<int16_t>(
                        std::lround(static_cast<float>(buf[i]) * gain));
            }
            if (!Write(buf.data(), frames)) {
                finished.store(true, std::memory_order_release);
                break;
            }
        }
    }

    void StartPlayer() {
        if (player.joinable()) return;
        started.store(true, std::memory_order_release);
        player = std::thread([this] { PlayerLoop(); });
    }

    void StopPlayer() {
        running.store(false, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lk(state_mutex);
        }
        state_cv.notify_all();
        if (player.joinable()) player.join();
        std::lock_guard<std::mutex> lk(pcm_mutex);
        if (pcm) {
            snd_pcm_drop(pcm);
            snd_pcm_close(pcm);
            pcm = nullptr;
        }
    }

    ~Voice() { StopPlayer(); }
};

bool OpenPcm(Voice &v) {
    const char *device = AlsaDevice();
    int err = snd_pcm_open(&v.pcm, device, SND_PCM_STREAM_PLAYBACK, 0);
    if (err < 0) {
        v.pcm = nullptr;
        Log(kLogError, std::string("audio: ALSA open ") + device + " failed: " +
                           snd_strerror(err));
        return false;
    }
    snd_pcm_hw_params_t *hw = nullptr;
    if (snd_pcm_hw_params_malloc(&hw) < 0 || !hw) {
        snd_pcm_close(v.pcm);
        v.pcm = nullptr;
        return false;
    }
    snd_pcm_hw_params_any(v.pcm, hw);
    snd_pcm_hw_params_set_access(v.pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
    snd_pcm_hw_params_set_format(v.pcm, hw, SND_PCM_FORMAT_S16_LE);
    snd_pcm_hw_params_set_channels(v.pcm, hw, 2);
    unsigned rate = static_cast<unsigned>(v.sample_rate);
    // The default PCM/plug converts to the hardware rate when needed.
    if (snd_pcm_hw_params_set_rate(v.pcm, hw, rate, 0) < 0) {
        snd_pcm_hw_params_set_rate_near(v.pcm, hw, &rate, nullptr);
        v.sample_rate = static_cast<int>(rate);
    }
    snd_pcm_uframes_t period = kChunkFrames;
    int dir = 0;
    snd_pcm_hw_params_set_period_size_near(v.pcm, hw, &period, &dir);
    snd_pcm_uframes_t buffer = period * 4;
    snd_pcm_hw_params_set_buffer_size_near(v.pcm, hw, &buffer);
    err = snd_pcm_hw_params(v.pcm, hw);
    snd_pcm_hw_params_free(hw);
    if (err < 0) {
        Log(kLogError, std::string("audio: ALSA hw_params failed: ") +
                           snd_strerror(err) + " (device=" + device + ")");
        snd_pcm_close(v.pcm);
        v.pcm = nullptr;
        return false;
    }
    if ((err = snd_pcm_prepare(v.pcm)) < 0) {
        Log(kLogError, std::string("audio: ALSA prepare failed: ") +
                           snd_strerror(err));
        snd_pcm_close(v.pcm);
        v.pcm = nullptr;
        return false;
    }
    return true;
}

} // namespace

struct Audio::Impl {
    PackManager *packs = nullptr;
    std::mutex mutex;
    std::map<std::string, std::shared_ptr<Voice>> voices;
    bool paused = false;

    std::thread feed;
    std::atomic<bool> feed_running{false};
    std::mutex feed_mutex;
    std::condition_variable feed_cv;

    std::mutex retire_mutex;
    std::condition_variable retire_ready;
    std::deque<std::shared_ptr<Voice>> retired;
    bool closing = false;
    std::thread releaser;

    Impl() : releaser([this] {
        for (;;) {
            std::shared_ptr<Voice> voice;
            {
                std::unique_lock<std::mutex> lock(retire_mutex);
                retire_ready.wait(lock, [this] {
                    return closing || !retired.empty();
                });
                if (retired.empty()) return;
                voice = retired.front();
                retired.pop_front();
            }
            // Joining the output thread waits at most one device period; keep
            // that off the engine's frame/input thread.
            voice->StopPlayer();
            voice.reset();
        }
    }) {}

    ~Impl() {
        {
            std::lock_guard<std::mutex> lock(retire_mutex);
            closing = true;
        }
        retire_ready.notify_one();
        releaser.join();
    }

    void FeedLoop() {
        while (feed_running.load(std::memory_order_relaxed)) {
            std::vector<std::shared_ptr<Voice>> snapshot;
            {
                std::lock_guard<std::mutex> lk(mutex);
                snapshot.reserve(voices.size());
                for (const auto &kv : voices) snapshot.push_back(kv.second);
            }
            bool produced = false;
            for (const auto &v : snapshot) {
                const size_t n = v->Feed();
                if (n) produced = true;
                if (n || v->source_ended.load(std::memory_order_acquire))
                    v->state_cv.notify_all();
            }
            if (!produced) {
                std::unique_lock<std::mutex> lk(feed_mutex);
                feed_cv.wait_for(lk, std::chrono::milliseconds(5));
            }
        }
    }

    void Retire(const std::shared_ptr<Voice> &voice) {
        if (!voice) return;
        {
            std::lock_guard<std::mutex> lock(retire_mutex);
            retired.push_back(voice);
        }
        retire_ready.notify_one();
    }
};

Audio::Audio() : impl_(new Impl) {}
Audio::~Audio() { Shutdown(); delete impl_; }

void Audio::Init(PackManager *packs) {
    impl_->packs = packs;
    if (impl_->feed_running.exchange(true)) return;
    impl_->feed = std::thread([this] { impl_->FeedLoop(); });
    Log(kLogInfo, std::string("audio: ALSA backend ready (device=") + AlsaDevice() + ")");
}

void Audio::Shutdown() {
    if (impl_->feed_running.exchange(false)) {
        impl_->feed_cv.notify_all();
        if (impl_->feed.joinable()) impl_->feed.join();
    }
    StopAll();
    impl_->packs = nullptr;
}

bool Audio::Play(const std::string &key, const std::string &file, bool loop, int vol) {
    auto source = std::make_unique<VorbisStream>();
    if (!impl_->packs || !source->Open(
            [this](const std::string &name, std::vector<uint8_t> &bytes) {
                return impl_->packs->Read(name, bytes);
            }, file, loop)) {
        Log(kLogWarn, "audio: cannot open Vorbis stream: " + file);
        return false;
    }
    return PlayStream(key, std::move(source), vol);
}

bool Audio::PlayStream(const std::string &key, std::unique_ptr<PcmStream> source, int vol) {
    if (!source) return false;
    auto voice = std::make_shared<Voice>();
    voice->key = key;
    voice->source = std::move(source);
    voice->sample_rate = voice->source->SampleRate();
    voice->total_frames = voice->source->FrameCount();
    voice->vol1000.store(std::clamp(vol, 0, 1000), std::memory_order_relaxed);
    if (!OpenPcm(*voice)) return false;

    // Prime the ring before the voice is visible to the feed thread and before
    // the output thread starts: race-free single-producer fill, no startup
    // underrun.
    voice->Feed();
    const uint64_t frames = voice->total_frames;
    {
        std::lock_guard<std::mutex> lk(impl_->mutex);
        auto it = impl_->voices.find(key);
        if (it != impl_->voices.end()) {
            impl_->Retire(it->second);
            impl_->voices.erase(it);
        }
        voice->paused.store(impl_->paused, std::memory_order_relaxed);
        if (!impl_->paused) voice->StartPlayer();
        impl_->voices[key] = voice;
    }
    Log(kLogInfo, "audio: play " + key + " [ALSA 2ch " +
                      std::to_string(voice->sample_rate) + "Hz " +
                      std::to_string(frames) + " frames] vol=" + std::to_string(vol));
    return true;
}

double Audio::PlaybackMs(const std::string &key) const {
    std::lock_guard<std::mutex> lk(impl_->mutex);
    const auto it = impl_->voices.find(key);
    if (it == impl_->voices.end() || !it->second) return -1;
    const Voice &v = *it->second;
    if (!v.started.load(std::memory_order_acquire)) return -1;  // never rendered
    return 1000.0 * static_cast<double>(v.presented_frames.load(std::memory_order_acquire)) /
           static_cast<double>(v.sample_rate > 0 ? v.sample_rate : 1);
}

void Audio::Stop(const std::string &key) {
    std::lock_guard<std::mutex> lk(impl_->mutex);
    auto it = impl_->voices.find(key);
    if (it == impl_->voices.end()) return;
    impl_->Retire(it->second);
    impl_->voices.erase(it);
}

bool Audio::IsPlaying(const std::string &key) const {
    std::lock_guard<std::mutex> lk(impl_->mutex);
    const auto it = impl_->voices.find(key);
    if (it == impl_->voices.end() || !it->second) return false;
    const Voice &v = *it->second;
    if (!v.finished.load(std::memory_order_acquire)) return true;
    // The device may still hold a queued tail: keep reporting playing until the
    // presentation clock passes the submitted frames (drain finishes it).
    return v.presented_frames.load(std::memory_order_acquire) <
           v.submitted_frames.load(std::memory_order_acquire);
}

void Audio::StopAll() {
    std::lock_guard<std::mutex> lk(impl_->mutex);
    for (auto &kv : impl_->voices) impl_->Retire(kv.second);
    impl_->voices.clear();
}

void Audio::SetVolume(const std::string &key, int vol) {
    std::lock_guard<std::mutex> lk(impl_->mutex);
    const auto it = impl_->voices.find(key);
    if (it == impl_->voices.end() || !it->second) return;
    it->second->vol1000.store(std::clamp(vol, 0, 1000), std::memory_order_relaxed);
}

void Audio::SetPan(const std::string &key, int pan) {
    std::lock_guard<std::mutex> lk(impl_->mutex);
    const auto it = impl_->voices.find(key);
    if (it != impl_->voices.end() && it->second)
        it->second->pan1000.store(std::clamp(pan, -1000, 1000), std::memory_order_relaxed);
}

void Audio::PauseAll() {
    std::lock_guard<std::mutex> lk(impl_->mutex);
    impl_->paused = true;
    for (auto &kv : impl_->voices) {
        const auto &v = kv.second;
        if (!v) continue;
        {
            std::lock_guard<std::mutex> state_lock(v->state_mutex);
            v->paused.store(true, std::memory_order_release);
        }
        v->state_cv.notify_all();
        std::lock_guard<std::mutex> pcm_lock(v->pcm_mutex);
        if (!v->pcm) continue;
        if (snd_pcm_pause(v->pcm, 1) == 0) {
            v->pcm_paused = true;
        } else {
            // Device does not support pause: drop buffered PCM and restart on
            // resume. Frames discarded were not heard, so the clock stays at
            // the presented position rather than claiming them as played.
            v->UpdatePresentedLocked();
            snd_pcm_drop(v->pcm);
            v->pcm_dropped = true;
            v->pcm_paused = false;
        }
    }
}

void Audio::ResumeAll() {
    std::lock_guard<std::mutex> lk(impl_->mutex);
    impl_->paused = false;
    for (auto &kv : impl_->voices) {
        const auto &v = kv.second;
        if (!v) continue;
        if (!v->started.load(std::memory_order_acquire)) {
            // Created while paused: start the output thread now.
            {
                std::lock_guard<std::mutex> state_lock(v->state_mutex);
                v->paused.store(false, std::memory_order_release);
            }
            v->StartPlayer();
            v->state_cv.notify_all();
            continue;
        }
        {
            std::lock_guard<std::mutex> pcm_lock(v->pcm_mutex);
            if (v->pcm && v->pcm_paused) {
                snd_pcm_pause(v->pcm, 0);
                v->pcm_paused = false;
            }
        }
        {
            std::lock_guard<std::mutex> state_lock(v->state_mutex);
            v->paused.store(false, std::memory_order_release);
        }
        v->state_cv.notify_all();
    }
}

} // namespace artc
