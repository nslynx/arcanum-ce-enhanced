#include "bink_ffmpeg.h"

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/imgutils.h>
#include <libavutil/mathematics.h>
#include <libavutil/time.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>

#include <stdlib.h>
#include <string.h>

typedef struct FFmpegBink {
    BINK base;
    AVFormatContext* format;
    AVCodecContext* video;
    AVCodecContext* audio;
    AVPacket* packet;
    AVFrame* video_frame;
    AVFrame* audio_frame;
    struct SwsContext* scaler;
    struct SwrContext* resampler;
    int video_stream;
    int audio_stream;
    uint8_t* pixels;
    AVRational frame_duration;
    int64_t start_us;
    int64_t next_due_us;
    BINKSND* sound;
    uint8_t* pending_audio;
    size_t pending_size;
    size_t pending_capacity;
    int flush_sent;
    int failed;
} FFmpegBink;

static unsigned selected_sound_track;

void bink_ffmpeg_set_sound_track(unsigned track)
{
    selected_sound_track = track;
}

static int codec_open(AVCodecContext** out, AVFormatContext* format, int stream)
{
    const AVCodec* codec = avcodec_find_decoder(format->streams[stream]->codecpar->codec_id);
    AVCodecContext* context;
    int rc;

    if (codec == NULL) {
        return AVERROR_DECODER_NOT_FOUND;
    }
    context = avcodec_alloc_context3(codec);
    if (context == NULL) {
        return AVERROR(ENOMEM);
    }
    rc = avcodec_parameters_to_context(context, format->streams[stream]->codecpar);
    if (rc < 0) {
        avcodec_free_context(&context);
        return rc;
    }
    context->pkt_timebase = format->streams[stream]->time_base;
    rc = avcodec_open2(context, codec, NULL);
    if (rc < 0) {
        avcodec_free_context(&context);
        return rc;
    }
    *out = context;
    return 0;
}

void bink_ffmpeg_close(HBINK bnk)
{
    FFmpegBink* bink = (FFmpegBink*)bnk;

    if (bink == NULL) {
        return;
    }
    if (bink->sound != NULL) {
        if (bink->sound->Close != NULL) {
            bink->sound->Close(bink->sound);
        }
        free(bink->sound);
    }
    free(bink->pending_audio);
    free(bink->pixels);
    swr_free(&bink->resampler);
    sws_freeContext(bink->scaler);
    av_frame_free(&bink->audio_frame);
    av_frame_free(&bink->video_frame);
    av_packet_free(&bink->packet);
    avcodec_free_context(&bink->audio);
    avcodec_free_context(&bink->video);
    avformat_close_input(&bink->format);
    free(bink);
}

static void pump_audio(FFmpegBink* bink)
{
    uint8_t* address;
    u32 length;
    size_t count;

    while (bink->sound != NULL && bink->pending_size > 0) {
        if (bink->sound->Ready == NULL || !bink->sound->Ready(bink->sound)) {
            return;
        }
        if (bink->sound->Lock == NULL || !bink->sound->Lock(bink->sound, &address, &length)) {
            return;
        }
        count = bink->pending_size < length ? bink->pending_size : length;
        if (count == 0) {
            return;
        }
        memcpy(address, bink->pending_audio, count);
        if (bink->sound->Unlock != NULL) {
            bink->sound->Unlock(bink->sound, (u32)count);
        }
        bink->pending_size -= count;
        memmove(bink->pending_audio, bink->pending_audio + count, bink->pending_size);
    }
}

static int queue_audio(FFmpegBink* bink)
{
    int output_samples;
    int samples;
    uint8_t* output = NULL;
    uint8_t* outputs[1];
    size_t bytes;
    size_t capacity;
    uint8_t* resized;
    int rc;

    if (bink->resampler == NULL || bink->sound == NULL) {
        return 0;
    }

    output_samples = swr_get_out_samples(bink->resampler, bink->audio_frame->nb_samples);
    if (output_samples <= 0) {
        return 0;
    }
    rc = av_samples_alloc(&output, NULL, bink->audio->ch_layout.nb_channels, output_samples, AV_SAMPLE_FMT_S16, 0);
    if (rc < 0) {
        return rc;
    }
    outputs[0] = output;
    samples = swr_convert(
        bink->resampler,
        outputs,
        output_samples,
        (const uint8_t**)bink->audio_frame->extended_data,
        bink->audio_frame->nb_samples);
    if (samples < 0) {
        av_freep(&output);
        return samples;
    }
    bytes = (size_t)samples * bink->audio->ch_layout.nb_channels * sizeof(int16_t);
    if (bytes > SIZE_MAX - bink->pending_size) {
        av_freep(&output);
        return AVERROR(ENOMEM);
    }
    capacity = bink->pending_size + bytes;
    if (capacity > bink->pending_capacity) {
        resized = realloc(bink->pending_audio, capacity);
        if (resized == NULL) {
            av_freep(&output);
            return AVERROR(ENOMEM);
        }
        bink->pending_audio = resized;
        bink->pending_capacity = capacity;
    }
    memcpy(bink->pending_audio + bink->pending_size, output, bytes);
    bink->pending_size += bytes;
    av_freep(&output);
    return 0;
}

