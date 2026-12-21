#include "movie.h"
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MOVIE_OUT_RATE 44100

struct Movie {
    AVFormatContext *fmt;
    AVCodecContext *vctx, *actx;
    int vstream, astream;
    AVStream *vs, *as;
    AVPacket *pkt;
    AVFrame *frame;
    struct SwsContext *sws;
    int w, h;
    unsigned char *rgba;
    int video_eof;
    int flush_sent;
    double last_pts;
    double vpts0;
    int vpts_set;
    double duration;
    int16_t *pcm;
    int pcm_frames;
    int audio_ready;
};

static char *av_err(int e, char *buf, size_t n) {
    av_strerror(e, buf, n);
    buf[n ? n - 1 : 0] = 0;
    return buf;
}

static int open_decoder(AVFormatContext *fmt, int idx, AVCodecContext **out) {
    AVStream *st = fmt->streams[idx];
    const AVCodec *dec = avcodec_find_decoder(st->codecpar->codec_id);
    if (!dec) return 0;
    AVCodecContext *ctx = avcodec_alloc_context3(dec);
    if (!ctx) return 0;
    if (avcodec_parameters_to_context(ctx, st->codecpar) < 0 ||
        avcodec_open2(ctx, dec, NULL) < 0) {
        avcodec_free_context(&ctx);
        return 0;
    }
    *out = ctx;
    return 1;
}

