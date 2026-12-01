// Webgl_host_glanceasy.cpp — WebGL 1/2 Host's Glanceasy Backend.
// Export the same set of webgl * API with webgl_host.cpp (PortableGL + software painter backend). Bottom Direct Call
// Glanceasy - a pure CPU OpenGL ES 3.0
// （https://github.com/LyuRongjian/glanceasy）。因此：
// - Object handle remains GL name, semantic consistent with GLES; source code for shadow/program and informationinfo log
// Save one copy, service get ShaderSource / get ShaderInfoLog;
// - Buffer Save CPU Shadow, only get WebGL2
// Not ES entrances;
// - Each canvas one GlanceasyContext; cut canvas with glanceasyMakeCurrent(),
// Composed with zgl MakeCurrent of software painters;
// - Drawing is an immediate mode (no frame command buffer), so is_immediate_sw go"Draw mark per frame"
// Branch, frame_empty constant to 1.
// Pixels format: RGBA8, non-pre-plication, line priority, stride=w*4, origin above left. glanceasyGetPixels()
// It's a top-row first, no need to flip again.
// Gl ReadPixels is the bottom-up syntax of GL.
// webgl_host_glanceasy.cpp —— WebGL 1/2 宿主的 Glanceasy 后端。
// 与 webgl_host.cpp（PortableGL + 软件画家后端）导出同一套 webgl_* API。底层直接调用
// Glanceasy —— 一个纯 CPU 的 OpenGL ES 3.0 实现
// （https://github.com/LyuRongjian/glanceasy）。因此：
// - 对象句柄仍是 GL 名字，语义与 GLES 一致；shader/program 的源码与 info log
// 另存一份，服务 getShaderSource / getShaderInfoLog；
// - buffer 另存 CPU 影子，只服务 WebGL2 的 getBufferSubData（Glanceasy 没有这个
// 非 ES 入口）；
// - 每个 canvas 一个 GlanceasyContext；切 canvas 用 glanceasyMakeCurrent()，
// 与软件画家的 zglMakeCurrent 同构；
// - 绘制是立即模式（没有帧级命令缓冲），所以 is_immediate_sw 走 "每帧首 draw 标脏" 的
// 分支，frame_empty 恒为 1。
// 像素格式：RGBA8、非预乘、行优先、stride=w*4、原点在左上。glanceasyGetPixels()
// 返回的就是 top row first，不需要再做一次行翻转（软件画家那边要翻，因为它的
// glReadPixels 是 GL 的 bottom-up 语义）。
#include "webgl_host.h"
#include "canvas_host.h"

#include "glanceasy/glanceasy.h"
#include <GLES3/gl32.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace mini_ele
{

namespace
{

struct shader_rec
{
    GLenum type = 0;
    std::string source;
    std::string info;
};

struct program_rec
{
    GLuint vs = 0;
    GLuint fs = 0;
    std::string info;
};

constexpr int kMaxUnits = 8;

// Hosts keep their own accounts tied. Glanceasy is ES3, gl GetIntegerv almost all available, but
// A constant of this type, which is readable on each frame, is much less.
// 宿主自己记账的绑定状态。Glanceasy 是 ES3，glGetIntegerv 基本都能查，但
// viewport/scissor/clearColor 这类每帧都读的常量走缓存更省。
struct gl_cache
{
    GLuint current_program = 0;
    GLuint bound_array_buffer = 0;
    GLuint bound_element_buffer = 0;
    GLuint bound_framebuffer = 0;
    GLuint bound_renderbuffer = 0;
    GLuint bound_vertex_array = 0;
    GLuint bound_texture[kMaxUnits] = {0};
    int active_unit = 0;

    int viewport[4] = {0, 0, 0, 0};
    int scissor[4] = {0, 0, 0, 0};
    float clear_color[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float clear_depth = 1.0f;
    float depth_range[2] = {0.0f, 1.0f};
    bool depth_test = false;
    bool blend = false;
    bool cull_face = false;
    bool scissor_test = false;
    bool depth_mask = true;
    bool color_mask[4] = {true, true, true, true};
    GLenum depth_func = GL_LEQUAL;

    int pack_alignment = 4;
    int unpack_alignment = 4;
    bool unpack_flip_y = false;
    bool unpack_premultiply = false;
};

} /* namespace */

// Diagnosis (WEBGLANCE_FBO_STATS = 1): Annex sizes per FBO and actual drawings.
// The goal is to answer"how much resolution did you run off the screen pass and how much drew?"
// 诊断用（WEBGLANCE_FBO_STATS=1）：每个 FBO 的附件尺寸与实际绘制量。
// 目的是回答“离屏 pass 到底跑在多少分辨率上、占了多少 draw”。
struct fbo_stat
{
    // Colour attachment (texture) actual dimensions
    // 颜色附件（纹理）实际尺寸
    int tw = -1, th = -1;
    // Depth/template attachment (renderbuffer)
    // 深度/模板附件（renderbuffer）实际尺寸
    int rw = -1, rh = -1;
    unsigned long long draws = 0, verts = 0;
};

struct webgl_ctx
{
    canvas_entry *owner = nullptr;
    GlanceasyContext *ctx = nullptr;
    // Actual drawing buffer size
    // 实际 drawingBuffer 尺寸
    int w = 0;
    int h = 0;
    // Logical dimensions seen on page
    // 页面看到的逻辑尺寸
    int canvas_w = 0;
    int canvas_h = 0;
    float render_scale = 1.0f;
    int version = 0;
    bool webgl2 = false;

    int max_texture_size = 4096;
    int max_vertex_attribs = 16;
    int max_texture_units = 8;

    gl_cache c;

    std::unordered_map<GLuint, shader_rec> shaders;
    std::unordered_map<GLuint, program_rec> programs;
    std::unordered_map<GLuint, std::vector<unsigned char>> buffers;
    // Shrink texture/render buffer/ FBO with drawing Buffer to determine whether the view should be scaled down.
    // 跟着 drawingBuffer 一起缩过的纹理/渲染缓冲/FBO，用来决定 viewport 要不要按比例缩。
    std::unordered_map<GLuint, char> tex_scaled;
    std::unordered_map<GLuint, char> rb_scaled;
    std::unordered_map<GLuint, char> fbo_scaled;

    // Texture level zero actual size
    // 纹理 level 0 的实际尺寸
    std::unordered_map<GLuint, int> tex_w, tex_h;
    // Renderbuffer actual pixel size
    // renderbuffer 实际像素尺寸
    std::unordered_map<GLuint, int> rb_w, rb_h;
    std::unordered_map<GLuint, fbo_stat> fbo_stats;
};

namespace
{

static void make_current(webgl_ctx *gl)
{
    if(!gl || !gl->ctx) return;
    if(glanceasyGetCurrentContext() != gl->ctx) glanceasyMakeCurrent(gl->ctx);
}

// The number of times cumulatively drawn and the number of points submitted (diagnostic use) by the currently bound FBO.
// 按“当前绑定的 FBO”累计绘制次数与提交的顶点数（诊断用）。
static void note_draw(webgl_ctx *gl, unsigned long long verts)
{
    fbo_stat &f = gl->fbo_stats[gl->c.bound_framebuffer];
    ++f.draws;
    f.verts += verts;
}

static void set_info(std::string &dst, const char *fallback)
{
    if(fallback && fallback[0]) dst = fallback;
}

static void read_shader_log(webgl_ctx *gl, GLuint shader, std::string &dst)
{
    make_current(gl);
    GLint len = 0;
    glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &len);
    if(len <= 1) { dst.clear(); return; }
    std::vector<char> buf((size_t) len + 1);
    GLsizei got = 0;
    glGetShaderInfoLog(shader, (GLsizei) buf.size(), &got, buf.data());
    dst.assign(buf.data(), (size_t) std::max<GLsizei>(0, got));
}

static void read_program_log(webgl_ctx *gl, GLuint program, std::string &dst)
{
    make_current(gl);
    GLint len = 0;
    glGetProgramiv(program, GL_INFO_LOG_LENGTH, &len);
    if(len <= 1) { dst.clear(); return; }
    std::vector<char> buf((size_t) len + 1);
    GLsizei got = 0;
    glGetProgramInfoLog(program, (GLsizei) buf.size(), &got, buf.data());
    dst.assign(buf.data(), (size_t) std::max<GLsizei>(0, got));
}

static shader_rec *shader_at(webgl_ctx *gl, unsigned shader)
{
    auto it = gl->shaders.find((GLuint) shader);
    return it == gl->shaders.end() ? nullptr : &it->second;
}

static program_rec *program_at(webgl_ctx *gl, unsigned program)
{
    auto it = gl->programs.find((GLuint) program);
    return it == gl->programs.end() ? nullptr : &it->second;
}

// Uniform calls must be made on the program that owns this localization. Order in which page to press WebGL
// First use programm and then pass uniform, so this usually doesn't trigger the switch; when it does, it syncs the cache.
// uniform 调用必须作用在拥有该 location 的 program 上。页面按 WebGL 的顺序
// 先 useProgram 再传 uniform，所以这里通常不触发切换；真触发了就同步缓存。
static void bind_program(webgl_ctx *gl, unsigned program)
{
    if(!gl || !program) return;
    if(gl->c.current_program == program) return;
    make_current(gl);
    glUseProgram((GLuint) program);
    gl->c.current_program = program;
}

static void update_limits(webgl_ctx *gl)
{
    make_current(gl);
    GLint v = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &v);
    if(v > 0) gl->max_texture_size = v;
    glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &v);
    if(v > 0) gl->max_vertex_attribs = v;
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &v);
    if(v > 0) gl->max_texture_units = std::min((int) v, kMaxUnits);
    // Eat what may have happened during initialization before the page gets Error to get it for the first time.
    // 把初始化期间可能产生的 error 吃掉，免得页面第一次 getError 就拿到它。
    while(glGetError() != GL_NO_ERROR) {}
}

} /* namespace */

