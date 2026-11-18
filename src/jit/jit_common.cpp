#include "jit_common.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

std::atomic<unsigned long long> g_compile[WG_JIT_KIND_COUNT];
std::atomic<unsigned long long> g_hit[WG_JIT_KIND_COUNT];
std::atomic<unsigned long long> g_fallback[WG_JIT_KIND_COUNT];

int g_enabled = -1;

int read_enabled()
{
    if(g_enabled >= 0) return g_enabled;
    const char *v = std::getenv("WEBGLANCE_JIT");
    g_enabled = (v && (v[0] == '0' || v[0] == 'n' || v[0] == 'N')) ? 0 : 1;
    return g_enabled;
}

} // namespace

extern "C" int wg_jit_enabled(void)
{
    return read_enabled();
}

extern "C" void wg_jit_note_compile(int kind)
{
    if(kind >= 0 && kind < WG_JIT_KIND_COUNT) g_compile[kind].fetch_add(1, std::memory_order_relaxed);
}

extern "C" void wg_jit_note_hit(int kind)
{
    if(kind >= 0 && kind < WG_JIT_KIND_COUNT) g_hit[kind].fetch_add(1, std::memory_order_relaxed);
}

extern "C" void wg_jit_note_fallback(int kind)
{
    if(kind >= 0 && kind < WG_JIT_KIND_COUNT) g_fallback[kind].fetch_add(1, std::memory_order_relaxed);
}

extern "C" unsigned long long wg_jit_hit_count(int kind)
{
    if(kind < 0 || kind >= WG_JIT_KIND_COUNT) return 0;
    return g_hit[kind].load(std::memory_order_relaxed);
}

extern "C" const char *wg_jit_stats(char *buf, size_t cap)
{
    if(!buf || cap == 0) return "";
    const char *names[WG_JIT_KIND_COUNT] = { "regex", "selector", "js" };
    size_t used = 0;
    for(int i = 0; i < WG_JIT_KIND_COUNT; ++i)
    {
        int n = std::snprintf(buf + used, cap - used, "%s%s=%llu/%llu/%llu",
                              i ? " " : "",
                              names[i],
                              (unsigned long long) g_compile[i].load(std::memory_order_relaxed),
                              (unsigned long long) g_hit[i].load(std::memory_order_relaxed),
                              (unsigned long long) g_fallback[i].load(std::memory_order_relaxed));
        if(n <= 0) break;
        used += (size_t) n;
        if(used >= cap) { used = cap - 1; break; }
    }
    buf[cap - 1] = '\0';
    return buf;
}