static int decode_audio_packet(FFmpegBink* bink, AVPacket* packet)
{
    int rc = avcodec_send_packet(bink->audio, packet);

    if (rc < 0) {
        return rc;
    }
    while (true) {
        rc = avcodec_receive_frame(bink->audio, bink->audio_frame);
        if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF) {
            return 0;
        }
        if (rc < 0) {
            return rc;
        }
        rc = queue_audio(bink);
        av_frame_unref(bink->audio_frame);
        if (rc < 0) {
            return rc;
        }
    }
}

static int decode_video_packet(FFmpegBink* bink, AVPacket* packet, int* got_frame)
{
    int rc = avcodec_send_packet(bink->video, packet);

    if (rc < 0) {
        return rc;
    }
    while (true) {
        rc = avcodec_receive_frame(bink->video, bink->video_frame);
        if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF) {
            return 0;
        }
        if (rc < 0) {
            return rc;
        }
        sws_scale(
            bink->scaler,
            (const uint8_t* const*)bink->video_frame->data,
            bink->video_frame->linesize,
            0,
            bink->base.Height,
            bink->pixels ? (uint8_t* const[]){ bink->pixels } : NULL,
            (const int[]){ (int)bink->base.Width * 4 });
        *got_frame = 1;
        av_frame_unref(bink->video_frame);
    }
}

static int pump_packets(FFmpegBink* bink)
{
    int got_frame = 0;
    int rc;

    while (!got_frame) {
        rc = av_read_frame(bink->format, bink->packet);
        if (rc == AVERROR_EOF) {
            if (!bink->flush_sent) {
                bink->flush_sent = 1;
                if (bink->audio != NULL) {
                    decode_audio_packet(bink, NULL);
                }
                decode_video_packet(bink, NULL, &got_frame);
            }
            if (!got_frame) {
                bink->failed = 1;
                return 0;
            }
            continue;
        }
        if (rc < 0) {
            bink->failed = 1;
            return rc;
        }
        if (bink->packet->stream_index == bink->video_stream) {
            rc = decode_video_packet(bink, bink->packet, &got_frame);
        } else if (bink->packet->stream_index == bink->audio_stream) {
            rc = decode_audio_packet(bink, bink->packet);
        }
        av_packet_unref(bink->packet);
        if (rc < 0) {
            bink->failed = 1;
            return rc;
        }
    }

    bink->base.FrameNum++;
    if (bink->base.Frames < bink->base.FrameNum) {
        bink->base.Frames = bink->base.FrameNum;
    }
    bink->next_due_us = bink->start_us + av_rescale_q(bink->base.FrameNum, bink->frame_duration, AV_TIME_BASE_Q);
    pump_audio(bink);
    return 0;
}