// GLANCEASY_PIXEL_BUDGET : Drawing Buffer into the pixel budget (equilibria, no change in width).
// 0 means unlimited (the desktop default full resolution). The upper part of the canvas will zoom back into the CSS dimensions.
// So this is the first knob to be close to it.
// GLANCEASY_PIXEL_BUDGET：把 drawingBuffer 压到像素预算内（等比，长宽比不变）。
// 0 表示不限制（桌面默认全分辨率）。画布贴图时上层会把这块小图放大回 CSS 尺寸，
// 因此这档就是“能近似就近似”的第一个旋钮。
static void apply_pixel_budget(int &width, int &height)
{
    static const long long s_budget = [](void) -> long long {
        const char *e = std::getenv("GLANCEASY_PIXEL_BUDGET");
        return e ? std::atoll(e) : 0LL;
    }();
    if(s_budget <= 0) return;
    if((long long) width * (long long) height <= s_budget) return;
    double s = std::sqrt((double) s_budget / ((double) width * (double) height));
    int nw = (int) (width * s);
    int nh = (int) (height * s);
    if(nw < 1) nw = 1;
    if(nh < 1) nh = 1;
    while((long long) nw * (long long) nh > s_budget && (nw > 1 || nh > 1))
    {
        if(nw >= nh && nw > 1) --nw;
        else if(nh > 1) --nh;
        else break;
    }
    width = nw;
    height = nh;
}

webgl_ctx *webgl_create(canvas_entry *owner, int width, int height)
{
    if(width < 1) width = 1;
    if(height < 1) height = 1;
    const int logical_w = width;
    const int logical_h = height;
    apply_pixel_budget(width, height);

    webgl_ctx *gl = new webgl_ctx();
    gl->owner = owner;
    gl->w = width;
    gl->h = height;
    gl->canvas_w = logical_w;
    gl->canvas_h = logical_h;
    gl->render_scale = (float) width / (float) logical_w;
    gl->version = 2;
    gl->ctx = glanceasyCreateContextHandle(width, height);
    if(!gl->ctx)
    {
        std::fprintf(stderr, "[glanceasy] 创建 %dx%d 上下文失败\n", width, height);
        delete gl;
        return nullptr;
    }
    glanceasyMakeCurrent(gl->ctx);

    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glViewport(0, 0, width, height);
    glScissor(0, 0, width, height);
    gl->c.viewport[0] = 0; gl->c.viewport[1] = 0;
    gl->c.viewport[2] = width; gl->c.viewport[3] = height;
    gl->c.scissor[0] = 0; gl->c.scissor[1] = 0;
    gl->c.scissor[2] = width; gl->c.scissor[3] = height;

    update_limits(gl);
    return gl;
}

void webgl_destroy(webgl_ctx *gl)
{
    if(!gl) return;
    if(gl->ctx)
    {
        if(glanceasyGetCurrentContext() == gl->ctx) glanceasyMakeCurrent(nullptr);
        glanceasyDestroyContextHandle(gl->ctx);
    }
    delete gl;
}

int webgl_width(const webgl_ctx *gl) { return gl ? gl->w : 0; }
int webgl_height(const webgl_ctx *gl) { return gl ? gl->h : 0; }
void webgl_set_webgl2(webgl_ctx *gl, int enabled) { if(gl) gl->webgl2 = enabled != 0; }
int webgl_is_webgl2(const webgl_ctx *gl) { return gl && gl->webgl2 ? 1 : 0; }
void webgl_set_immediate_sw(webgl_ctx *gl, int) { (void) gl; }
int webgl_is_immediate_sw(const webgl_ctx *) { return 1; }
int webgl_frame_empty(const webgl_ctx *) { return 1; }

// GLANCEASY_PROF = 1: Accumulated time-consuming by type of call, used to locate the exact amount spent in a frame in drawing, clear,
// Texture Uploading or ReadPixels.
// GLANCEASY_PROF=1：按调用类别累计耗时，用来定位一帧里到底花在 draw、clear、
// 纹理上传还是 readPixels 上。
namespace
{
struct prof_slot
{
    double ms = 0.0;
    unsigned long long calls = 0;
};

prof_slot g_prof_draw, g_prof_clear, g_prof_tex, g_prof_read, g_prof_state;

static double prof_now()
{
    return (double) std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count() / 1e6;
}

static bool prof_on()
{
    static const bool s_on = std::getenv("GLANCEASY_PROF") != nullptr;
    return s_on;
}

struct prof_scope
{
    prof_slot &slot;
    double t0;
    explicit prof_scope(prof_slot &s) : slot(s), t0(prof_on() ? prof_now() : 0.0) {}
    ~prof_scope()
    {
        if(t0 > 0.0) { slot.ms += prof_now() - t0; ++slot.calls; }
    }
};
} /* namespace */

static bool fbo_stats_on()
{
    static const bool s_on = std::getenv("WEBGLANCE_FBO_STATS") != nullptr;
    return s_on;
}

// For every 10 frames, a snapshot and a zero count, the read drews/verts are"this 10 frames total".
// 每 10 帧打一次快照并清零计数，读到的 draws/verts 就是“这 10 帧合计”。
static void fbo_stats_dump(webgl_ctx *gl)
{
    if(!gl) return;
    std::fprintf(stderr, "[fbo] canvas=%dx%d buffer=%dx%d scale=%.3f fbos=%u\n",
                 gl->canvas_w, gl->canvas_h, gl->w, gl->h, (double) gl->render_scale,
                 (unsigned) gl->fbo_stats.size());
    for(auto &kv : gl->fbo_stats)
    {
        fbo_stat &f = kv.second;
        const int w = kv.first == 0 ? gl->w : (f.tw > 0 ? f.tw : f.rw);
        const int h = kv.first == 0 ? gl->h : (f.th > 0 ? f.th : f.rh);
        char sc = 0;
        auto it = gl->fbo_scaled.find(kv.first);
        if(it != gl->fbo_scaled.end()) sc = it->second;
        std::fprintf(stderr,
                     "[fbo] id=%u size=%dx%d color=%dx%d depth=%dx%d scaled=%d"
                     " draws=%llu verts=%llu fill=%lluMpx\n",
                     (unsigned) kv.first, w, h, f.tw, f.th, f.rw, f.rh, (int) sc,
                     f.draws, f.verts,
                     (unsigned long long) ((long long) (w > 0 ? w : 0) * (long long) (h > 0 ? h : 0) *
                                           (long long) f.draws / 1000000LL));
        f.draws = 0;
        f.verts = 0;
    }
}

