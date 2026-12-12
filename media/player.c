#include "media.h"
#include <string.h>
#include <stdlib.h>
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswresample/swresample.h>

// Convert ahead of the presentation deadline. The decoder reuses AVFrame storage.
#define BUFFERED 2
struct picture {
    int64_t pts;
    _Alignas(64) uint32_t pixels[WIDTH * HEIGHT];
};
static struct picture queue[BUFFERED];

struct track {
    AVFormatContext *demux;
    AVIOContext *io;
    AVCodecContext *codec;
    AVPacket *packet;
    AVFrame *frame;
    AVStream *stream;
    int pos;
    bool draining, ended;
};
static struct {
    struct track video, audio;
    SwrContext *resample;
    uint8_t *bytes;
    uint32_t *pixels;
    int length, periods, played;
    int16_t pcm[8192 * 2];
    int pending, frames, shown;
    unsigned head, ready;
    int64_t epoch, last_advance, wall_start;
    int64_t last_pts, last_present, dropping_since, jitter, peak;
    int64_t origin, next_pts, silence;
    int64_t sync_sum, sync_peak;
    unsigned sync_count;
    bool sound, done;
} movie;

static int read_mp4(void *opaque, uint8_t *dest, int size) {
    struct track *t = opaque;
    int left = movie.length - t->pos;
    if (left <= 0) return AVERROR_EOF;
    if (size > left) size = left;
    memcpy(dest,movie.bytes+t->pos,size);
    t->pos += size;
    return size;
}

static int64_t seek_mp4(void *opaque, int64_t offset, int origin) {
    struct track *t = opaque;
    origin &= ~AVSEEK_FORCE;
    if (origin == AVSEEK_SIZE) return movie.length;
    if (offset > movie.length || offset < -movie.length) return -1;
    if (origin == SEEK_CUR) offset += t->pos;
    else if (origin == SEEK_END) offset += movie.length;
    else if (origin != SEEK_SET) return -1;
    if (offset < 0 || offset > movie.length) return -1;
    return t->pos = offset;
}

static void release_track(struct track *t) {
    av_frame_free(&t->frame);
    av_packet_free(&t->packet);
    avcodec_free_context(&t->codec);
    avformat_close_input(&t->demux);
    if (t->io) av_freep(&t->io->buffer);
    avio_context_free(&t->io);
}

// Independent cursors keep the audio queue full even when MP4 chunks are not interleaved.
static int open_track(struct track *t, enum AVMediaType type) {
    t->demux = avformat_alloc_context();
    uint8_t *buf = av_malloc(32768);
    if (!buf) return -1;
    t->io = avio_alloc_context(buf,32768,0,t,read_mp4,NULL,seek_mp4);
    if (!t->io) { av_free(buf); return -1; }
    if (!t->demux) return -1;
    t->demux->pb = t->io;
    t->demux->flags |= AVFMT_FLAG_CUSTOM_IO;
    int rc = avformat_open_input(&t->demux,NULL,av_find_input_format("mov"),NULL);
    if (rc < 0) return rc;
    for (unsigned i=0; i<t->demux->nb_streams; i++) {
        AVStream *stream = t->demux->streams[i];
        if (stream->codecpar->codec_type == type && !t->stream) t->stream = stream;
        else stream->discard = AVDISCARD_ALL;
    }
    if (!t->stream) return AVERROR_STREAM_NOT_FOUND;
    AVCodecParameters *par = t->stream->codecpar;
    const AVCodec *codec = avcodec_find_decoder(par->codec_id);
    if (!codec) return AVERROR_DECODER_NOT_FOUND;
    t->codec = avcodec_alloc_context3(codec);
    t->packet = av_packet_alloc();
    t->frame = av_frame_alloc();
    if (!t->codec || !t->packet || !t->frame) return -1;
    rc = avcodec_parameters_to_context(t->codec, par);
    if (rc < 0) return rc;
    t->codec->max_pixels = 1920*1080;
    t->codec->thread_count = 1;
    return avcodec_open2(t->codec,codec,NULL);
}

