#include "media.h"
#include <string.h>
#include <stdlib.h>
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswresample/swresample.h>

#define WIDTH 640
#define HEIGHT 360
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
    int length, periods, played;
    int16_t pcm[8192 * 2];
    int pending, frames, shown;
    uint64_t clock, last_advance, wall_start;
    bool sound, done;
} movie;
static _Alignas(4096) struct {
    uint8_t dma[4096];
    uint32_t pixels[WIDTH*HEIGHT];
} screen;
uint64_t video_layout(void) { return (uintptr_t)&screen; }

extern const uint32_t panels[3][WIDTH*HEIGHT];

uint64_t video_home(void) {
    keyboard_open();
    memcpy(screen.pixels,panels[0],sizeof screen.pixels);
    return 1;
}

void video_progress(size_t received, size_t total) {
    static unsigned previous;
    unsigned fill = received * (WIDTH - 64) / total;
    if (fill == previous && received) return;
    previous = fill;
    for (unsigned row=274; row<279; row++) {
        uint32_t *pixel = screen.pixels + row*WIDTH + 32;
        for (unsigned x=0; x<WIDTH-64; x++)
            pixel[x] = x<fill ? 0x55e1c7 : 0x253246;
    }
    __asm__ volatile("fence rw, rw" ::: "memory");
}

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

static int draw(AVFrame *frame) {
    if (frame->format != AV_PIX_FMT_YUV420P && frame->format != AV_PIX_FMT_YUVJ420P)
        return -1;
    int w = frame->width, h = frame->height;
    if (w <= 0 || h <= 0) return -1;
    int width = WIDTH, height = HEIGHT;
    if (w*HEIGHT > h*WIDTH) height = WIDTH*h/w;
    else width = HEIGHT*w/h;
    if (!width || !height) return -1;
    int source[WIDTH];
    for (int x=0;x<width;x++) source[x] = x*w/width;
    for (int y=0;y<height;y++) {
        int row = y*h/height;
        const uint8_t *luma = frame->data[0]+row*frame->linesize[0];
        const uint8_t *cb = frame->data[1]+(row/2)*frame->linesize[1];
        const uint8_t *cr = frame->data[2]+(row/2)*frame->linesize[2];
        uint32_t *pixel = screen.pixels + (y+(HEIGHT-height)/2)*WIDTH + (WIDTH-width)/2;
        for (int x=0;x<width;x++) {
            int sx = source[x];
            int l = 298*(luma[sx]-16)+128, u = cb[sx/2]-128, v = cr[sx/2]-128;
            pixel[x] = (clamp((l+409*v)>>8)<<16) |
                       (clamp((l-100*u-208*v)>>8)<<8) | clamp((l+516*u)>>8);
        }
    }
    __asm__ volatile("fence rw, rw" ::: "memory");
    movie.shown++;
    return 0;
}

static int audio_fill(void) {
    struct track *t = &movie.audio;
    int played = sound_progress();
    if (played < 0) return -1;
    if (played != movie.played) {
        movie.played = played;
        movie.last_advance = millis();
    }
    if (movie.periods > played && millis()-movie.last_advance > 2000) return -1;
    while (movie.periods-played < 16 && !cancelled()) {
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
    movie.clock = (uint64_t)played*PERIOD*1000/48000;
    if (t->ended && movie.periods == played) movie.clock += millis()-movie.last_advance;
    return 0;
}

uint64_t video_open(uint64_t dev, uint64_t mac, uint64_t arg) {
    reset_cancel();
    memset(&movie,0,sizeof movie);
    memcpy(screen.pixels,panels[1],sizeof screen.pixels);
    video_progress(0,1);
    int rc = net_start(dev,(void *)mac);
    if (rc) { report("[播放] 网络初始化失败 %d",rc); return 0; }
    movie.length = fetch_video((void *)arg,&movie.bytes);
    if (movie.length <= 0) return 0;
    av_log_set_level(AV_LOG_ERROR);
    rc = open_track(&movie.video,AVMEDIA_TYPE_VIDEO);
    if (rc) { report("[播放] 视频轨打开失败 %d",rc); return 0; }
    rc = open_track(&movie.audio,AVMEDIA_TYPE_AUDIO);
    if (!rc) {
        movie.sound = sound_open();
        if (!movie.sound) { report("[播放] 声卡不可用。"); return 0; }
    } else if (rc != AVERROR_STREAM_NOT_FOUND) {
        report("[播放] 音轨打开失败 %d",rc); return 0;
    }
    memset(screen.pixels,0,sizeof screen.pixels);
    AVCodecContext *v = movie.video.codec;
    report("[播放] %s %dx%d - %s - 在 ramfb 观看，按 q 停止。",
           v->codec->name,v->width,v->height,movie.sound ? movie.audio.codec->codec->name : "静音");
    movie.wall_start = movie.last_advance = millis();
    return 1;
}

uint64_t video_step(void) {
    if (cancelled()) return 0;
    if (movie.sound && audio_fill() < 0) { report("[播放] 音频交付失败。"); return 0; }
    int rc = decode(&movie.video);
    if (cancelled()) return 0;
    if (rc < 0) { report("[播放] 解码失败 %d",rc); return 0; }
    if (!rc) {
        if (movie.sound && (!movie.audio.ended || movie.periods != movie.played)) return 1;
        movie.done = true;
        return 0;
    }
    AVFrame *f = movie.video.frame;
    AVStream *stream = movie.video.stream;
    int64_t start = stream->start_time == AV_NOPTS_VALUE ? 0 : stream->start_time;
    int64_t pts = f->best_effort_timestamp;
    int64_t deadline = pts == AV_NOPTS_VALUE ? movie.frames*40LL :
        av_rescale_q(pts-start,stream->time_base,(AVRational){1,1000});
    movie.frames++;
    do {
        if (cancelled()) return 0;
        if (movie.sound) {
            if (audio_fill() < 0) { report("[播放] 音频时钟停滞。"); return 0; }
        } else movie.clock = millis()-movie.wall_start;
    } while (deadline > (int64_t)movie.clock);
    if (!movie.shown || (int64_t)movie.clock-deadline < 100) {
        if (draw(f)) { report("[播放] 不支持的像素格式。"); return 0; }
    }
    return 1;
}

uint64_t video_close(void) {
    sound_close();
    memcpy(screen.pixels,panels[movie.done || cancelled() ? 0 : 2],sizeof screen.pixels);
    if (movie.length > 0) {
        report("[播放] %s - %d/%d 帧，音频 %u ms，用时 %lu ms",
               movie.done ? "完成" : "停止",movie.shown,movie.frames,
               (unsigned)((uint64_t)movie.played*PERIOD*1000/48000),
               (unsigned long)(movie.wall_start ? millis()-movie.wall_start : 0));
    } else if (cancelled()) report("[播放] 已取消。");
    else if (movie.length < 0) report("[播放] 未能取得完整视频。");
    swr_free(&movie.resample);
    release_track(&movie.audio);
    release_track(&movie.video);
    free(movie.bytes);
    return 0;
}