static void glanceasy_stats_report(webgl_ctx *gl)
{
    static const bool s_on = std::getenv("GLANCEASY_STATS") != nullptr;
    if(!s_on) return;
    static int s_frame = 0;
    static double s_last = 0.0;
    static GlanceasyStats s_prev = {};
    static GlanceasyJitStats s_prev_jit = {};

    const double now = (double) std::chrono::duration_cast<std::chrono::microseconds>(
                           std::chrono::steady_clock::now().time_since_epoch()).count() / 1000.0;
    GlanceasyStats s = {};
    glanceasyGetStats(&s);
    GlanceasyJitStats j = {};
    glanceasyGetJitStats(&j);
    if(s_frame > 0)
    {
        std::fprintf(stderr,
                     "[glanceasy] f=%d dt=%.1fms draws=%llu verts=%llu frags=%llu written=%llu tris=%llu"
                     " jit=%llu/%llu/%llu/%llu\n",
                     s_frame, s_last > 0.0 ? now - s_last : 0.0,
                     (unsigned long long) (s.draw_calls - s_prev.draw_calls),
                     (unsigned long long) (s.vertices_submitted - s_prev.vertices_submitted),
                     (unsigned long long) (s.fragments_shaded - s_prev.fragments_shaded),
                     (unsigned long long) (s.fragments_written - s_prev.fragments_written),
                     (unsigned long long) (s.triangles_rasterised - s_prev.triangles_rasterised),
                     (unsigned long long) j.compile_attempts,
                     (unsigned long long) j.stages_compiled,
                     (unsigned long long) j.fallback_stages,
                     (unsigned long long) j.dispatches);
        if(prof_on())
        {
            const double tex_ms = (double) (j.texture_ns - s_prev_jit.texture_ns) / 1e6;
            const double builtin_ms = (double) (j.builtin_ns - s_prev_jit.builtin_ns) / 1e6;
            std::fprintf(stderr,
                         "[glanceasy-jit] frag_tex=%.1fms frag_builtin=%.1fms\n",
                         tex_ms, builtin_ms);
        }
        if(prof_on())
        {
            std::fprintf(stderr,
                         "[glanceasy-prof] draw=%.1fms/%llu clear=%.1fms/%llu tex=%.1fms/%llu"
                         " read=%.1fms/%llu state=%.1fms/%llu\n",
                         g_prof_draw.ms, g_prof_draw.calls, g_prof_clear.ms, g_prof_clear.calls,
                         g_prof_tex.ms, g_prof_tex.calls, g_prof_read.ms, g_prof_read.calls,
                         g_prof_state.ms, g_prof_state.calls);
        }
    }
    if(fbo_stats_on() && s_frame > 0 && (s_frame <= 5 || s_frame % 10 == 0)) fbo_stats_dump(gl);
    g_prof_draw = prof_slot();
    g_prof_clear = prof_slot();
    g_prof_tex = prof_slot();
    g_prof_read = prof_slot();
    g_prof_state = prof_slot();
    s_prev = s;
    s_prev_jit = j;
    (void) s_prev_jit;
    s_last = now;
    ++s_frame;
}

void webgl_flush(webgl_ctx *gl)
{
    if(!gl) return;
    make_current(gl);
    glFinish();
}
int webgl_version(const webgl_ctx *gl) { return gl ? gl->version : 0; }

void webgl_touch(webgl_ctx *gl)
{
    if(!gl) return;
    ++gl->version;
    if(gl->owner) canvas_touch(gl->owner);
}

int webgl_resize(webgl_ctx *gl, int width, int height)
{
    if(!gl || width < 1 || height < 1 || width > 4096 || height > 4096) return 0;
    apply_pixel_budget(width, height);
    const int logical_w = width;
    const int logical_h = height;
    apply_pixel_budget(width, height);
    if(gl->w == width && gl->h == height)
    {
        gl->canvas_w = logical_w;
        gl->canvas_h = logical_h;
        gl->render_scale = (float) width / (float) logical_w;
        return 1;
    }
    make_current(gl);
    if(!glanceasyResizeContext(gl->ctx, width, height)) return 0;
    gl->w = width;
    gl->h = height;
    gl->canvas_w = logical_w;
    gl->canvas_h = logical_h;
    gl->render_scale = (float) width / (float) logical_w;
    gl->c.viewport[0] = 0; gl->c.viewport[1] = 0;
    gl->c.viewport[2] = width; gl->c.viewport[3] = height;
    gl->c.scissor[0] = 0; gl->c.scissor[1] = 0;
    gl->c.scissor[2] = width; gl->c.scissor[3] = height;
    glViewport(0, 0, width, height);
    glScissor(0, 0, width, height);
    webgl_touch(gl);
    return 1;
}

canvas_entry *webgl_owner(webgl_ctx *gl) { return gl ? gl->owner : nullptr; }

static void glanceasy_stats_report(webgl_ctx *gl);
static int  map_internal_format(int internal_format, unsigned type);

const unsigned char *webgl_pixels(webgl_ctx *gl, int *width, int *height)
{
    if(!gl) return nullptr;
    make_current(gl);
    int w = 0, h = 0;
    const uint8_t *px = glanceasyGetPixels(&w, &h);
    if(width) *width = w > 0 ? w : gl->w;
    if(height) *height = h > 0 ? h : gl->h;
    glanceasy_stats_report(gl);
    if(std::getenv("GLANCEASY_DUMP_GL") && px)
    {
        static int n = 0;
        if(n < 3)
        {
            ++n;
            const int cx = w / 2, cy = h / 2;
            const uint8_t *m = px + ((size_t) cy * (size_t) w + (size_t) cx) * 4;
            std::fprintf(stderr, "[gl-dump] %dx%d px0=%u,%u,%u,%u mid=%u,%u,%u,%u\n", w, h,
                         px[0], px[1], px[2], px[3], m[0], m[1], m[2], m[3]);
        }
    }
    return (const unsigned char *) px;
}

/* ---------------------------------------------------------------- shader/program */

unsigned webgl_create_shader(webgl_ctx *gl, unsigned type)
{
    if(!gl || (type != GL_VERTEX_SHADER && type != GL_FRAGMENT_SHADER)) return 0;
    make_current(gl);
    GLuint id = glCreateShader((GLenum) type);
    if(!id) return 0;
    shader_rec s;
    s.type = (GLenum) type;
    gl->shaders.emplace(id, s);
    return id;
}

void webgl_delete_shader(webgl_ctx *gl, unsigned shader)
{
    if(!gl || !shader) return;
    make_current(gl);
    glDeleteShader((GLuint) shader);
    gl->shaders.erase((GLuint) shader);
}

int webgl_shader_source(webgl_ctx *gl, unsigned shader, const char *source)
{
    shader_rec *s = gl ? shader_at(gl, shader) : nullptr;
    if(!s) return 0;
    s->source = source ? source : "";
    make_current(gl);
    const GLchar *src = s->source.c_str();
    glShaderSource((GLuint) shader, 1, &src, nullptr);
    return 1;
}

const char *webgl_shader_source_text(webgl_ctx *gl, unsigned shader)
{
    shader_rec *s = gl ? shader_at(gl, shader) : nullptr;
    return s ? s->source.c_str() : "";
}

const char *webgl_shader_info(webgl_ctx *gl, unsigned shader)
{
    shader_rec *s = gl ? shader_at(gl, shader) : nullptr;
    return s ? s->info.c_str() : "";
}

int webgl_shader_compiled(webgl_ctx *gl, unsigned shader)
{
    if(!gl || !shader) return 0;
    make_current(gl);
    GLint ok = 0;
    glGetShaderiv((GLuint) shader, GL_COMPILE_STATUS, &ok);
    return ok ? 1 : 0;
}

unsigned webgl_shader_type(webgl_ctx *gl, unsigned shader)
{
    shader_rec *s = gl ? shader_at(gl, shader) : nullptr;
    return s ? s->type : 0;
}

int webgl_compile_shader(webgl_ctx *gl, unsigned shader)
{
    shader_rec *s = gl ? shader_at(gl, shader) : nullptr;
    if(!s) return 0;
    make_current(gl);
    glCompileShader((GLuint) shader);
    GLint ok = 0;
    glGetShaderiv((GLuint) shader, GL_COMPILE_STATUS, &ok);
    s->info.clear();
    read_shader_log(gl, (GLuint) shader, s->info);
    if(ok && s->info.empty()) s->info = "Glanceasy compile ok";
    return ok ? 1 : 0;
}

unsigned webgl_create_program(webgl_ctx *gl)
{
    if(!gl) return 0;
    make_current(gl);
    GLuint id = glCreateProgram();
    if(!id) return 0;
    gl->programs.emplace(id, program_rec{});
    return id;
}

void webgl_delete_program(webgl_ctx *gl, unsigned program)
{
    if(!gl || !program) return;
    make_current(gl);
    glDeleteProgram((GLuint) program);
    gl->programs.erase((GLuint) program);
    if(gl->c.current_program == program) gl->c.current_program = 0;
}

int webgl_attach_shader(webgl_ctx *gl, unsigned program, unsigned shader)
{
    if(!gl || !program || !shader) return 0;
    program_rec *p = program_at(gl, program);
    shader_rec *s = shader_at(gl, shader);
    if(!p || !s) return 0;
    make_current(gl);
    glAttachShader((GLuint) program, (GLuint) shader);
    if(s->type == GL_VERTEX_SHADER) p->vs = (GLuint) shader;
    else if(s->type == GL_FRAGMENT_SHADER) p->fs = (GLuint) shader;
    else return 0;
    return 1;
}

int webgl_link_program(webgl_ctx *gl, unsigned program)
{
    program_rec *p = gl ? program_at(gl, program) : nullptr;
    if(!p) return 0;
    make_current(gl);
    glLinkProgram((GLuint) program);
    GLint ok = 0;
    glGetProgramiv((GLuint) program, GL_LINK_STATUS, &ok);
    p->info.clear();
    read_program_log(gl, (GLuint) program, p->info);
    if(ok && p->info.empty()) p->info = "Glanceasy link ok";
    return ok ? 1 : 0;
}