static int decode(struct track *t) {
    if (t->ended) return 0;
    while (!cancelled()) {
        int rc = avcodec_receive_frame(t->codec,t->frame);
        if (rc == 0) return 1;
        if (rc == AVERROR_EOF) { t->ended = true; return 0; }
        if (rc != AVERROR(EAGAIN) || t->draining) return rc;
        for (;;) {
            rc = av_read_frame(t->demux,t->packet);
            if (rc == AVERROR_EOF) {
                t->draining = true;
                rc = avcodec_send_packet(t->codec,NULL);
                break;
            }
            if (rc < 0) return rc;
            if (t->packet->stream_index == t->stream->index) {
                rc = avcodec_send_packet(t->codec,t->packet);
                av_packet_unref(t->packet);
                break;
            }
            av_packet_unref(t->packet);
        }
        if (rc < 0) return rc;
    }
    return 0;
}

static inline unsigned clamp(int c) {
    return (unsigned)c <= 255 ? (unsigned)c : (c < 0 ? 0 : 255);
}

static int draw(AVFrame *frame, uint32_t *dest) {
    if (frame->format != AV_PIX_FMT_YUV420P && frame->format != AV_PIX_FMT_YUVJ420P)
        return -1;
    int w = frame->width, h = frame->height;
    if (w <= 0 || h <= 0) return -1;
    int width = WIDTH, height = HEIGHT;
    if (w*HEIGHT > h*WIDTH) height = WIDTH*h/w;
    else width = HEIGHT*w/h;
    if (!width || !height) return -1;
    if (width != WIDTH || height != HEIGHT)
        memset(dest, 0, WIDTH * HEIGHT * sizeof *dest);
    int source[WIDTH];
    for (int x=0;x<width;x++) source[x] = x*w/width;
    for (int y=0;y<height;y++) {
        int row = y*h/height;
        uint32_t *pixel = dest + (y+(HEIGHT-height)/2)*WIDTH + (WIDTH-width)/2;
        if (y && row == (y-1)*h/height) {
            memcpy(pixel, pixel-WIDTH, width * sizeof *pixel);
            continue;
        }
        const uint8_t *luma = frame->data[0]+row*frame->linesize[0];
        const uint8_t *cb = frame->data[1]+(row/2)*frame->linesize[1];
        const uint8_t *cr = frame->data[2]+(row/2)*frame->linesize[2];
        for (int x=0;x<width;x++) {
            int sx = source[x];
            int l = 298*(luma[sx]-16)+128, u = cb[sx/2]-128, v = cr[sx/2]-128;
            pixel[x] = (clamp((l+409*v)>>8)<<16) |
                       (clamp((l-100*u-208*v)>>8)<<8) | clamp((l+516*u)>>8);
        }
    }
    return 0;
}

static int64_t now_us(void) { return ticks() / 10; }

static int64_t start_us(const AVStream *stream) {
    return stream->start_time == AV_NOPTS_VALUE ? 0 :
        av_rescale_q(stream->start_time, stream->time_base, AV_TIME_BASE_Q);
}

static int prepare_picture(void) {
    struct track *v = &movie.video;
    int rc = decode(v);
    if (rc <= 0) {
        if (rc < 0) report("[播放] 解码失败 %d", rc);
        return rc;
    }
    AVFrame *f = v->frame;
    AVStream *stream = v->stream;
    int64_t pts = f->best_effort_timestamp;
    struct picture *picture = &queue[(movie.head + movie.ready) % BUFFERED];
    picture->pts = pts == AV_NOPTS_VALUE ? movie.next_pts :
        av_rescale_q(pts, stream->time_base, AV_TIME_BASE_Q) - movie.origin;
    int64_t duration = av_rescale_q(f->duration, stream->time_base, AV_TIME_BASE_Q);
    if (duration <= 0 && stream->avg_frame_rate.num > 0 && stream->avg_frame_rate.den > 0)
        duration = av_rescale_q(1, av_inv_q(stream->avg_frame_rate), AV_TIME_BASE_Q);
    movie.next_pts = picture->pts + (duration > 0 ? duration : 40000);
    if (draw(f, picture->pixels)) {
        report("[播放] 不支持的像素格式。");
        return -1;
    }
    movie.ready++;
    return 1;
}

static int64_t audio_us(int periods) {
    return (int64_t)periods * PERIOD * 1000000 / 48000;
}

