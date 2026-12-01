#ifndef WEBGLANCE_AUDIO_MINIAUDIO_H
#define WEBGLANCE_AUDIO_MINIAUDIO_H

// Stage 57: The smallest back end of WebAudio.
// Only responsible for"Device + Oscillator + Gain", no decoding, no AudioBuffer, no complete node diagram.
// This allows the simple prompts/interaction sounds in the page to be used without dragging all of miniaudio's decoders into the product path.
// 阶段57：WebAudio 的最小后端。
// 只负责“设备 + 振荡器 + 增益”，不做解码、不做 AudioBuffer、不做完整节点图。
// 这样页面里的简单提示音/交互音可用，同时不把 miniaudio 的全部解码器拖进产品路径。

#ifdef __cplusplus
extern "C" {
#endif

int  wg_audio_init(void);
void wg_audio_shutdown(void);
int  wg_audio_alloc_voice(void);
void wg_audio_free_voice(int id);
int  wg_audio_tone_start(int id, float freq, float gain);
void wg_audio_tone_stop(int id);
void wg_audio_tone_set_gain(int id, float gain);
void wg_audio_tone_set_freq(int id, float freq);

#ifdef __cplusplus
}
#endif

#endif /* WEBGLANCE_AUDIO_MINIAUDIO_H */