const char *webgl_program_info(webgl_ctx *gl, unsigned program)
{
    program_rec *p = gl ? program_at(gl, program) : nullptr;
    return p ? p->info.c_str() : "";
}

int webgl_program_linked(webgl_ctx *gl, unsigned program)
{
    if(!gl || !program) return 0;
    make_current(gl);
    GLint ok = 0;
    glGetProgramiv((GLuint) program, GL_LINK_STATUS, &ok);
    return ok ? 1 : 0;
}

int webgl_program_active_attribs(webgl_ctx *gl, unsigned program)
{
    if(!gl || !program) return 0;
    make_current(gl);
    GLint n = 0;
    glGetProgramiv((GLuint) program, GL_ACTIVE_ATTRIBUTES, &n);
    return (int) n;
}

int webgl_program_active_uniforms(webgl_ctx *gl, unsigned program)
{
    if(!gl || !program) return 0;
    make_current(gl);
    GLint n = 0;
    glGetProgramiv((GLuint) program, GL_ACTIVE_UNIFORMS, &n);
    return (int) n;
}

int webgl_program_shader(webgl_ctx *gl, unsigned program, int fragment)
{
    program_rec *p = gl ? program_at(gl, program) : nullptr;
    if(!p) return 0;
    return (int) (fragment ? p->fs : p->vs);
}

int webgl_get_active_attrib(webgl_ctx *gl, unsigned program, int index,
                            const char **name, unsigned *type)
{
    if(!gl || !program || index < 0) return 0;
    make_current(gl);
    thread_local char name_buf[256];
    GLsizei len = 0;
    GLint size = 0;
    GLenum ty = 0;
    glGetActiveAttrib((GLuint) program, (GLuint) index, (GLsizei) sizeof(name_buf),
                      &len, &size, &ty, name_buf);
    if(len <= 0) return 0;
    name_buf[sizeof(name_buf) - 1] = '\0';
    if(name) *name = name_buf;
    if(type) *type = (unsigned) ty;
    return 1;
}

int webgl_get_active_uniform(webgl_ctx *gl, unsigned program, int index,
                             const char **name, unsigned *type, int *size_out)
{
    if(!gl || !program || index < 0) return 0;
    make_current(gl);
    thread_local char name_buf[256];
    GLsizei len = 0;
    GLint size = 0;
    GLenum ty = 0;
    glGetActiveUniform((GLuint) program, (GLuint) index, (GLsizei) sizeof(name_buf),
                       &len, &size, &ty, name_buf);
    if(len <= 0) return 0;
    name_buf[sizeof(name_buf) - 1] = '\0';
    if(name) *name = name_buf;
    if(type) *type = (unsigned) ty;
    if(size_out) *size_out = (int) size;
    return 1;
}

int webgl_use_program(webgl_ctx *gl, unsigned program)
{
    if(!gl) return 0;
    make_current(gl);
    glUseProgram((GLuint) program);
    gl->c.current_program = program;
    return 1;
}

int webgl_get_attrib_location(webgl_ctx *gl, unsigned program, const char *name)
{
    if(!gl || !program || !name) return -1;
    make_current(gl);
    return glGetAttribLocation((GLuint) program, name);
}

int webgl_get_uniform_location(webgl_ctx *gl, unsigned program, const char *name)
{
    if(!gl || !program || !name) return -1;
    make_current(gl);
    return glGetUniformLocation((GLuint) program, name);
}

/* ---------------------------------------------------------------- buffer/texture */

unsigned webgl_create_buffer(webgl_ctx *gl)
{
    if(!gl) return 0;
    make_current(gl);
    GLuint id = 0;
    glGenBuffers(1, &id);
    if(!id) return 0;
    gl->buffers.emplace(id, std::vector<unsigned char>{});
    return id;
}

void webgl_delete_buffer(webgl_ctx *gl, unsigned buffer)
{
    if(!gl || !buffer) return;
    make_current(gl);
    glDeleteBuffers(1, (const GLuint *) &buffer);
    gl->buffers.erase((GLuint) buffer);
    if(gl->c.bound_array_buffer == buffer) gl->c.bound_array_buffer = 0;
    if(gl->c.bound_element_buffer == buffer) gl->c.bound_element_buffer = 0;
}

void webgl_bind_buffer(webgl_ctx *gl, unsigned target, unsigned buffer)
{
    if(!gl) return;
    make_current(gl);
    glBindBuffer((GLenum) target, (GLuint) buffer);
    if(target == GL_ARRAY_BUFFER) gl->c.bound_array_buffer = buffer;
    else if(target == GL_ELEMENT_ARRAY_BUFFER) gl->c.bound_element_buffer = buffer;
}

void webgl_buffer_data(webgl_ctx *gl, unsigned target, const void *data, size_t bytes, unsigned usage)
{
    if(!gl) return;
    make_current(gl);
    glBufferData((GLenum) target, (GLsizeiptr) bytes, data, (GLenum) usage);
    GLint bound = 0;
    glGetIntegerv(target == GL_ARRAY_BUFFER ? GL_ARRAY_BUFFER_BINDING : GL_ELEMENT_ARRAY_BUFFER_BINDING, &bound);
    auto it = gl->buffers.find((GLuint) bound);
    if(it != gl->buffers.end())
    {
        it->second.assign(bytes, 0);
        if(data && bytes) std::memcpy(it->second.data(), data, bytes);
    }
}

void webgl_buffer_sub_data(webgl_ctx *gl, unsigned target, size_t offset, const void *data, size_t bytes)
{
    if(!gl || (!data && bytes)) return;
    make_current(gl);
    glBufferSubData((GLenum) target, (GLintptr) offset, (GLsizeiptr) bytes, data);
    GLint bound = 0;
    glGetIntegerv(target == GL_ARRAY_BUFFER ? GL_ARRAY_BUFFER_BINDING : GL_ELEMENT_ARRAY_BUFFER_BINDING, &bound);
    auto it = gl->buffers.find((GLuint) bound);
    if(it != gl->buffers.end() && offset + bytes <= it->second.size() && data)
        std::memcpy(it->second.data() + offset, data, bytes);
}

int webgl_get_buffer_sub_data(webgl_ctx *gl, unsigned target, size_t offset, void *out, size_t bytes)
{
    if(!gl || !out) return 0;
    GLuint id = target == GL_ARRAY_BUFFER ? gl->c.bound_array_buffer : gl->c.bound_element_buffer;
    auto it = gl->buffers.find(id);
    if(it == gl->buffers.end() || offset + bytes > it->second.size()) return 0;
    std::memcpy(out, it->second.data() + offset, bytes);
    return 1;
}

unsigned webgl_create_texture(webgl_ctx *gl)
{
    if(!gl) return 0;
    make_current(gl);
    GLuint id = 0;
    glGenTextures(1, &id);
    return id;
}

void webgl_delete_texture(webgl_ctx *gl, unsigned texture)
{
    if(!gl || !texture) return;
    make_current(gl);
    glDeleteTextures(1, (const GLuint *) &texture);
    for(int i = 0; i < kMaxUnits; ++i) if(gl->c.bound_texture[i] == texture) gl->c.bound_texture[i] = 0;
}

void webgl_bind_texture(webgl_ctx *gl, unsigned target, unsigned texture)
{
    if(!gl) return;
    make_current(gl);
    glBindTexture((GLenum) target, (GLuint) texture);
    if(target == GL_TEXTURE_2D) gl->c.bound_texture[gl->c.active_unit] = texture;
}

void webgl_active_texture(webgl_ctx *gl, unsigned unit)
{
    if(!gl) return;
    make_current(gl);
    glActiveTexture((GLenum) unit);
    if(unit >= GL_TEXTURE0 && unit < GL_TEXTURE0 + (unsigned) kMaxUnits)
        gl->c.active_unit = (int) (unit - GL_TEXTURE0);
}

/* ---------------------------------------------------------------- FBO / renderbuffer */

unsigned webgl_create_framebuffer(webgl_ctx *gl)
{
    if(!gl) return 0;
    make_current(gl);
    GLuint id = 0;
    glGenFramebuffers(1, &id);
    return id;
}

void webgl_delete_framebuffer(webgl_ctx *gl, unsigned framebuffer)
{
    if(!gl || !framebuffer) return;
    make_current(gl);
    glDeleteFramebuffers(1, (const GLuint *) &framebuffer);
    if(gl->c.bound_framebuffer == framebuffer) gl->c.bound_framebuffer = 0;
}

void webgl_bind_framebuffer(webgl_ctx *gl, unsigned target, unsigned framebuffer)
{
    if(!gl) return;
    make_current(gl);
    glBindFramebuffer((GLenum) target, (GLuint) framebuffer);
    if(target == GL_FRAMEBUFFER || target == GL_DRAW_FRAMEBUFFER)
        gl->c.bound_framebuffer = framebuffer;
}