// Used descriptors measure audio accepted by the device, not audio queued by the guest.
static bool sync_audio(void) {
    int played = sound_progress();
    if (played < 0) return false;
    int64_t now = now_us();
    if (played != movie.played) {
        movie.played = played;
        movie.last_advance = now;
        int64_t drift = now - movie.epoch - audio_us(played);
        // Follow batching jitter gently, but re-anchor immediately after an underrun.
        if (drift > audio_us(2) || drift < -audio_us(2)) movie.epoch += drift;
        else if (drift > audio_us(1)) movie.epoch += 500;
        else if (drift < -audio_us(1)) movie.epoch -= 500;
    } else if (movie.periods > played) {
        if (now - movie.last_advance > 500000) return false;
        // Do not extrapolate past the next period while the device is stalled.
        int64_t limit = now - audio_us(played + 1);
        if (movie.epoch < limit) movie.epoch = limit;
    }
    return true;
}

static int audio_fill(int target) {
    struct track *t = &movie.audio;
    while (movie.periods - movie.played < target && !cancelled()) {
        if (movie.silence && movie.pending < PERIOD) {
            int n = PERIOD - movie.pending;
            if (movie.silence < n) n = (int)movie.silence;
            memset(movie.pcm + movie.pending*2, 0, n*4);
            movie.pending += n;
            movie.silence -= n;
        }
        if (movie.pending < PERIOD && !t->ended) {
            int rc = decode(t);
            if (rc < 0) return rc;
            AVFrame *f = t->frame;
            if (!movie.resample && rc) {
                AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
                if (swr_alloc_set_opts2(&movie.resample,&stereo,AV_SAMPLE_FMT_S16,48000,
                        &f->ch_layout,f->format,f->sample_rate,0,NULL) < 0 ||
                    swr_init(movie.resample) < 0) return -1;
            }
            if (movie.resample) {
                uint8_t *to = (uint8_t *)(movie.pcm + movie.pending*2);
                int n = swr_convert(movie.resample,&to,8192-movie.pending,
                    rc ? (const uint8_t **)f->extended_data : NULL,rc ? f->nb_samples : 0);
                if (n < 0) return n;
                movie.pending += n;
            }
            continue;
        }
        if (!movie.pending) break;
        if (movie.pending < PERIOD)
            memset(movie.pcm+movie.pending*2,0,(PERIOD-movie.pending)*4);
        if (!sound_push(movie.pcm)) return -1;
        movie.periods++;
        movie.pending = movie.pending > PERIOD ? movie.pending-PERIOD : 0;
        memmove(movie.pcm,movie.pcm+PERIOD*2,movie.pending*4);
    }
    return 0;
}

uint64_t video_open(uint64_t dev, uint64_t mac, uint64_t arg) {
    reset_cancel();
    memset(&movie,0,sizeof movie);
    int rc = net_start(dev,(void *)mac);
    if (rc) { report("[播放] 网络初始化失败 %d",rc); return 0; }
    movie.length = fetch_video((void *)arg,&movie.bytes);
    if (movie.length <= 0) return 0;
    av_log_set_level(AV_LOG_ERROR);
    rc = open_track(&movie.video,AVMEDIA_TYPE_VIDEO);
    if (rc) { report("[播放] 视频轨打开失败 %d",rc); return 0; }
    // Both tracks use one MP4 timeline. A later audio track needs leading silence.
    movie.origin = start_us(movie.video.stream);
    rc = open_track(&movie.audio,AVMEDIA_TYPE_AUDIO);
    if (!rc) {
        int64_t start = start_us(movie.audio.stream);
        if (start < movie.origin) movie.origin = start;
        movie.silence = av_rescale(start - movie.origin, 48000, AV_TIME_BASE);
    } else if (rc != AVERROR_STREAM_NOT_FOUND) {
        report("[播放] 音轨打开失败 %d",rc); return 0;
    }
    movie.next_pts = start_us(movie.video.stream) - movie.origin;
    while (movie.ready < BUFFERED && !movie.video.ended) {
        if (prepare_picture() < 0 || cancelled()) return 0;
    }
    if (!movie.ready) { report("[播放] 没有可显示的视频帧。"); return 0; }
    if (movie.audio.stream) {
        movie.sound = sound_open();
        if (!movie.sound) report("[播放] 声卡不可用，继续静音播放。");
    }
    AVCodecContext *v = movie.video.codec;
    report("[播放] %s %dx%d - %s - 在 ramfb 观看，按 q 停止。",
           v->codec->name,v->width,v->height,movie.sound ? movie.audio.codec->codec->name : "静音");
    movie.pixels = terminal_suspend();
    // Warm up AAC and the resampler before starting the presentation clock.
    if (movie.sound && audio_fill(2) < 0) {
        report("[播放] 音频交付失败。");
        return 0;
    }
    movie.epoch = movie.wall_start = movie.last_advance = now_us();
    return 1;
}

