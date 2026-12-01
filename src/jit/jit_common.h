#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum wg_jit_kind
{
    WG_JIT_REGEX = 0,
    WG_JIT_SELECTOR = 1,
    WG_JIT_JS = 2,
    WG_JIT_KIND_COUNT = 3
};

// When WEBGLANCE_JIT = 0, all JIT entries directly fall back to the interpreter/general path.
// WEBGLANCE_JIT=0 时所有 JIT 入口都直接回退解释器/通用路径。
int wg_jit_enabled(void);

void wg_jit_note_compile(int kind);
void wg_jit_note_hit(int kind);
void wg_jit_note_fallback(int kind);
unsigned long long wg_jit_hit_count(int kind);

// Return a single line of statistics for"regex=compile/hit/fallback selector=..."for easy self-check printing.
// 返回 "regex=compile/hit/fallback selector=..." 的一行统计，便于自检打印。
const char *wg_jit_stats(char *buf, size_t cap);

#ifdef __cplusplus
}
#endif