int webgl_framebuffer_texture2d(webgl_ctx *gl, unsigned target, unsigned attachment,
                                unsigned textarget, unsigned texture, int level)
{
    if(!gl) return 0;
    make_current(gl);
    { auto it = gl->tex_scaled.find((GLuint) texture); if(gl->c.bound_framebuffer) gl->fbo_scaled[gl->c.bound_framebuffer] = (it != gl->tex_scaled.end() && it->second) ? 1 : 0; }
    { auto iw = gl->tex_w.find((GLuint) texture); if(iw != gl->tex_w.end() && gl->c.bound_framebuffer) { fbo_stat &f = gl->fbo_stats[gl->c.bound_framebuffer]; f.tw = iw->second; f.th = gl->tex_h[(GLuint) texture]; } }
    glFramebufferTexture2D((GLenum) target, (GLenum) attachment, (GLenum) textarget,
                           (GLuint) texture, level);
    return 1;
}

unsigned webgl_check_framebuffer_status(webgl_ctx *gl, unsigned target)
{
    if(!gl) return 0;
    make_current(gl);
    return (unsigned) glCheckFramebufferStatus((GLenum) target);
}

unsigned webgl_create_renderbuffer(webgl_ctx *gl)
{
    if(!gl) return 0;
    make_current(gl);
    GLuint id = 0;
    glGenRenderbuffers(1, &id);
    return id;
}

void webgl_bind_renderbuffer(webgl_ctx *gl, unsigned target, unsigned renderbuffer)
{
    if(!gl) return;
    make_current(gl);
    glBindRenderbuffer((GLenum) target, (GLuint) renderbuffer);
    gl->c.bound_renderbuffer = renderbuffer;
}

void webgl_delete_renderbuffer(webgl_ctx *gl, unsigned renderbuffer)
{
    if(!gl || !renderbuffer) return;
    make_current(gl);
    glDeleteRenderbuffers(1, (const GLuint *) &renderbuffer);
    if(gl->c.bound_renderbuffer == renderbuffer) gl->c.bound_renderbuffer = 0;
}

void webgl_renderbuffer_storage(webgl_ctx *gl, unsigned target, unsigned internal_format, int w, int h)
{
    if(!gl) return;
    make_current(gl);
    char rb_scaled = 0;
    if(w == gl->canvas_w && h == gl->canvas_h) { w = gl->w; h = gl->h; rb_scaled = 1; }
    if(gl->c.bound_renderbuffer) { gl->rb_scaled[gl->c.bound_renderbuffer] = rb_scaled; gl->rb_w[gl->c.bound_renderbuffer] = w; gl->rb_h[gl->c.bound_renderbuffer] = h; }
    glRenderbufferStorage((GLenum) target, (GLenum) map_internal_format((int) internal_format, 0), w, h);
}

void webgl_framebuffer_renderbuffer(webgl_ctx *gl, unsigned target, unsigned attachment,
                                    unsigned renderbuffer_target, unsigned renderbuffer)
{
    if(!gl) return;
    make_current(gl);
    { auto it = gl->rb_scaled.find((GLuint) renderbuffer); if(attachment == GL_DEPTH_ATTACHMENT && gl->c.bound_framebuffer && it != gl->rb_scaled.end() && it->second) gl->fbo_scaled[gl->c.bound_framebuffer] = 1; }
    { auto iw = gl->rb_w.find((GLuint) renderbuffer); if(iw != gl->rb_w.end() && gl->c.bound_framebuffer) { fbo_stat &f = gl->fbo_stats[gl->c.bound_framebuffer]; f.rw = iw->second; f.rh = gl->rb_h[(GLuint) renderbuffer]; } }
    glFramebufferRenderbuffer((GLenum) target, (GLenum) attachment,
                              (GLenum) renderbuffer_target, (GLuint) renderbuffer);
}

/* ---------------------------------------------------------------- vertex attributes */

void webgl_enable_vertex_attrib(webgl_ctx *gl, unsigned index, int enabled)
{
    if(!gl) return;
    make_current(gl);
    if(enabled) glEnableVertexAttribArray(index);
    else glDisableVertexAttribArray(index);
}

void webgl_vertex_attrib_pointer(webgl_ctx *gl, unsigned index, int size, unsigned type, int normalized,
                                 int stride, size_t offset)
{
    if(!gl) return;
    make_current(gl);
    glVertexAttribPointer(index, size, (GLenum) type, normalized ? GL_TRUE : GL_FALSE,
                          stride, (const void *) (uintptr_t) offset);
}

/* ---------------------------------------------------------------- uniform */

void webgl_uniform_matrix4(webgl_ctx *gl, unsigned program, int location, int transpose, const float *v)
{
    if(!gl || location < 0 || !v) return;
    bind_program(gl, program);
    glUniformMatrix4fv(location, 1, transpose ? GL_TRUE : GL_FALSE, v);
}

// Matt2/mat3 must use the corresponding gl UniformMatrix2fv /3fv. I'll expand them to 4x4 and then adjust them.
// Gl UniformMatrix4fv acts directly on the status of mat2/mat3, GL Here.
// INVALID_OPERATION, uniform maintains zero.
// Presses the vertex to its original point, leaving the entire page with a black screen.
// mat2/mat3 必须用对应的 glUniformMatrix2fv/3fv。把它们扩成 4×4 再调
// glUniformMatrix4fv 会作用在 mat2/mat3 的 location 上，GL 直接给
// INVALID_OPERATION，uniform 保持全零（halo 的 view_transform 就是这样
// 把顶点全压到原点，整页只剩黑屏）。
void webgl_uniform_matrix3(webgl_ctx *gl, unsigned program, int location, int transpose, const float *v)
{
    if(!gl || location < 0 || !v) return;
    bind_program(gl, program);
    glUniformMatrix3fv(location, 1, transpose ? GL_TRUE : GL_FALSE, v);
}

void webgl_uniform_matrix2(webgl_ctx *gl, unsigned program, int location, int transpose, const float *v)
{
    if(!gl || location < 0 || !v) return;
    bind_program(gl, program);
    glUniformMatrix2fv(location, 1, transpose ? GL_TRUE : GL_FALSE, v);
}

void webgl_uniform4(webgl_ctx *gl, unsigned program, int location, const float *v)
{
    if(!gl || location < 0 || !v) return;
    bind_program(gl, program);
    glUniform4fv(location, 1, v);
}

void webgl_uniform3(webgl_ctx *gl, unsigned program, int location, const float *v)
{
    if(!gl || location < 0 || !v) return;
    bind_program(gl, program);
    glUniform3fv(location, 1, v);
}

void webgl_uniform2(webgl_ctx *gl, unsigned program, int location, const float *v)
{
    if(!gl || location < 0 || !v) return;
    bind_program(gl, program);
    glUniform2fv(location, 1, v);
}

void webgl_uniform1f(webgl_ctx *gl, unsigned program, int location, float v)
{
    if(!gl || location < 0) return;
    bind_program(gl, program);
    glUniform1f(location, v);
}

void webgl_uniform1i(webgl_ctx *gl, unsigned program, int location, int v)
{
    if(!gl || location < 0) return;
    bind_program(gl, program);
    glUniform1i(location, v);
}

void webgl_uniform1fv(webgl_ctx *gl, unsigned program, int location, const float *v, int count)
{
    if(!gl || location < 0 || !v || count <= 0) return;
    bind_program(gl, program);
    glUniform1fv(location, count, v);
}

void webgl_uniform1iv(webgl_ctx *gl, unsigned program, int location, const int *v, int count)
{
    if(!gl || location < 0 || !v || count <= 0) return;
    bind_program(gl, program);
    glUniform1iv(location, count, v);
}

/* ---------------------------------------------------------------- draw */

void webgl_draw_arrays(webgl_ctx *gl, unsigned mode, int first, int count)
{
    if(!gl || count <= 0) return;
    make_current(gl);
    prof_scope prof(g_prof_draw);
    note_draw(gl, (unsigned long long) count);
    glDrawArrays((GLenum) mode, first, count);
    webgl_touch(gl);
}

void webgl_draw_elements(webgl_ctx *gl, unsigned mode, int count, unsigned type, size_t offset)
{
    if(!gl || count <= 0) return;
    make_current(gl);
    prof_scope prof(g_prof_draw);
    note_draw(gl, (unsigned long long) count);
    glDrawElements((GLenum) mode, count, (GLenum) type, (const void *) (uintptr_t) offset);
    webgl_touch(gl);
}

unsigned webgl_create_vertex_array(webgl_ctx *gl)
{
    if(!gl) return 0;
    make_current(gl);
    GLuint id = 0;
    glGenVertexArrays(1, &id);
    return id;
}

