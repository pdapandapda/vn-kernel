// Switch (and any SDL3-hosted) audio backend for the Artemis compat runtime.
// Mirrors the Android decode-ahead design: a feed thread decodes Vorbis into a
// per-voice SPSC ring, while the SDL audio callback only mixes PCM.
#include "audio/audio.h"
#include "audio/pcm_ring.h"
#include "audio/vorbis_stream.h"

#ifdef ARTC_AUDIO_SDL3

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "log/logger.h"
#include "pack/pack_manager.h"

namespace artc {

namespace {
constexpr int kSampleRate = 44100;
constexpr size_t kChunkFrames = 2048;
constexpr size_t kRingSamples = kChunkFrames * 8 * 2; // interleaved int16
}

struct Audio::Impl {
    struct Voice {
        std::unique_ptr<PcmStream> source;
        PcmRing ring{kRingSamples};
        std::atomic<int> volume{1000};
        std::atomic<int> pan{0};
        std::atomic<int> ended{0};
        std::atomic<uint64_t> played_frames{0};
        int rate = kSampleRate;
    };

    PackManager* packs = nullptr;
    SDL_AudioStream* stream = nullptr;
    std::mutex voices_mutex;
    std::map<std::string, std::shared_ptr<Voice>> voices;
    std::atomic<bool> running{false};
    std::thread feed;
    std::mutex feed_mutex;
    std::condition_variable feed_cv;
    std::atomic<bool> paused{false};

    static void SDLCALL AudioCallback(void* userdata, SDL_AudioStream* stream,
                                      int additional_amount, int total_amount) {
        (void)total_amount;
        auto* impl = static_cast<Impl*>(userdata);
        int frames = additional_amount / (2 * (int)sizeof(int16_t));
        if (frames <= 0) return;

        std::vector<std::shared_ptr<Voice>> snapshot;
        {
            std::lock_guard<std::mutex> lk(impl->voices_mutex);
            for (auto& kv : impl->voices) snapshot.push_back(kv.second);
        }

        std::vector<int32_t> mix((size_t)frames * 2, 0);
        std::vector<int16_t> tmp((size_t)frames * 2);
        const bool paused = impl->paused.load(std::memory_order_relaxed);

        for (auto& v : snapshot) {
            std::fill(tmp.begin(), tmp.end(), 0);
            const size_t want = (size_t)frames * 2;
            size_t got = 0;
            if (!paused) {
                got = v->ring.Read(tmp.data(), want);
                // Pad with silence on underrun (already zeroed).
            }
            if (!paused) v->played_frames.fetch_add((uint64_t)frames, std::memory_order_relaxed);
            const double gain = v->volume.load(std::memory_order_relaxed) / 1000.0;
            const int pan = std::clamp(v->pan.load(std::memory_order_relaxed), -1000, 1000);
            const double ang = (pan / 1000.0 + 1.0) * 0.7853981633974483;
            const double gl = gain * std::cos(ang);
            const double gr = gain * std::sin(ang);
            for (int i = 0; i < frames; ++i) {
                mix[(size_t)i * 2] += (int32_t)std::lround(tmp[(size_t)i * 2] * gl);
                mix[(size_t)i * 2 + 1] += (int32_t)std::lround(tmp[(size_t)i * 2 + 1] * gr);
            }
            (void)got;
        }

        std::vector<int16_t> pcm((size_t)frames * 2);
        for (size_t i = 0; i < pcm.size(); ++i) {
            pcm[i] = (int16_t)std::clamp(mix[i], -32768, 32767);
        }
        SDL_PutAudioStreamData(stream, pcm.data(), (int)(pcm.size() * sizeof(int16_t)));
    }

