// Audio_miniaudio.c —— Stage 57: miniaudio device backend.
// Design trade-offs:
// - Only enable playback, do not enable capture; do not introduce any decoder calls.
// - Lazy initialization of devices: The page does not occupy the audio device unless AudioContext is created.
// - 8 fixed oscillator slots; the main thread only writes freq/gain/active, and the audio callback only reads and uses phase accumulation.
// - This is a **subset** of WebAudio: the common paths of AudioContext/OscillatorNode/GainNode,
// Not a complete AudioNode graph, and AudioWorklet/decoding/precise scheduling are not supported.
// audio_miniaudio.c —— 阶段57：miniaudio 设备后端。
// 设计取舍：
// - 只开 playback，不打开 capture；不引入任何解码器调用。
// - 设备懒初始化：页面不创建 AudioContext 就不占音频设备。
// - 固定 8 个振荡器槽，主线程只写 freq/gain/active，音频回调只读并用相位累加。
// - 这是 WebAudio 的**子集**：AudioContext / OscillatorNode / GainNode 的常用路径，
// 不是完整 AudioNode 图，也不支持 AudioWorklet / 解码 / 精确调度。

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

#include "audio_miniaudio.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define WG_AUDIO_VOICES 8

typedef struct
{
    volatile int   active;
    volatile float freq;
    volatile float gain;
    double         phase;
} wg_voice;

static ma_device g_device;
static int       g_device_ready = 0;
static wg_voice  g_voices[WG_AUDIO_VOICES];
static unsigned  g_voice_used = 0;

static void audio_callback(ma_device* device, void* output, const void* input, ma_uint32 frame_count)
{
    (void) input;
    float* out = (float*) output;
    if(!out) return;

    ma_uint32 channels = device->playback.channels;
    ma_uint32 rate     = device->sampleRate ? device->sampleRate : 48000;
    double    step     = 1.0 / (double) rate;

    for(ma_uint32 i = 0; i < frame_count; i++)
    {
        float mix = 0.0f;
        for(int v = 0; v < WG_AUDIO_VOICES; v++)
        {
            if(!g_voices[v].active) continue;
            float f = g_voices[v].freq;
            if(f < 20.0f) f = 20.0f;
            if(f > 20000.0f) f = 20000.0f;
            g_voices[v].phase += (double) f * step;
            if(g_voices[v].phase >= 1.0) g_voices[v].phase -= floor(g_voices[v].phase);
            mix += (float) sin(g_voices[v].phase * 6.283185307179586) * g_voices[v].gain;
        }
        if(mix > 1.0f) mix = 1.0f;
        if(mix < -1.0f) mix = -1.0f;
        for(ma_uint32 c = 0; c < channels; c++) out[i * channels + c] = mix;
    }
}

int wg_audio_init(void)
{
    if(g_device_ready) return 1;

    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.playback.format   = ma_format_f32;
    config.playback.channels = 2;
    config.sampleRate        = 48000;
    config.dataCallback      = audio_callback;
    config.pUserData         = NULL;

    memset(g_voices, 0, sizeof g_voices);
    if(ma_device_init(NULL, &config, &g_device) != MA_SUCCESS)
    {
        fprintf(stderr, "[audio] 没有可用的播放设备（WebAudio 不可用）\n");
        return 0;
    }
    if(ma_device_start(&g_device) != MA_SUCCESS)
    {
        fprintf(stderr, "[audio] 播放设备启动失败（WebAudio 不可用）\n");
        ma_device_uninit(&g_device);
        return 0;
    }
    g_device_ready = 1;
    return 1;
}

void wg_audio_shutdown(void)
{
    if(!g_device_ready) return;
    for(int i = 0; i < WG_AUDIO_VOICES; i++) g_voices[i].active = 0;
    ma_device_uninit(&g_device);
    g_device_ready = 0;
    g_voice_used   = 0;
}

int wg_audio_alloc_voice(void)
{
    for(int i = 0; i < WG_AUDIO_VOICES; i++)
    {
        unsigned bit = 1u << i;
        if((g_voice_used & bit) == 0)
        {
            g_voice_used |= bit;
            return i;
        }
    }
    return -1;
}

void wg_audio_free_voice(int id)
{
    if(id < 0 || id >= WG_AUDIO_VOICES) return;
    g_voice_used &= ~(1u << id);
    g_voices[id].active = 0;
}

int wg_audio_tone_start(int id, float freq, float gain)
{
    if(id < 0 || id >= WG_AUDIO_VOICES) return 0;
    if(!wg_audio_init()) return 0;
    if(freq < 20.0f) freq = 20.0f;
    if(freq > 20000.0f) freq = 20000.0f;
    if(gain < 0.0f) gain = 0.0f;
    if(gain > 1.0f) gain = 1.0f;
    g_voices[id].freq   = freq;
    g_voices[id].gain   = gain;
    g_voices[id].phase  = 0.0;
    g_voices[id].active = 1;
    return 1;
}

void wg_audio_tone_stop(int id)
{
    if(id < 0 || id >= WG_AUDIO_VOICES) return;
    g_voices[id].active = 0;
}

void wg_audio_tone_set_gain(int id, float gain)
{
    if(id < 0 || id >= WG_AUDIO_VOICES) return;
    if(gain < 0.0f) gain = 0.0f;
    if(gain > 1.0f) gain = 1.0f;
    g_voices[id].gain = gain;
}

void wg_audio_tone_set_freq(int id, float freq)
{
    if(id < 0 || id >= WG_AUDIO_VOICES) return;
    if(freq < 20.0f) freq = 20.0f;
    if(freq > 20000.0f) freq = 20000.0f;
    g_voices[id].freq = freq;
}