Movie *movie_open(const char *path, char *err, size_t errsz) {
    if (err && errsz) err[0] = 0;
    if (!path || !*path) return NULL;
    Movie *m = (Movie *)calloc(1, sizeof(*m));
    if (!m) return NULL;
    m->vstream = m->astream = -1;
    int r = avformat_open_input(&m->fmt, path, NULL, NULL);
    if (r < 0) {
        if (err && errsz) { char b[128]; av_err(r, b, sizeof(b)); snprintf(err, errsz, "open: %s", b); }
        free(m); return NULL;
    }
    r = avformat_find_stream_info(m->fmt, NULL);
    if (r < 0) {
        if (err && errsz) { char b[128]; av_err(r, b, sizeof(b)); snprintf(err, errsz, "stream info: %s", b); }
        movie_close(m); return NULL;
    }
    m->vstream = av_find_best_stream(m->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    m->astream = av_find_best_stream(m->fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (m->vstream < 0) {
        if (err && errsz) snprintf(err, errsz, "no video stream");
        movie_close(m); return NULL;
    }
    if (!open_decoder(m->fmt, m->vstream, &m->vctx)) {
        if (err && errsz) snprintf(err, errsz, "video decoder unavailable");
        movie_close(m); return NULL;
    }
    m->vs = m->fmt->streams[m->vstream];
    m->w = m->vctx->width > 0 ? m->vctx->width : m->vs->codecpar->width;
    m->h = m->vctx->height > 0 ? m->vctx->height : m->vs->codecpar->height;
    if (m->w <= 0 || m->h <= 0 || m->w > 4096 || m->h > 4096) {
        if (err && errsz) snprintf(err, errsz, "bad video size %dx%d", m->w, m->h);
        movie_close(m); return NULL;
    }
    m->rgba = (unsigned char *)malloc((size_t)m->w * (size_t)m->h * 4u);
    m->pkt = av_packet_alloc();
    m->frame = av_frame_alloc();
    if (!m->rgba || !m->pkt || !m->frame) {
        if (err && errsz) snprintf(err, errsz, "out of memory");
        movie_close(m); return NULL;
    }
    if (m->astream >= 0) {
        m->as = m->fmt->streams[m->astream];
        if (!open_decoder(m->fmt, m->astream, &m->actx)) m->astream = -1;
    }
    if (m->fmt->duration != AV_NOPTS_VALUE && m->fmt->duration > 0)
        m->duration = (double)m->fmt->duration / (double)AV_TIME_BASE;
    return m;
}

void movie_close(Movie *m) {
    if (!m) return;
    if (m->sws) sws_freeContext(m->sws);
    if (m->pkt) av_packet_free(&m->pkt);
    if (m->frame) av_frame_free(&m->frame);
    if (m->vctx) avcodec_free_context(&m->vctx);
    if (m->actx) avcodec_free_context(&m->actx);
    if (m->fmt) avformat_close_input(&m->fmt);
    free(m->rgba);
    free(m->pcm);
    free(m);
}

int movie_width(const Movie *m) { return m ? m->w : 0; }
int movie_height(const Movie *m) { return m ? m->h : 0; }
double movie_duration(const Movie *m) { return m ? m->duration : 0; }
const unsigned char *movie_video_rgba(const Movie *m) { return m ? m->rgba : NULL; }
const int16_t *movie_audio_data(const Movie *m, int *frames) {
    if (frames) *frames = m ? m->pcm_frames : 0;
    return m ? m->pcm : NULL;
}

/* ---- audio pass: decode everything to 44.1k stereo s16 ---------------- */
int movie_audio_prepare(Movie *m) {
    if (!m || m->astream < 0 || !m->actx) return 0;
    if (m->audio_ready) return m->pcm_frames;
    m->audio_ready = 1;
    SwrContext *swr = NULL;
    AVChannelLayout out_ch = AV_CHANNEL_LAYOUT_STEREO;
    int cap = 0;
    size_t frames = 0;
    AVPacket *pkt = av_packet_alloc();
    AVFrame *fr = av_frame_alloc();
    if (!pkt || !fr) { if (pkt) av_packet_free(&pkt); if (fr) av_frame_free(&fr); return 0; }
    int got_swr = 0;
    for (;;) {
        int r = av_read_frame(m->fmt, pkt);
        if (r < 0) break;
        if (pkt->stream_index == m->astream) {
            if (avcodec_send_packet(m->actx, pkt) >= 0) {
                while (avcodec_receive_frame(m->actx, fr) == 0) {
                    if (!got_swr) {
                        int sr = swr_alloc_set_opts2(&swr, &out_ch, AV_SAMPLE_FMT_S16, MOVIE_OUT_RATE,
                                                     &fr->ch_layout, (enum AVSampleFormat)fr->format,
                                                     fr->sample_rate, 0, NULL);
                        if (sr < 0 || !swr || swr_init(swr) < 0) goto done;
                        got_swr = 1;
                    }
                    int maxs = (int)av_rescale_rnd(swr_get_delay(swr, fr->sample_rate) + fr->nb_samples,
                                                   MOVIE_OUT_RATE, fr->sample_rate, AV_ROUND_UP) + 16;
                    if (frames + (size_t)maxs + 1 > (size_t)cap) {
                        int nc = cap ? cap * 2 : (int)(MOVIE_OUT_RATE * 2);
                        while (nc < (int)frames + maxs + 1) nc *= 2;
                        int16_t *np = (int16_t *)realloc(m->pcm, (size_t)nc * 2u * sizeof(int16_t));
                        if (!np) goto done;
                        m->pcm = np; cap = nc;
                    }
                    uint8_t *outp = (uint8_t *)(m->pcm + frames * 2);
                    int got = swr_convert(swr, &outp, maxs,
                                          (const uint8_t **)fr->extended_data, fr->nb_samples);
                    if (got > 0) frames += (size_t)got;
                    av_frame_unref(fr);
                }
            }
        }
        av_packet_unref(pkt);
    }
    /* flush audio decoder */
    avcodec_send_packet(m->actx, NULL);
    while (avcodec_receive_frame(m->actx, fr) == 0) {
        if (!got_swr) {
            int sr = swr_alloc_set_opts2(&swr, &out_ch, AV_SAMPLE_FMT_S16, MOVIE_OUT_RATE,
                                         &fr->ch_layout, (enum AVSampleFormat)fr->format,
                                         fr->sample_rate, 0, NULL);
            if (sr < 0 || !swr || swr_init(swr) < 0) { av_frame_unref(fr); break; }
            got_swr = 1;
        }
        int maxs = (int)av_rescale_rnd(fr->nb_samples, MOVIE_OUT_RATE, fr->sample_rate, AV_ROUND_UP) + 16;
        if (frames + (size_t)maxs + 1 > (size_t)cap) {
            int nc = cap ? cap * 2 : (int)(MOVIE_OUT_RATE * 2);
            while (nc < (int)frames + maxs + 1) nc *= 2;
            int16_t *np = (int16_t *)realloc(m->pcm, (size_t)nc * 2u * sizeof(int16_t));
            if (!np) { av_frame_unref(fr); break; }
            m->pcm = np; cap = nc;
        }
        uint8_t *outp = (uint8_t *)(m->pcm + frames * 2);
        int got = swr_convert(swr, &outp, maxs, (const uint8_t **)fr->extended_data, fr->nb_samples);
        if (got > 0) frames += (size_t)got;
        av_frame_unref(fr);
    }
    if (got_swr) {
        for (;;) {
            if (frames + 4096 + 1 > (size_t)cap) {
                int nc = cap ? cap * 2 : (int)(MOVIE_OUT_RATE * 2);
                while (nc < (int)frames + 4097) nc *= 2;
                int16_t *np = (int16_t *)realloc(m->pcm, (size_t)nc * 2u * sizeof(int16_t));
                if (!np) break;
                m->pcm = np; cap = nc;
            }
            uint8_t *outp = (uint8_t *)(m->pcm + frames * 2);
            int got = swr_convert(swr, &outp, 4096, NULL, 0);
            if (got <= 0) break;
            frames += (size_t)got;
        }
    }
done:
    if (swr) swr_free(&swr);
    av_packet_free(&pkt);
    av_frame_free(&fr);
    m->pcm_frames = (int)frames;
    /* rewind for video playback pass */
    if (av_seek_frame(m->fmt, m->vstream, 0, AVSEEK_FLAG_BACKWARD) < 0)
        avformat_seek_file(m->fmt, -1, INT64_MIN, 0, INT64_MAX, AVSEEK_FLAG_BACKWARD);
    avcodec_flush_buffers(m->vctx);
    if (m->actx) avcodec_flush_buffers(m->actx);
    m->video_eof = 0;
    m->flush_sent = 0;
    m->last_pts = -1.0;
    m->vpts_set = 0;
    m->vpts0 = 0.0;
    return m->pcm_frames;
}

/* ---- video pass ------------------------------------------------------- */
int movie_video_next(Movie *m, double *pts) {
    if (!m || !m->vctx) return -1;
    if (m->video_eof) return 0;
    for (;;) {
        int r = avcodec_receive_frame(m->vctx, m->frame);
        if (r == 0) {
            if (!m->sws) {
                m->sws = sws_getContext(m->w, m->h, (enum AVPixelFormat)m->frame->format,
                                        m->w, m->h, AV_PIX_FMT_RGBA,
                                        SWS_BILINEAR, NULL, NULL, NULL);
                if (!m->sws) { av_frame_unref(m->frame); return -1; }
            }
            uint8_t *dst[4] = { m->rgba, NULL, NULL, NULL };
            int dstls[4] = { m->w * 4, 0, 0, 0 };
            sws_scale(m->sws, (const uint8_t *const *)m->frame->data,
                      m->frame->linesize, 0, m->h, dst, dstls);
            int64_t ts = m->frame->best_effort_timestamp;
            if (ts == AV_NOPTS_VALUE) ts = m->frame->pts;
            double p;
            if (ts != AV_NOPTS_VALUE)
                p = (double)ts * av_q2d(m->vs->time_base);
            else
                p = m->last_pts < 0 ? 0.0 : m->last_pts + 1.0 / 60.0;
            if (!m->vpts_set) { m->vpts0 = p; m->vpts_set = 1; }
            p -= m->vpts0;
            if (p < 0) p = 0;
            m->last_pts = p;
            av_frame_unref(m->frame);
            if (pts) *pts = p;
            return 1;
        }
        if (r == AVERROR_EOF) { m->video_eof = 1; return 0; }
        if (r != AVERROR(EAGAIN)) { m->video_eof = 1; return -1; }
        if (m->flush_sent) { m->video_eof = 1; return 0; }
        /* need more input */
        for (;;) {
            int pr = av_read_frame(m->fmt, m->pkt);
            if (pr < 0) {
                avcodec_send_packet(m->vctx, NULL);
                m->flush_sent = 1;
                break;
            }
            if (m->pkt->stream_index == m->vstream) {
                int sr = avcodec_send_packet(m->vctx, m->pkt);
                av_packet_unref(m->pkt);
                if (sr == 0 || sr == AVERROR(EAGAIN)) break;
                continue;
            }
            av_packet_unref(m->pkt);
        }
    }
}