void webgl_bind_vertex_array(webgl_ctx *gl, unsigned array)
{
    if(!gl) return;
    make_current(gl);
    glBindVertexArray((GLuint) array);
    gl->c.bound_vertex_array = array;
}

void webgl_delete_vertex_array(webgl_ctx *gl, unsigned array)
{
    if(!gl || !array) return;
    make_current(gl);
    glDeleteVertexArrays(1, (const GLuint *) &array);
    if(gl->c.bound_vertex_array == array) gl->c.bound_vertex_array = 0;
}

int webgl_is_vertex_array(webgl_ctx *gl, unsigned array)
{
    if(!gl || !array) return 0;
    make_current(gl);
    return glIsVertexArray((GLuint) array) ? 1 : 0;
}

void webgl_vertex_attrib_divisor(webgl_ctx *gl, unsigned index, unsigned divisor)
{
    if(!gl) return;
    make_current(gl);
    glVertexAttribDivisor(index, divisor);
}

void webgl_draw_arrays_instanced(webgl_ctx *gl, unsigned mode, int first, int count, int instances)
{
    if(!gl || count <= 0 || instances <= 0) return;
    make_current(gl);
    note_draw(gl, (unsigned long long) count * (unsigned long long) instances);
    glDrawArraysInstanced((GLenum) mode, first, count, instances);
    webgl_touch(gl);
}

void webgl_draw_elements_instanced(webgl_ctx *gl, unsigned mode, int count, unsigned type,
                                   size_t offset, int instances)
{
    if(!gl || count <= 0 || instances <= 0) return;
    make_current(gl);
    note_draw(gl, (unsigned long long) count * (unsigned long long) instances);
    glDrawElementsInstanced((GLenum) mode, count, (GLenum) type,
                            (const void *) (uintptr_t) offset, instances);
    webgl_touch(gl);
}

void webgl_draw_buffers(webgl_ctx *gl, int count, const unsigned *bufs)
{
    if(!gl || count <= 0 || !bufs) return;
    make_current(gl);
    std::vector<GLenum> list((size_t) count);
    for(int i = 0; i < count; ++i) list[(size_t) i] = (GLenum) bufs[i];
    glDrawBuffers(count, list.data());
}

void webgl_read_buffer(webgl_ctx *gl, unsigned mode)
{
    if(!gl) return;
    make_current(gl);
    glReadBuffer((GLenum) mode);
}

void webgl_blit_framebuffer(webgl_ctx *gl, int sx0, int sy0, int sx1, int sy1,
                            int dx0, int dy0, int dx1, int dy1, unsigned mask, unsigned filter)
{
    if(!gl) return;
    make_current(gl);
    glBlitFramebuffer(sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1,
                      (GLbitfield) mask, (GLenum) filter);
}

void webgl_clear_buffer_fv(webgl_ctx *gl, unsigned buffer, int drawbuffer, const float *v)
{
    if(!gl || !v) return;
    make_current(gl);
    glClearBufferfv((GLenum) buffer, drawbuffer, v);
}

void webgl_clear_buffer_iv(webgl_ctx *gl, unsigned buffer, int drawbuffer, const int *v)
{
    if(!gl || !v) return;
    make_current(gl);
    glClearBufferiv((GLenum) buffer, drawbuffer, v);
}

void webgl_clear_buffer_uiv(webgl_ctx *gl, unsigned buffer, int drawbuffer, const unsigned *v)
{
    if(!gl || !v) return;
    make_current(gl);
    glClearBufferuiv((GLenum) buffer, drawbuffer, v);
}

void webgl_clear_buffer_fi(webgl_ctx *gl, unsigned buffer, int drawbuffer, float depth, int stencil)
{
    if(!gl) return;
    make_current(gl);
    glClearBufferfi((GLenum) buffer, drawbuffer, depth, stencil);
}

/* ---------------------------------------------------------------- state */

void webgl_viewport(webgl_ctx *gl, int x, int y, int w, int h)
{
    if(!gl) return;
    make_current(gl);
    float vscale = (gl->c.bound_framebuffer == 0 || gl->fbo_scaled[gl->c.bound_framebuffer]) ? gl->render_scale : 1.0f;
    glViewport((GLint) std::lround(x * vscale), (GLint) std::lround(y * vscale),
               (GLsizei) std::lround(w * vscale), (GLsizei) std::lround(h * vscale));
    gl->c.viewport[0] = x; gl->c.viewport[1] = y;
    gl->c.viewport[2] = w; gl->c.viewport[3] = h;
}

void webgl_clear_color(webgl_ctx *gl, float r, float g, float b, float a)
{
    if(!gl) return;
    make_current(gl);
    glClearColor(r, g, b, a);
    gl->c.clear_color[0] = r; gl->c.clear_color[1] = g;
    gl->c.clear_color[2] = b; gl->c.clear_color[3] = a;
}

void webgl_clear(webgl_ctx *gl, unsigned mask)
{
    if(!gl) return;
    make_current(gl);
    prof_scope prof(g_prof_clear);
    glClear((GLbitfield) mask);
}

void webgl_enable(webgl_ctx *gl, unsigned cap, int enabled)
{
    if(!gl) return;
    make_current(gl);
    if(enabled) glEnable((GLenum) cap);
    else glDisable((GLenum) cap);
    if(cap == GL_DEPTH_TEST) gl->c.depth_test = enabled != 0;
    else if(cap == GL_BLEND) gl->c.blend = enabled != 0;
    else if(cap == GL_CULL_FACE) gl->c.cull_face = enabled != 0;
    else if(cap == GL_SCISSOR_TEST) gl->c.scissor_test = enabled != 0;
}

void webgl_depth_func(webgl_ctx *gl, unsigned func)
{
    if(!gl) return;
    make_current(gl);
    glDepthFunc((GLenum) func);
    gl->c.depth_func = (GLenum) func;
}

void webgl_blend_func(webgl_ctx *gl, unsigned src, unsigned dst)
{
    if(!gl) return;
    make_current(gl);
    glBlendFunc((GLenum) src, (GLenum) dst);
}

void webgl_blend_func_separate(webgl_ctx *gl, unsigned src_rgb, unsigned dst_rgb, unsigned src_a, unsigned dst_a)
{
    if(!gl) return;
    make_current(gl);
    glBlendFuncSeparate((GLenum) src_rgb, (GLenum) dst_rgb, (GLenum) src_a, (GLenum) dst_a);
}

void webgl_blend_equation(webgl_ctx *gl, unsigned mode)
{
    if(!gl) return;
    make_current(gl);
    glBlendEquation((GLenum) mode);
}

void webgl_blend_equation_separate(webgl_ctx *gl, unsigned mode_rgb, unsigned mode_alpha)
{
    if(!gl) return;
    make_current(gl);
    glBlendEquationSeparate((GLenum) mode_rgb, (GLenum) mode_alpha);
}

void webgl_clear_depth(webgl_ctx *gl, float depth)
{
    if(!gl) return;
    make_current(gl);
    glClearDepthf(depth);
    gl->c.clear_depth = depth;
}

void webgl_clear_stencil(webgl_ctx *gl, int value)
{
    if(!gl) return;
    make_current(gl);
    glClearStencil(value);
}

void webgl_stencil_mask(webgl_ctx *gl, unsigned mask)
{
    if(!gl) return;
    make_current(gl);
    glStencilMask(mask);
}

void webgl_stencil_func(webgl_ctx *gl, unsigned func, int ref, unsigned mask)
{
    if(!gl) return;
    make_current(gl);
    glStencilFunc((GLenum) func, ref, mask);
}

void webgl_stencil_op(webgl_ctx *gl, unsigned sfail, unsigned dpfail, unsigned dppass)
{
    if(!gl) return;
    make_current(gl);
    glStencilOp((GLenum) sfail, (GLenum) dpfail, (GLenum) dppass);
}

void webgl_depth_range(webgl_ctx *gl, float near_val, float far_val)
{
    if(!gl) return;
    make_current(gl);
    glDepthRangef(near_val, far_val);
    gl->c.depth_range[0] = near_val; gl->c.depth_range[1] = far_val;
}

void webgl_cull_face(webgl_ctx *gl, unsigned mode)
{
    if(!gl) return;
    make_current(gl);
    glCullFace((GLenum) mode);
}

void webgl_front_face(webgl_ctx *gl, unsigned mode)
{
    if(!gl) return;
    make_current(gl);
    glFrontFace((GLenum) mode);
}

void webgl_color_mask(webgl_ctx *gl, int r, int g, int b, int a)
{
    if(!gl) return;
    make_current(gl);
    glColorMask(r ? GL_TRUE : GL_FALSE, g ? GL_TRUE : GL_FALSE,
                b ? GL_TRUE : GL_FALSE, a ? GL_TRUE : GL_FALSE);
    gl->c.color_mask[0] = r != 0; gl->c.color_mask[1] = g != 0;
    gl->c.color_mask[2] = b != 0; gl->c.color_mask[3] = a != 0;
}