static void present(const struct picture *picture) {
    memcpy(movie.pixels, picture->pixels, sizeof picture->pixels);
    __asm__ volatile("fence rw, rw" ::: "memory");
    int64_t now = now_us();
    if (movie.shown) {
        int64_t error = (now - movie.last_present) - (picture->pts - movie.last_pts);
        if (error < 0) error = -error;
        movie.jitter += error;
        if (error > movie.peak) movie.peak = error;
    }
    if (movie.sound && movie.periods > movie.played) {
        int64_t delta = picture->pts - audio_us(movie.played);
        if (delta < 0) delta = -delta;
        movie.sync_sum += delta;
        if (delta > movie.sync_peak) movie.sync_peak = delta;
        movie.sync_count++;
    }
    movie.last_present = now;
    movie.last_pts = picture->pts;
    movie.shown++;
}

uint64_t video_step(void) {
    if (cancelled()) return 0;
    if (movie.sound && (!sync_audio() || audio_fill(16) < 0)) {
        sound_close();
        movie.sound = false;
        movie.epoch = now_us() - audio_us(movie.played);
        report("[播放] 音频中断，继续静音播放。");
    }
    if (cancelled()) return 0;
    if (!movie.ready) {
        if (now_us() - movie.epoch < movie.next_pts ||
            (movie.sound && (!movie.audio.ended || movie.periods != movie.played))) {
            wait_us(4000);
            return 1;
        }
        movie.done = true;
        return 0;
    }
    const struct picture *front = &queue[movie.head];
    int64_t now = now_us();
    int64_t left = movie.epoch + front->pts - now;
    if (left > 1000) {
        if (movie.ready < BUFFERED && !movie.video.ended && left > 25000)
            return prepare_picture() >= 0;
        wait_us(left > 5000 ? 4000 : left - 500);
        return 1;
    }
    while (now_us() < movie.epoch + front->pts) {}
    unsigned next = (movie.head + 1) % BUFFERED;
    // Under load prefer the newest due frame. Refill the second slot only
    // when there is enough lead to decode without delaying presentation.
    if (movie.ready > 1 && queue[next].pts <= now - movie.epoch) {
        movie.frames++;
        movie.ready--;
        movie.head = next;
        front = &queue[next];
        left = movie.epoch + front->pts - now;
    }
    // Skip disposable pictures to catch up. Bound consecutive drops so that
    // sustained overload cannot leave the same picture up indefinitely.
    if (left < -25000) movie.video.codec->skip_frame = AVDISCARD_NONREF;
    else if (left > -5000) movie.video.codec->skip_frame = AVDISCARD_DEFAULT;
    if (left < -60000 && !movie.dropping_since) movie.dropping_since = now;
    if (left >= -60000 || !movie.shown || movie.video.ended || now - movie.dropping_since >= 100000) {
        present(front);
        movie.dropping_since = 0;
    }
    movie.frames++;
    movie.head = (movie.head + 1) % BUFFERED;
    movie.ready--;
    if (!movie.video.ended && prepare_picture() < 0) return 0;
    return 1;
}

uint64_t video_close(void) {
    sound_close();
    terminal_resume();
    if (movie.length > 0) {
        report("[播放] %s - %d/%d 帧，音频 %u ms，用时 %lu ms",
               movie.done ? "完成" : "停止",movie.shown,movie.frames,
               (unsigned)((uint64_t)movie.played*PERIOD*1000/48000),
               (unsigned long)(movie.wall_start ? (now_us()-movie.wall_start)/1000 : 0));
        if (movie.sync_count)
            report("[播放] 画面与声卡进度偏差 - 平均 %lu us，最大 %lu us",
                   (unsigned long)(movie.sync_sum / movie.sync_count), (unsigned long)movie.sync_peak);
        if (movie.shown > 1)
            report("[播放] 帧间隔偏差 - 平均 %lu us，最大 %lu us",
                   (unsigned long)(movie.jitter / (movie.shown - 1)), (unsigned long)movie.peak);
    } else if (cancelled()) report("[播放] 已取消。");
    else if (movie.length < 0) report("[播放] 未能取得完整视频。");
    swr_free(&movie.resample);
    release_track(&movie.audio);
    release_track(&movie.video);
    free(movie.bytes);
    return 0;
}