    void FeedLoop() {
        while (running.load(std::memory_order_relaxed)) {
            bool did = false;
            std::vector<std::shared_ptr<Voice>> snapshot;
            {
                std::lock_guard<std::mutex> lk(voices_mutex);
                for (auto& kv : voices) snapshot.push_back(kv.second);
            }
            std::vector<int16_t> buf(kChunkFrames * 2);
            for (auto& v : snapshot) {
                if (v->ended.load(std::memory_order_relaxed)) continue;
                if (v->ring.Space() < kChunkFrames * 2) continue;
                const size_t got = v->source->ReadStereo(buf.data(), kChunkFrames);
                if (got > 0) {
                    v->ring.Write(buf.data(), got * 2);
                    did = true;
                }
                if (got == 0 || v->source->Ended()) {
                    if (v->source->Ended()) v->ended.store(1, std::memory_order_relaxed);
                }
            }
            if (!did) {
                std::unique_lock<std::mutex> lk(feed_mutex);
                feed_cv.wait_for(lk, std::chrono::milliseconds(2));
            }
        }
    }
};

Audio::Audio() : impl_(new Impl) {}
Audio::~Audio() { Shutdown(); delete impl_; }

void Audio::Init(PackManager* packs) {
    impl_->packs = packs;
    if (impl_->stream) return;
    SDL_InitSubSystem(SDL_INIT_AUDIO);
    SDL_AudioSpec spec;
    SDL_zero(spec);
    spec.format = SDL_AUDIO_S16;
    spec.channels = 2;
    spec.freq = kSampleRate;
    impl_->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec,
                                              &Impl::AudioCallback, impl_);
    if (!impl_->stream) {
        Log(kLogWarn, std::string("audio: SDL_OpenAudioDeviceStream failed: ") + SDL_GetError());
        return;
    }
    impl_->running.store(true, std::memory_order_relaxed);
    impl_->feed = std::thread([this] { impl_->FeedLoop(); });
    SDL_ResumeAudioStreamDevice(impl_->stream);
    Log(kLogInfo, "audio: SDL3 audio stream ready (44100Hz stereo S16)");
}

void Audio::Shutdown() {
    if (impl_->running.exchange(false)) {
        impl_->feed_cv.notify_all();
        if (impl_->feed.joinable()) impl_->feed.join();
    }
    if (impl_->stream) {
        SDL_PauseAudioStreamDevice(impl_->stream);
        SDL_DestroyAudioStream(impl_->stream);
        impl_->stream = nullptr;
    }
    impl_->voices.clear();
    impl_->packs = nullptr;
}

bool Audio::Play(const std::string& key, const std::string& file, bool loop, int vol) {
    if (!impl_->stream || !impl_->packs) return false;
    auto source = std::make_unique<VorbisStream>();
    if (!source->Open([this](const std::string& name, std::vector<uint8_t>& bytes) {
            return impl_->packs->Read(name, bytes);
        }, file, loop)) return false;
    return PlayStream(key, std::move(source), vol);
}

bool Audio::PlayStream(const std::string& key, std::unique_ptr<PcmStream> pcm, int vol) {
    if (!impl_->stream || !pcm) return false;
    auto v = std::make_shared<Impl::Voice>();
    v->source = std::move(pcm);
    v->volume.store(std::clamp(vol, 0, 1000), std::memory_order_relaxed);
    v->rate = v->source->SampleRate() > 0 ? v->source->SampleRate() : kSampleRate;
    {
        std::lock_guard<std::mutex> lk(impl_->voices_mutex);
        impl_->voices[key] = v;
    }
    impl_->feed_cv.notify_all();
    Log(kLogInfo, "audio: play stream " + key);
    return true;
}

double Audio::PlaybackMs(const std::string& key) const {
    std::lock_guard<std::mutex> lk(impl_->voices_mutex);
    auto it = impl_->voices.find(key);
    if (it == impl_->voices.end()) return -1;
    const uint64_t frames = it->second->played_frames.load(std::memory_order_relaxed);
    return 1000.0 * (double)frames / (double)kSampleRate;
}

void Audio::Stop(const std::string& key) {
    {
        std::lock_guard<std::mutex> lk(impl_->voices_mutex);
        impl_->voices.erase(key);
    }
    impl_->feed_cv.notify_all();
}

void Audio::StopAll() {
    {
        std::lock_guard<std::mutex> lk(impl_->voices_mutex);
        impl_->voices.clear();
    }
    impl_->feed_cv.notify_all();
}

bool Audio::IsPlaying(const std::string& key) const {
    std::lock_guard<std::mutex> lk(impl_->voices_mutex);
    auto it = impl_->voices.find(key);
    if (it == impl_->voices.end()) return false;
    auto& v = *it->second;
    return !v.ended.load(std::memory_order_relaxed) || v.ring.Available() > 0;
}

void Audio::SetVolume(const std::string& key, int vol) {
    std::lock_guard<std::mutex> lk(impl_->voices_mutex);
    auto it = impl_->voices.find(key);
    if (it != impl_->voices.end())
        it->second->volume.store(std::clamp(vol, 0, 1000), std::memory_order_relaxed);
}

void Audio::SetPan(const std::string& key, int pan) {
    std::lock_guard<std::mutex> lk(impl_->voices_mutex);
    auto it = impl_->voices.find(key);
    if (it != impl_->voices.end())
        it->second->pan.store(std::clamp(pan, -1000, 1000), std::memory_order_relaxed);
}

void Audio::PauseAll() { impl_->paused.store(true, std::memory_order_relaxed); }
void Audio::ResumeAll() { impl_->paused.store(false, std::memory_order_relaxed); }

} // namespace artc

#endif // ARTC_AUDIO_SDL3