void webgl_depth_mask(webgl_ctx *gl, int flag)
{
    if(!gl) return;
    make_current(gl);
    glDepthMask(flag ? GL_TRUE : GL_FALSE);
    gl->c.depth_mask = flag != 0;
}

void webgl_line_width(webgl_ctx *gl, float width)
{
    if(!gl) return;
    make_current(gl);
    glLineWidth(width);
}

void webgl_polygon_offset(webgl_ctx *gl, float factor, float units)
{
    if(!gl) return;
    make_current(gl);
    glPolygonOffset(factor, units);
}

void webgl_scissor(webgl_ctx *gl, int x, int y, int w, int h)
{
    if(!gl) return;
    make_current(gl);
    float sscale = (gl->c.bound_framebuffer == 0 || gl->fbo_scaled[gl->c.bound_framebuffer]) ? gl->render_scale : 1.0f;
    glScissor((GLint) std::lround(x * sscale), (GLint) std::lround(y * sscale),
              (GLsizei) std::lround(w * sscale), (GLsizei) std::lround(h * sscale));
    gl->c.scissor[0] = x; gl->c.scissor[1] = y;
    gl->c.scissor[2] = w; gl->c.scissor[3] = h;
}

void webgl_pixel_storei(webgl_ctx *gl, unsigned pname, int value)
{
    if(!gl) return;
    if(pname == 0x9240u) { gl->c.unpack_flip_y = value != 0; return; }
    if(pname == 0x9241u) { gl->c.unpack_premultiply = value != 0; return; }
    make_current(gl);
    glPixelStorei((GLenum) pname, value);
    if(pname == GL_PACK_ALIGNMENT) gl->c.pack_alignment = value;
    else if(pname == GL_UNPACK_ALIGNMENT) gl->c.unpack_alignment = value;
}

unsigned webgl_get_error(webgl_ctx *gl)
{
    if(!gl) return 0x0502u;
    make_current(gl);
    GLenum e = glGetError();
    switch(e)
    {
        case GL_NO_ERROR: return 0;
        case GL_INVALID_ENUM: return 0x0500u;
        case GL_INVALID_VALUE: return 0x0501u;
        case GL_INVALID_OPERATION: return 0x0502u;
        case GL_OUT_OF_MEMORY: return 0x0505u;
        case GL_INVALID_FRAMEBUFFER_OPERATION: return 0x0506u;
        default: return (unsigned) e;
    }
}

int webgl_get_parameter_int(webgl_ctx *gl, unsigned pname, int fallback)
{
    if(!gl) return fallback;
    switch(pname)
    {
        case 0x0D33: return gl->max_texture_size;      /* MAX_TEXTURE_SIZE */
        case 0x8869: return gl->max_vertex_attribs;    /* MAX_VERTEX_ATTRIBS */
        case 0x8872: return gl->max_texture_units;     /* MAX_TEXTURE_IMAGE_UNITS */
        case 0x8B4C: return 4;                         /* MAX_VERTEX_TEXTURE_IMAGE_UNITS */
        case 0x8B4D: return gl->max_texture_units;     /* MAX_COMBINED_TEXTURE_IMAGE_UNITS */
        // MAX_DRAW_BUFFERS is exposed as eight
        // MAX_DRAW_BUFFERS 保守按 8 暴露
        case 0x8DFC: return 8;
        case 0x8DFB: return 64;
        case 0x8DFD: return 64;
        case 0x851C: return gl->max_texture_size;      /* MAX_CUBE_MAP_TEXTURE_SIZE */
        case 0x84E8: return gl->max_texture_size;
        case 0x8CDF: return 1;                         /* MAX_COLOR_ATTACHMENTS */
        case 0x8073: return gl->max_texture_size;      /* MAX_3D_TEXTURE_SIZE */
        case 0x88FF: return 256;                       /* MAX_ARRAY_TEXTURE_LAYERS */
        case 0x8824: return 1;
        case 0x8A2F: case 0x8A30: case 0x8A2B: case 0x8A2D: return 0;
        case 0x84FD: return 0;
        case 0x8D57: return 0;
        case 0x8D6B: return -1;
        case 0x85B5: return (int) gl->c.bound_vertex_array;
        case 0x8A28: return 0;
        case 0x88ED: case 0x88EF: return 0;
        case 0x8B8D: return (int) gl->c.current_program;
        case 0x8894: return (int) gl->c.bound_array_buffer;
        case 0x8895: return (int) gl->c.bound_element_buffer;
        case 0x8069: return (int) gl->c.bound_texture[gl->c.active_unit];
        case 0x84E0: return gl->c.active_unit + 0x84C0;
        case 0x8CA6: return (int) gl->c.bound_framebuffer;
        case 0x8CA7: return (int) gl->c.bound_renderbuffer;
        case 0x0D05: return gl->c.pack_alignment;
        case 0x0CF5: return gl->c.unpack_alignment;
        case 0x9240: return gl->c.unpack_flip_y ? 1 : 0;
        case 0x9241: return gl->c.unpack_premultiply ? 1 : 0;
        case 0x0B71: return gl->c.depth_test ? 1 : 0;
        case 0x0BE2: return gl->c.blend ? 1 : 0;
        case 0x0B44: return gl->c.cull_face ? 1 : 0;
        case 0x0C11: return gl->c.scissor_test ? 1 : 0;
        case 0x0B72: return gl->c.depth_mask ? 1 : 0;
        // DEPTH_RANGE Length, page is usually not used
        // DEPTH_RANGE 的长度，页面一般不用
        case 0x0B70: return 2;
        default: return fallback;
    }
}

int webgl_get_parameter_array(webgl_ctx *gl, unsigned pname, float *out, int max)
{
    if(!gl || !out || max <= 0) return 0;
    switch(pname)
    {
        case 0x0BA2: /* VIEWPORT */
            if(max < 4) return 0;
            for(int i = 0; i < 4; ++i) out[i] = (float) gl->c.viewport[i];
            return 4;
        case 0x0C10: /* SCISSOR_BOX */
            if(max < 4) return 0;
            for(int i = 0; i < 4; ++i) out[i] = (float) gl->c.scissor[i];
            return 4;
        case 0x0D3A: /* MAX_VIEWPORT_DIMS */
            if(max < 2) return 0;
            out[0] = (float) gl->max_texture_size;
            out[1] = (float) gl->max_texture_size;
            return 2;
        case 0x0C22: /* COLOR_CLEAR_VALUE */
            if(max < 4) return 0;
            for(int i = 0; i < 4; ++i) out[i] = gl->c.clear_color[i];
            return 4;
        case 0x0C23: /* COLOR_WRITEMASK */
            if(max < 4) return 0;
            for(int i = 0; i < 4; ++i) out[i] = gl->c.color_mask[i] ? 1.0f : 0.0f;
            return 4;
        case 0x0B73: /* DEPTH_CLEAR_VALUE */
            out[0] = gl->c.clear_depth;
            return 1;
        case 0x0B70: /* DEPTH_RANGE */
            if(max < 2) return 0;
            out[0] = gl->c.depth_range[0];
            out[1] = gl->c.depth_range[1];
            return 2;
        case 0x846D: /* ALIASED_POINT_SIZE_RANGE */
        case 0x846E: /* ALIASED_LINE_WIDTH_RANGE */
            if(max < 2) return 0;
            out[0] = 1.0f;
            out[1] = 1.0f;
            return 2;
        default: return 0;
    }
}

const char *webgl_get_string(webgl_ctx *gl, unsigned pname)
{
    switch(pname)
    {
        case 0x1F00: return "webglance";
        case 0x1F01: return "Glanceasy CPU GLES";
        case 0x1F02:
            return gl && gl->webgl2 ? "WebGL 2.0 (Glanceasy CPU GLES)"
                                    : "WebGL 1.0 (Glanceasy CPU GLES)";
        case 0x8B8C:
            return gl && gl->webgl2 ? "WebGL GLSL ES 3.00 (Glanceasy CPU GLES)"
                                    : "WebGL GLSL ES 1.0 (Glanceasy CPU GLES)";
        case 0x1F03: return "";
        default: return "";
    }
}

/* ---------------------------------------------------------------- pixels/textures */

