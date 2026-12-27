#pragma once
// tools/ps5/title/include/miniaudio.h: the part of miniaudio 0.11's interface that the games call (public domain / MIT-0, by David
// Reid), for a PS5 app: one playback device on AudioOut's main port, 48 kHz stereo, 16-bit or float, whose output call waits for
// the port and so paces the thread that asks for the samples. Included by one file of a program.
#include <pthread.h>
#include <stdint.h>
#include <string.h>

#include "../ps5_sce.h"

typedef uint32_t ma_uint32;
typedef uint8_t ma_channel;
typedef int ma_result;
typedef uint32_t ma_bool32;
enum { MA_SUCCESS = 0, MA_ERROR = -1 };
enum { MA_FALSE = 0, MA_TRUE = 1 };
typedef enum { ma_backend_custom, ma_backend_null } ma_backend;
typedef enum { ma_format_unknown = 0, ma_format_s16 = 2, ma_format_f32 = 5 } ma_format;
typedef enum { ma_device_type_playback = 1 } ma_device_type;
typedef enum { ma_thread_priority_realtime = 1 } ma_thread_priority;
typedef enum { ma_performance_profile_low_latency = 0, ma_performance_profile_conservative } ma_performance_profile;
typedef enum { ma_channel_mix_mode_rectangular = 0, ma_channel_mix_mode_simple } ma_channel_mix_mode;
typedef enum { ma_device_state_uninitialized = 0, ma_device_state_stopped, ma_device_state_started } ma_device_state;
enum {
    MA_CHANNEL_NONE, MA_CHANNEL_MONO, MA_CHANNEL_FRONT_LEFT, MA_CHANNEL_FRONT_RIGHT, MA_CHANNEL_FRONT_CENTER, MA_CHANNEL_LFE,
    MA_CHANNEL_BACK_LEFT, MA_CHANNEL_BACK_RIGHT, MA_CHANNEL_FRONT_LEFT_CENTER, MA_CHANNEL_FRONT_RIGHT_CENTER, MA_CHANNEL_BACK_CENTER,
    MA_CHANNEL_SIDE_LEFT, MA_CHANNEL_SIDE_RIGHT
};

typedef struct {
    int threadPriority;
    struct { const char* pApplicationName; } pulse;
} ma_context_config;
typedef struct { ma_backend backend; } ma_context;
typedef struct ma_device ma_device;
typedef void (*ma_device_data_proc)(ma_device*, void* out, const void* in, ma_uint32 frames);
typedef struct {
    ma_device_type deviceType;
    ma_uint32 sampleRate, periodSizeInFrames, periodSizeInMilliseconds, periods;
    ma_performance_profile performanceProfile;
    int noPreSilencedOutputBuffer, noClip;
    ma_device_data_proc dataCallback;
    void* pUserData;
    struct {
        ma_format format;
        ma_uint32 channels;
        ma_channel* pChannelMap;
        ma_channel_mix_mode channelMixMode;
        const void* pDeviceID;
        int shareMode;
    } playback;
    struct { const char* pStreamNamePlayback; } pulse;
} ma_device_config;
struct ma_device {
    ma_context* pContext;
    void* pUserData;
    ma_uint32 sampleRate;
    struct {
        ma_format format, internalFormat;
        ma_uint32 channels, internalChannels, internalSampleRate, internalPeriodSizeInFrames, internalPeriods;
        char name[64];
    } playback;
    ma_device_data_proc onData;
    pthread_t thread;
    int port;
    volatile int run, started;
};

static inline ma_context_config ma_context_config_init(void) {
    ma_context_config c;
    memset(&c, 0, sizeof c);
    return c;
}
static inline ma_result ma_context_init(const ma_backend* b, ma_uint32 n, const ma_context_config* c, ma_context* out) {
    (void)c;
    out->backend = b != NULL && n > 0 ? b[0] : ma_backend_custom;
    return MA_SUCCESS;
}
static inline void ma_context_uninit(ma_context* c) { (void)c; }
static inline const char* ma_get_backend_name(ma_backend b) { return b == ma_backend_null ? "Null" : "AudioOut"; }
static inline const char* ma_result_description(ma_result r) { return r == MA_SUCCESS ? "no error" : "AudioOut"; }
static inline ma_device_config ma_device_config_init(ma_device_type t) {
    ma_device_config c;
    memset(&c, 0, sizeof c);
    c.deviceType = t;
    return c;
}
static void* ma_ps5_run(void* p) {
    ma_device* d = (ma_device*)p;
    static uint8_t pieces[2][512 * 8] __attribute__((aligned(64)));  // (the one before may still be read)
    for (int i = 0; d->run; i ^= 1) {
        memset(pieces[i], 0, sizeof pieces[i]);
        d->onData(d, pieces[i], NULL, 512);
        sceAudioOutOutput(d->port, pieces[i]);
    }
    sceAudioOutOutput(d->port, NULL);  // (what is queued played)
    return NULL;
}
static inline ma_result ma_device_init(ma_context* x, const ma_device_config* c, ma_device* d) {
    memset(d, 0, sizeof *d);
    d->port = -1;
    if (c->playback.channels != 2) return MA_ERROR;
    d->pContext = x;
    d->pUserData = c->pUserData;
    d->onData = c->dataCallback;
    d->sampleRate = d->playback.internalSampleRate = 48000;
    d->playback.format = d->playback.internalFormat = c->playback.format;
    d->playback.channels = d->playback.internalChannels = 2;
    d->playback.internalPeriodSizeInFrames = 512;
    d->playback.internalPeriods = 2;
    strcpy(d->playback.name, "TV");
    sceAudioOutInit();  // (an error when it was initialised before: the port's opening tells)
    d->port = sceAudioOutOpen(0xff, 0, 0, 512, 48000, c->playback.format == ma_format_f32 ? 4 : 1);
    if (d->port < 0) return MA_ERROR;
    int full[8];
    for (int i = 0; i < 8; ++i) full[i] = 0x8000;
    sceAudioOutSetVolume(d->port, 3, full);
    return MA_SUCCESS;
}
static inline ma_result ma_device_start(ma_device* d) {
    d->run = 1;
    if (pthread_create(&d->thread, NULL, ma_ps5_run, d) != 0) return MA_ERROR;
    d->started = 1;
    return MA_SUCCESS;
}
static inline ma_result ma_device_stop(ma_device* d) {
    if (d->started) {
        d->run = 0;
        pthread_join(d->thread, NULL);
        d->started = 0;
    }
    return MA_SUCCESS;
}
static inline void ma_device_uninit(ma_device* d) {
    ma_device_stop(d);
    if (d->port >= 0) sceAudioOutClose(d->port);
    d->port = -1;
}
static inline ma_device_state ma_device_get_state(const ma_device* d) { return d->started ? ma_device_state_started : ma_device_state_stopped; }