HBINK bink_ffmpeg_open(const char* name, unsigned flags)
{
    FFmpegBink* bink = NULL;
    AVRational frame_rate;
    int audio_count = 0;
    int rc;
    unsigned index;

    (void)flags;
    bink = calloc(1, sizeof(*bink));
    if (bink == NULL) {
        return NULL;
    }
    bink->video_stream = -1;
    bink->audio_stream = -1;

    rc = avformat_open_input(&bink->format, name, NULL, NULL);
    if (rc < 0 || avformat_find_stream_info(bink->format, NULL) < 0) {
        bink_ffmpeg_close(&bink->base);
        return NULL;
    }
    for (index = 0; index < bink->format->nb_streams; index++) {
        if (bink->format->streams[index]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && bink->video_stream < 0) {
            bink->video_stream = (int)index;
        }
        if (bink->format->streams[index]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            if (audio_count == (int)selected_sound_track) {
                bink->audio_stream = (int)index;
            }
            audio_count++;
        }
    }
    if (bink->video_stream < 0 || codec_open(&bink->video, bink->format, bink->video_stream) < 0) {
        bink_ffmpeg_close(&bink->base);
        return NULL;
    }

    bink->base.Width = bink->video->width;
    bink->base.Height = bink->video->height;
    frame_rate = bink->format->streams[bink->video_stream]->avg_frame_rate;
    if (frame_rate.num <= 0 || frame_rate.den <= 0) {
        frame_rate = bink->format->streams[bink->video_stream]->r_frame_rate;
    }
    if (frame_rate.num <= 0 || frame_rate.den <= 0) {
        frame_rate = av_make_q(15, 1);
    }
    bink->frame_duration = av_inv_q(frame_rate);
    bink->base.Frames = (unsigned)bink->format->streams[bink->video_stream]->nb_frames;
    if (bink->base.Frames == 0) {
        int64_t duration = bink->format->streams[bink->video_stream]->duration;
        AVRational time_base = bink->format->streams[bink->video_stream]->time_base;
        if (duration == AV_NOPTS_VALUE) {
            duration = bink->format->duration;
            time_base = AV_TIME_BASE_Q;
        }
        if (duration != AV_NOPTS_VALUE && duration > 0) {
            bink->base.Frames = (unsigned)av_rescale_q(duration, time_base, bink->frame_duration);
        }
    }

    bink->packet = av_packet_alloc();
    bink->video_frame = av_frame_alloc();
    bink->audio_frame = av_frame_alloc();
    bink->scaler = sws_getContext(
        bink->video->width,
        bink->video->height,
        bink->video->pix_fmt,
        bink->video->width,
        bink->video->height,
        AV_PIX_FMT_BGRA,
        SWS_BILINEAR,
        NULL,
        NULL,
        NULL);
    bink->pixels = malloc((size_t)bink->base.Width * bink->base.Height * 4);
    if (bink->packet == NULL || bink->video_frame == NULL || bink->audio_frame == NULL || bink->scaler == NULL || bink->pixels == NULL) {
        bink_ffmpeg_close(&bink->base);
        return NULL;
    }

    if (bink->audio_stream >= 0 && codec_open(&bink->audio, bink->format, bink->audio_stream) >= 0) {
        BINKSNDOPEN open = bink_compat_sound_open();
        if (open != NULL) {
            AVChannelLayout layout;
            bink->sound = calloc(1, sizeof(*bink->sound));
            if (bink->sound != NULL && !open(bink->sound, bink->audio->sample_rate, 16, bink->audio->ch_layout.nb_channels, 0, &bink->base)) {
                free(bink->sound);
                bink->sound = NULL;
            }
            if (bink->sound != NULL) {
                av_channel_layout_copy(&layout, &bink->audio->ch_layout);
                if (layout.nb_channels == 0) {
                    av_channel_layout_default(&layout, bink->audio->ch_layout.nb_channels);
                }
                rc = swr_alloc_set_opts2(
                    &bink->resampler,
                    &layout,
                    AV_SAMPLE_FMT_S16,
                    bink->audio->sample_rate,
                    &layout,
                    bink->audio->sample_fmt,
                    bink->audio->sample_rate,
                    0,
                    NULL);
                av_channel_layout_uninit(&layout);
                if (rc < 0 || swr_init(bink->resampler) < 0) {
                    if (bink->sound->Close != NULL) {
                        bink->sound->Close(bink->sound);
                    }
                    free(bink->sound);
                    bink->sound = NULL;
                    swr_free(&bink->resampler);
                }
            }
        }
    }

    bink->start_us = av_gettime_relative();
    bink->next_due_us = bink->start_us;
    return &bink->base;
}

int bink_ffmpeg_copy_to_buffer(HBINK bnk, void* dest, int destpitch, unsigned destheight, unsigned destx, unsigned desty)
{
    FFmpegBink* bink = (FFmpegBink*)bnk;
    unsigned row;
    unsigned height = bink->base.Height < destheight ? bink->base.Height : destheight;
    uint8_t* output = (uint8_t*)dest + (size_t)desty * destpitch + (size_t)destx * 4;

    if (dest == NULL || bink->pixels == NULL) {
        return -1;
    }
    for (row = 0; row < height; row++) {
        memcpy(output + (size_t)row * destpitch, bink->pixels + (size_t)row * bink->base.Width * 4, bink->base.Width * 4);
    }
    return 0;
}

int bink_ffmpeg_do_frame(HBINK bnk)
{
    FFmpegBink* bink = (FFmpegBink*)bnk;

    if (bink->failed) {
        bink->base.FrameNum = bink->base.Frames;
        return 0;
    }
    if (pump_packets(bink) < 0 || bink->failed) {
        bink->base.FrameNum = bink->base.Frames;
        return 0;
    }
    return 1;
}

void bink_ffmpeg_next_frame(HBINK bnk)
{
    (void)bnk;
}

int bink_ffmpeg_wait(HBINK bnk)
{
    FFmpegBink* bink = (FFmpegBink*)bnk;
    int64_t now;

    pump_audio(bink);
    if (bink->failed) {
        return 0;
    }
    now = av_gettime_relative();
    if (now < bink->next_due_us) {
        av_usleep(1000);
        return 1;
    }
    return 0;
}