// WebGL1 of WEBGL_depth_texture done without width GL_DEPTH_COMPONENT (0x1902)
// Internalformat, ES3 only for bandwidth DEPTH_COMPONENT16 /24/32F. Here you press type to fill the width,
// Tdj/tdl such library FBO direct sentence INCOMPLETE_ATTACHMENT interrupts the entire page JS.
// WebGL1 的 WEBGL_depth_texture 用不带宽度的 GL_DEPTH_COMPONENT(0x1902) 做
// internalformat，ES3 只认带位宽的 DEPTH_COMPONENT16/24/32F。这里按 type 补位宽，
// 免得 tdj/tdl 这类库的 FBO 直接判 INCOMPLETE_ATTACHMENT 把整页 JS 打断。
static int map_internal_format(int internal_format, unsigned type)
{
    if(internal_format == 0x1902) /* GL_DEPTH_COMPONENT */
    {
        switch(type)
        {
            case GL_UNSIGNED_INT: return GL_DEPTH_COMPONENT24;
            case GL_FLOAT: return GL_DEPTH_COMPONENT32F;
            default: return GL_DEPTH_COMPONENT16;
        }
    }
    if(internal_format == 0x84F9) /* GL_DEPTH_STENCIL */
        return GL_DEPTH24_STENCIL8;
    return internal_format;
}

void webgl_read_pixels(webgl_ctx *gl, int x, int y, int w, int h, unsigned format, unsigned type, void *out)
{
    if(!gl || !out) return;
    make_current(gl);
    glPixelStorei(GL_PACK_ALIGNMENT, gl->c.pack_alignment);
    prof_scope prof(g_prof_read);
    glReadPixels(x, y, w, h, (GLenum) format, (GLenum) type, out);
}

void webgl_tex_image2d(webgl_ctx *gl, unsigned target, int level, int internal_format, int w, int h, int border,
                       unsigned format, unsigned type, const void *data)
{
    if(!gl) return;
    make_current(gl);
    glPixelStorei(GL_UNPACK_ALIGNMENT, gl->c.unpack_alignment);
    prof_scope prof(g_prof_tex);
    int tw = w, th = h;
    bool cube_face = (target >= 0x8515 && target <= 0x851A);
    // Allows loss of precision: to reduce the texture of all empty data (i.e., rendering the target) by render_scale,
    // This way the whole screen pass like bloom/ reflect/ shadow also follows down resolution.
    // 允许损失精度：把所有空数据（即渲染目标）纹理一并按 render_scale 缩小，
    // 这样离屏 bloom / 折射 / 阴影等整屏 pass 也跟着降分辨率。
    static int s_scale_targets = -1;
    if(s_scale_targets < 0)
    {
        const char *e = std::getenv("GLANCEASY_SCALE_TARGETS");
        s_scale_targets = e ? (std::atoi(e) != 0) : 1;
    }
    if(!data && level == 0 && w >= 16 && h >= 16 &&
       ((w == gl->canvas_w && h == gl->canvas_h) || cube_face || s_scale_targets))
    {
        tw = std::max(1, (int) std::lround(w * gl->render_scale));
        th = std::max(1, (int) std::lround(h * gl->render_scale));
    }
    { GLint bt = 0; glGetIntegerv(target == GL_TEXTURE_2D ? GL_TEXTURE_BINDING_2D : GL_TEXTURE_BINDING_CUBE_MAP, &bt); if(bt) { gl->tex_scaled[(GLuint) bt] = (tw != w || th != h) ? 1 : 0; if(level == 0) { gl->tex_w[(GLuint) bt] = tw; gl->tex_h[(GLuint) bt] = th; } } }
    glTexImage2D((GLenum) target, level, map_internal_format(internal_format, type), tw, th, border,
                 (GLenum) format, (GLenum) type, data);
}

void webgl_tex_image2d_canvas(webgl_ctx *gl, unsigned target, int level, int internal_format,
                              int w, int h, int border, unsigned format, unsigned type,
                              const unsigned char *rgba)
{
    if(!gl || !rgba || w <= 0 || h <= 0) return;
    if(!gl->c.unpack_flip_y && !gl->c.unpack_premultiply)
    {
        webgl_tex_image2d(gl, target, level, internal_format, w, h, border, format, type, rgba);
        return;
    }
    size_t row = (size_t) w * 4;
    std::vector<unsigned char> tmp((size_t) h * row);
    for(int y = 0; y < h; ++y)
    {
        int src_y = gl->c.unpack_flip_y ? (h - 1 - y) : y;
        const unsigned char *src = rgba + (size_t) src_y * row;
        unsigned char *dst = tmp.data() + (size_t) y * row;
        if(gl->c.unpack_premultiply)
        {
            for(int x = 0; x < w; ++x)
            {
                unsigned a = src[x * 4 + 3];
                dst[x * 4 + 0] = (unsigned char) ((src[x * 4 + 0] * a + 127) / 255);
                dst[x * 4 + 1] = (unsigned char) ((src[x * 4 + 1] * a + 127) / 255);
                dst[x * 4 + 2] = (unsigned char) ((src[x * 4 + 2] * a + 127) / 255);
                dst[x * 4 + 3] = (unsigned char) a;
            }
        }
        else std::memcpy(dst, src, row);
    }
    webgl_tex_image2d(gl, target, level, internal_format, w, h, border, format, type, tmp.data());
}

void webgl_tex_sub_image2d(webgl_ctx *gl, unsigned target, int level, int x, int y, int w, int h,
                           unsigned format, unsigned type, const void *data)
{
    if(!gl || !data) return;
    make_current(gl);
    glPixelStorei(GL_UNPACK_ALIGNMENT, gl->c.unpack_alignment);
    glTexSubImage2D((GLenum) target, level, x, y, w, h, (GLenum) format, (GLenum) type, data);
}

void webgl_tex_sub_image2d_canvas(webgl_ctx *gl, unsigned target, int level, int x, int y,
                                  int src_w, int src_h, unsigned format, unsigned type,
                                  const unsigned char *rgba)
{
    if(!gl || !rgba || src_w <= 0 || src_h <= 0) return;
    if(!gl->c.unpack_flip_y && !gl->c.unpack_premultiply)
    {
        webgl_tex_sub_image2d(gl, target, level, x, y, src_w, src_h, format, type, rgba);
        return;
    }
    size_t row = (size_t) src_w * 4;
    std::vector<unsigned char> tmp((size_t) src_h * row);
    for(int y = 0; y < src_h; ++y)
    {
        int src_y = gl->c.unpack_flip_y ? (src_h - 1 - y) : y;
        const unsigned char *src = rgba + (size_t) src_y * row;
        unsigned char *dst = tmp.data() + (size_t) y * row;
        if(gl->c.unpack_premultiply)
        {
            for(int col = 0; col < src_w; ++col)
            {
                unsigned a = src[col * 4 + 3];
                dst[col * 4 + 0] = (unsigned char) ((src[col * 4 + 0] * a + 127) / 255);
                dst[col * 4 + 1] = (unsigned char) ((src[col * 4 + 1] * a + 127) / 255);
                dst[col * 4 + 2] = (unsigned char) ((src[col * 4 + 2] * a + 127) / 255);
                dst[col * 4 + 3] = (unsigned char) a;
            }
        }
        else std::memcpy(dst, src, row);
    }
    webgl_tex_sub_image2d(gl, target, level, x, y, src_w, src_h, format, type, tmp.data());
}

void webgl_tex_parameteri(webgl_ctx *gl, unsigned target, unsigned pname, int value)
{
    if(!gl) return;
    make_current(gl);
    glTexParameteri((GLenum) target, (GLenum) pname, value);
}

void webgl_generate_mipmap(webgl_ctx *gl, unsigned target)
{
    if(!gl) return;
    make_current(gl);
    prof_scope prof(g_prof_tex);
    glGenerateMipmap((GLenum) target);
}

void webgl_tex_storage2d(webgl_ctx *gl, unsigned target, int levels, unsigned internal_format, int w, int h)
{
    if(!gl) return;
    make_current(gl);
    glTexStorage2D((GLenum) target, levels, (GLenum) internal_format, w, h);
}

void webgl_tex_storage3d(webgl_ctx *gl, unsigned target, int levels, unsigned internal_format,
                         int w, int h, int d)
{
    if(!gl) return;
    make_current(gl);
    glTexStorage3D((GLenum) target, levels, (GLenum) internal_format, w, h, d);
}

void webgl_tex_image3d(webgl_ctx *gl, unsigned target, int level, unsigned internal_format,
                       int w, int h, int d, int border, unsigned format, unsigned type, const void *data)
{
    if(!gl) return;
    make_current(gl);
    glTexImage3D((GLenum) target, level, (GLint) map_internal_format((int) internal_format, type), w, h, d, border,
                 (GLenum) format, (GLenum) type, data);
}

void webgl_tex_sub_image3d(webgl_ctx *gl, unsigned target, int level, int x, int y, int z,
                           int w, int h, int d, unsigned format, unsigned type, const void *data)
{
    if(!gl) return;
    make_current(gl);
    glTexSubImage3D((GLenum) target, level, x, y, z, w, h, d, (GLenum) format, (GLenum) type, data);
}

} /* namespace mini_ele */
