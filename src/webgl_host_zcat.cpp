/*
 * webgl_host_zcat.cpp —— WebGL 1/2 宿主的 ZCat GLES 后端。
 *
 * 与 webgl_host.cpp（PortableGL 后端）导出同一套 webgl_* API，但底层不再
 * include PortableGL，所有 GL 调用都进入 zcat_gles 的状态机。每个 canvas
 * 持有自己的 zgl_context，切 canvas 时用 zglMakeCurrent。
 *
 * 这里仍保留 WebGL 宿主的对象句柄语义：句柄就是 GL 名字；shader/program
 * 的源码与 info log 另存一份，便于 getShaderSource / getShaderInfoLog。
 * buffer 另存 CPU 影子，只服务 WebGL2 的 getBufferSubData（ZCat GLES 没有
 * 这个 GLES 入口）。
 */
#include "webgl_host.h"
#include "canvas_host.h"
#include "zcat/gles_zcat.h"

#include <algorithm>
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

} /* namespace */

struct webgl_ctx
{
    canvas_entry *owner = nullptr;
    zgl_context  *zgl = nullptr;
    int w = 0;
    int h = 0;
    int version = 0;
    bool webgl2 = false;

    int max_texture_size = 2048;
    int max_vertex_attribs = 8;
    int max_texture_units = 8;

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
    float clear_color[4] = {0, 0, 0, 0};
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

    std::unordered_map<GLuint, shader_rec> shaders;
    std::unordered_map<GLuint, program_rec> programs;
    std::unordered_map<GLuint, std::vector<unsigned char>> buffers;

    std::vector<unsigned char> rgba;
    std::vector<unsigned char> flip;
    int outlined_version = -1;
};

namespace
{

static void make_current(webgl_ctx *gl)
{
    if(!gl || !gl->zgl) return;
    if(zglGetCurrentContext() != gl->zgl) zglMakeCurrent(gl->zgl);
}

static webgl_ctx *current_ctx()
{
    /* 只在非常薄的查询入口使用；正常路径都由 webgl_* 的 gl 参数显式绑定。 */
    return nullptr;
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

static int uniform_location(webgl_ctx *gl, unsigned program, const char *name)
{
    if(!gl || !program || !name) return -1;
    make_current(gl);
    return glGetUniformLocation((GLuint) program, name);
}

static int attrib_location(webgl_ctx *gl, unsigned program, const char *name)
{
    if(!gl || !program || !name) return -1;
    make_current(gl);
    return glGetAttribLocation((GLuint) program, name);
}

static void update_limits(webgl_ctx *gl)
{
    make_current(gl);
    GLint v = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &v); if(v > 0) gl->max_texture_size = v;
    glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &v); if(v > 0) gl->max_vertex_attribs = v;
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &v); if(v > 0) gl->max_texture_units = std::min(v, kMaxUnits);
}

} /* namespace */

/* 把 drawingBuffer 压到像素预算内（等比，长宽比不变）。
 * 默认 360000 像素（600×600 量级）；ZCAT_PIXEL_BUDGET=0 表示不限制。 */
static void apply_pixel_budget(int &width, int &height)
{
    static const long long s_budget = [](void) -> long long {
        const char *e = std::getenv("ZCAT_PIXEL_BUDGET");
        return e ? std::atoll(e) : 360000LL;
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
    if(std::getenv("ZCAT_DEBUG_BUDGET"))
        std::fprintf(stderr, "[webgl] 像素预算 %lld：请求 %dx%d -> 渲染 %dx%d\n",
                     s_budget, width, height, nw, nh);
    width = nw;
    height = nh;
}

webgl_ctx *webgl_create(canvas_entry *owner, int width, int height)
{
    if(width < 1 || height < 1 || width > 4096 || height > 4096) return nullptr;

    /* 像素预算：drawingBuffer 常常远大于它在窗口里的显示区域（aquarium 的 canvas 属性
     * 写 1024×1024，窗口只有 716×599），超出的那些像素永远不会被看到，但软光栅要为
     * 它们付全部填充成本。按总像素数等比缩下来，长宽比不变，页面的投影与构图不变，
     * 只是内部分辨率降低、合成时放大。ZCAT_PIXEL_BUDGET=0 关闭。 */
    apply_pixel_budget(width, height);

    webgl_ctx *gl = new webgl_ctx();
    gl->owner = owner;
    gl->w = width;
    gl->h = height;
    gl->zgl = zglCreateContextHandle(width, height);
    if(!gl->zgl)
    {
        delete gl;
        return nullptr;
    }
    zglMakeCurrent(gl->zgl);

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glViewport(0, 0, width, height);
    glScissor(0, 0, width, height);

    gl->viewport[0] = 0;
    gl->viewport[1] = 0;
    gl->viewport[2] = width;
    gl->viewport[3] = height;
    gl->scissor[0] = 0;
    gl->scissor[1] = 0;
    gl->scissor[2] = width;
    gl->scissor[3] = height;
    update_limits(gl);

    std::fprintf(stderr, "[webgl] ZCat GLES %dx%d 上下文就绪\n", width, height);
    return gl;
}

void webgl_destroy(webgl_ctx *gl)
{
    if(!gl) return;
    if(gl->zgl) zglDestroyContextHandle(gl->zgl);
    delete gl;
}

int webgl_width(const webgl_ctx *gl) { return gl ? gl->w : 0; }
int webgl_height(const webgl_ctx *gl) { return gl ? gl->h : 0; }
void webgl_set_webgl2(webgl_ctx *gl, int enabled) { if(gl) gl->webgl2 = enabled != 0; }
int webgl_is_webgl2(const webgl_ctx *gl) { return gl && gl->webgl2 ? 1 : 0; }
void webgl_set_zcat(webgl_ctx *gl, int) { (void) gl; }
int webgl_is_zcat(const webgl_ctx *) { return 1; }
int webgl_zcat_frame_empty(const webgl_ctx *) { return 1; }
void webgl_flush(webgl_ctx *gl) { if(gl) { make_current(gl); glFinish(); } }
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
    if(gl->w == width && gl->h == height) return 1;
    if(!zglResizeContext(gl->zgl, width, height)) return 0;
    make_current(gl);
    gl->w = width;
    gl->h = height;
    gl->rgba.clear();
    gl->flip.clear();
    gl->viewport[0] = 0; gl->viewport[1] = 0; gl->viewport[2] = width; gl->viewport[3] = height;
    gl->scissor[0] = 0; gl->scissor[1] = 0; gl->scissor[2] = width; gl->scissor[3] = height;
    glViewport(0, 0, width, height);
    glScissor(0, 0, width, height);
    webgl_touch(gl);
    return 1;
}

canvas_entry *webgl_owner(webgl_ctx *gl) { return gl ? gl->owner : nullptr; }

/* ZCAT_FLAT 的 Zdog 式收边：在最终 RGBA 上找相邻颜色断层，压一条深色
 * 1px 轮廓。只作用于读回路径，不改 GLES/WebGL 的绘制语义；默认模式
 * 不进入这个函数。 */
static void zdog_edge_outline(unsigned char *px, int w, int h)
{
    if(!px || w <= 1 || h <= 1) return;
    size_t n = (size_t) w * (size_t) h * 4;
    static const unsigned char pal[][3] = {
        {  8,  20,  24}, { 14,  74,  74}, { 27, 122, 114}, { 63, 174, 159},
        {111, 216, 204}, {159, 230, 216}, {217, 200, 158}, {230, 122,  94},
        {232, 181,  74}, {110, 126, 122}, {239, 247, 240}, { 43,  59,  74}
    };
    if(std::getenv("ZCAT_ZDOG_QUANT"))
    {
    for(int y = 0; y < h; ++y)
        for(int x = 0; x < w; ++x)
        {
            size_t i = ((size_t) y * (size_t) w + (size_t) x) * 4;
            if(px[i + 3] < 20) continue;
            int best = 0, bd = 1 << 30;
            for(int k = 0; k < (int) (sizeof(pal) / sizeof(pal[0])); ++k)
            {
                int dr = (int) px[i] - (int) pal[k][0];
                int dg = (int) px[i + 1] - (int) pal[k][1];
                int db = (int) px[i + 2] - (int) pal[k][2];
                int d = dr * dr + dg * dg + db * db;
                if(d < bd) { bd = d; best = k; }
            }
            px[i] = pal[best][0];
            px[i + 1] = pal[best][1];
            px[i + 2] = pal[best][2];
        }
    }
    std::vector<unsigned char> src(px, px + n);
    for(int y = 0; y < h; ++y)
        for(int x = 0; x < w; ++x)
        {
            size_t i = ((size_t) y * (size_t) w + (size_t) x) * 4;
            if(src[i + 3] < 20) continue;
            int best = 0;
            const int dx[2] = {1, 0};
            const int dy[2] = {0, 1};
            for(int k = 0; k < 2; ++k)
            {
                int xx = x + dx[k], yy = y + dy[k];
                if(xx >= w || yy >= h) continue;
                size_t j = ((size_t) yy * (size_t) w + (size_t) xx) * 4;
                if(src[j + 3] < 20) { best = 255; break; }
                int dr = std::abs((int) src[i] - (int) src[j]);
                int dg = std::abs((int) src[i + 1] - (int) src[j + 1]);
                int db = std::abs((int) src[i + 2] - (int) src[j + 2]);
                best = std::max(best, std::max(dr, std::max(dg, db)));
            }
            if(best > 78)
            {
                px[i] = 32;
                px[i + 1] = 30;
                px[i + 2] = 38;
                px[i + 3] = 255;
            }
        }
}

const unsigned char *webgl_pixels(webgl_ctx *gl, int *width, int *height)
{
    if(!gl) return nullptr;
    make_current(gl);
    size_t need = (size_t) gl->w * (size_t) gl->h * 4;
    if(gl->rgba.size() != need) gl->rgba.resize(need);
    if(gl->flip.size() != need) gl->flip.resize(need);

    GLuint bound = gl->bound_framebuffer;
    if(bound) glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, gl->w, gl->h, GL_RGBA, GL_UNSIGNED_BYTE, gl->flip.data());
    if(bound) glBindFramebuffer(GL_FRAMEBUFFER, bound);

    for(int y = 0; y < gl->h; ++y)
    {
        const unsigned char *src = gl->flip.data() + (size_t) (gl->h - 1 - y) * (size_t) gl->w * 4;
        unsigned char *dst = gl->rgba.data() + (size_t) y * (size_t) gl->w * 4;
        std::memcpy(dst, src, (size_t) gl->w * 4);
    }
    if(std::getenv("ZCAT_ZDOG") && std::getenv("ZCAT_ZDOG_EDGE") && gl->outlined_version != gl->version)
    {
        zdog_edge_outline(gl->rgba.data(), gl->w, gl->h);
        gl->outlined_version = gl->version;
    }
    if(width) *width = gl->w;
    if(height) *height = gl->h;
    if(std::getenv("ZCAT_DUMP_GL") && gl->rgba.size() >= 4)
    {
        static int n = 0;
        if(n < 3)
        {
            n++;
            const unsigned char *q = gl->rgba.data();
            std::fprintf(stderr, "[gl-dump] %dx%d px0=%d,%d,%d,%d mid=%d,%d,%d,%d\n", gl->w, gl->h, q[0],
                         q[1], q[2], q[3],
                         q[((size_t) (gl->h / 2) * (size_t) gl->w + (size_t) (gl->w / 2)) * 4 + 0],
                         q[((size_t) (gl->h / 2) * (size_t) gl->w + (size_t) (gl->w / 2)) * 4 + 1],
                         q[((size_t) (gl->h / 2) * (size_t) gl->w + (size_t) (gl->w / 2)) * 4 + 2],
                         q[((size_t) (gl->h / 2) * (size_t) gl->w + (size_t) (gl->w / 2)) * 4 + 3]);
            /* 有多少像素偏离左上角色（用来判断 GL 里除了渐变底色还有没有物体） */
            int diff = 0;
            for(size_t i = 0; i < gl->rgba.size(); i += 4)
            {
                int d = std::abs((int) gl->rgba[i + 0] - (int) q[0]) +
                        std::abs((int) gl->rgba[i + 1] - (int) q[1]) +
                        std::abs((int) gl->rgba[i + 2] - (int) q[2]);
                if(d > 12) ++diff;
            }
            std::fprintf(stderr, "[gl-dump] diffpx=%d/%d\n", diff, gl->w * gl->h);
        }
    }
    return gl->rgba.data();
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
    if(ok && s->info.empty()) s->info = "ZCat GLES compile ok";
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
    if(gl->current_program == program) gl->current_program = 0;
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
    if(ok && p->info.empty()) p->info = "ZCat GLES link ok";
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
                             const char **name, unsigned *type)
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
    return 1;
}

int webgl_use_program(webgl_ctx *gl, unsigned program)
{
    if(!gl) return 0;
    make_current(gl);
    glUseProgram((GLuint) program);
    gl->current_program = program;
    return 1;
}

int webgl_get_attrib_location(webgl_ctx *gl, unsigned program, const char *name)
{
    return attrib_location(gl, program, name);
}

int webgl_get_uniform_location(webgl_ctx *gl, unsigned program, const char *name)
{
    return uniform_location(gl, program, name);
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
    if(gl->bound_array_buffer == buffer) gl->bound_array_buffer = 0;
    if(gl->bound_element_buffer == buffer) gl->bound_element_buffer = 0;
}

void webgl_bind_buffer(webgl_ctx *gl, unsigned target, unsigned buffer)
{
    if(!gl) return;
    make_current(gl);
    glBindBuffer((GLenum) target, (GLuint) buffer);
    if(target == GL_ARRAY_BUFFER) gl->bound_array_buffer = buffer;
    else if(target == GL_ELEMENT_ARRAY_BUFFER) gl->bound_element_buffer = buffer;
}

void webgl_buffer_data(webgl_ctx *gl, unsigned target, const void *data, size_t bytes, unsigned usage)
{
    if(!gl) return;
    make_current(gl);
    glBufferData((GLenum) target, (GLsizeiptr) bytes, data, (GLenum) usage);
    GLuint id = target == GL_ARRAY_BUFFER ? gl->bound_array_buffer : gl->bound_element_buffer;
    auto it = gl->buffers.find(id);
    if(it != gl->buffers.end())
    {
        it->second.assign(bytes, 0);
        if(data && bytes) std::memcpy(it->second.data(), data, bytes);
    }
}

void webgl_buffer_sub_data(webgl_ctx *gl, unsigned target, size_t offset, const void *data, size_t bytes)
{
    if(!gl || !data) return;
    make_current(gl);
    glBufferSubData((GLenum) target, (GLintptr) offset, (GLsizeiptr) bytes, data);
    GLuint id = target == GL_ARRAY_BUFFER ? gl->bound_array_buffer : gl->bound_element_buffer;
    auto it = gl->buffers.find(id);
    if(it != gl->buffers.end() && offset + bytes <= it->second.size())
        std::memcpy(it->second.data() + offset, data, bytes);
}

int webgl_get_buffer_sub_data(webgl_ctx *gl, unsigned target, size_t offset, void *out, size_t bytes)
{
    if(!gl || !out) return 0;
    GLuint id = target == GL_ARRAY_BUFFER ? gl->bound_array_buffer : gl->bound_element_buffer;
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
    for(int i = 0; i < kMaxUnits; ++i) if(gl->bound_texture[i] == texture) gl->bound_texture[i] = 0;
}

void webgl_bind_texture(webgl_ctx *gl, unsigned target, unsigned texture)
{
    if(!gl) return;
    make_current(gl);
    glBindTexture((GLenum) target, (GLuint) texture);
    if(target == GL_TEXTURE_2D) gl->bound_texture[gl->active_unit] = texture;
}

void webgl_active_texture(webgl_ctx *gl, unsigned unit)
{
    if(!gl) return;
    make_current(gl);
    glActiveTexture((GLenum) unit);
    if(unit >= GL_TEXTURE0 && unit < GL_TEXTURE0 + kMaxUnits)
        gl->active_unit = (int) (unit - GL_TEXTURE0);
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
    if(gl->bound_framebuffer == framebuffer) gl->bound_framebuffer = 0;
}

void webgl_bind_framebuffer(webgl_ctx *gl, unsigned target, unsigned framebuffer)
{
    if(!gl) return;
    make_current(gl);
    glBindFramebuffer((GLenum) target, (GLuint) framebuffer);
    if(target == GL_FRAMEBUFFER || target == GL_DRAW_FRAMEBUFFER)
        gl->bound_framebuffer = framebuffer;
}

int webgl_framebuffer_texture2d(webgl_ctx *gl, unsigned target, unsigned attachment,
                                unsigned textarget, unsigned texture, int level)
{
    if(!gl) return 0;
    make_current(gl);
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
    gl->bound_renderbuffer = renderbuffer;
}

void webgl_delete_renderbuffer(webgl_ctx *gl, unsigned renderbuffer)
{
    if(!gl || !renderbuffer) return;
    make_current(gl);
    glDeleteRenderbuffers(1, (const GLuint *) &renderbuffer);
    if(gl->bound_renderbuffer == renderbuffer) gl->bound_renderbuffer = 0;
}

void webgl_renderbuffer_storage(webgl_ctx *gl, unsigned target, unsigned internal_format, int w, int h)
{
    if(!gl) return;
    make_current(gl);
    glRenderbufferStorage((GLenum) target, (GLenum) internal_format, w, h);
}

void webgl_framebuffer_renderbuffer(webgl_ctx *gl, unsigned target, unsigned attachment,
                                    unsigned renderbuffer_target, unsigned renderbuffer)
{
    if(!gl) return;
    make_current(gl);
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
    make_current(gl);
    glUniformMatrix4fv(location, 1, transpose ? GL_TRUE : GL_FALSE, v);
}

void webgl_uniform4(webgl_ctx *gl, unsigned, int location, const float *v)
{
    if(!gl || location < 0 || !v) return;
    make_current(gl);
    glUniform4fv(location, 1, v);
}

void webgl_uniform3(webgl_ctx *gl, unsigned, int location, const float *v)
{
    if(!gl || location < 0 || !v) return;
    make_current(gl);
    glUniform3fv(location, 1, v);
}

void webgl_uniform2(webgl_ctx *gl, unsigned, int location, const float *v)
{
    if(!gl || location < 0 || !v) return;
    make_current(gl);
    glUniform2fv(location, 1, v);
}

void webgl_uniform1f(webgl_ctx *gl, unsigned, int location, float v)
{
    if(!gl || location < 0) return;
    make_current(gl);
    glUniform1f(location, v);
}

void webgl_uniform1i(webgl_ctx *gl, unsigned, int location, int v)
{
    if(!gl || location < 0) return;
    make_current(gl);
    glUniform1i(location, v);
}

/* ---------------------------------------------------------------- draw */

void webgl_draw_arrays(webgl_ctx *gl, unsigned mode, int first, int count)
{
    if(!gl || count <= 0) return;
    make_current(gl);
    glDrawArrays((GLenum) mode, first, count);
    webgl_touch(gl);
}

void webgl_draw_elements(webgl_ctx *gl, unsigned mode, int count, unsigned type, size_t offset)
{
    if(!gl || count <= 0) return;
    make_current(gl);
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
    gl->bound_vertex_array = array;
}

void webgl_delete_vertex_array(webgl_ctx *gl, unsigned array)
{
    if(!gl || !array) return;
    make_current(gl);
    glDeleteVertexArrays(1, (const GLuint *) &array);
    if(gl->bound_vertex_array == array) gl->bound_vertex_array = 0;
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
    glDrawArraysInstanced((GLenum) mode, first, count, instances);
    webgl_touch(gl);
}

void webgl_draw_elements_instanced(webgl_ctx *gl, unsigned mode, int count, unsigned type,
                                   size_t offset, int instances)
{
    if(!gl || count <= 0 || instances <= 0) return;
    make_current(gl);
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
    glViewport(x, y, w, h);
    gl->viewport[0] = x; gl->viewport[1] = y; gl->viewport[2] = w; gl->viewport[3] = h;
}

void webgl_clear_color(webgl_ctx *gl, float r, float g, float b, float a)
{
    if(!gl) return;
    make_current(gl);
    glClearColor(r, g, b, a);
    gl->clear_color[0] = r; gl->clear_color[1] = g; gl->clear_color[2] = b; gl->clear_color[3] = a;
}

void webgl_clear(webgl_ctx *gl, unsigned mask)
{
    if(!gl) return;
    make_current(gl);
    glClear((GLbitfield) mask);
}

void webgl_enable(webgl_ctx *gl, unsigned cap, int enabled)
{
    if(!gl) return;
    make_current(gl);
    if(enabled) glEnable((GLenum) cap);
    else glDisable((GLenum) cap);
    if(cap == GL_DEPTH_TEST) gl->depth_test = enabled != 0;
    else if(cap == GL_BLEND) gl->blend = enabled != 0;
    else if(cap == GL_CULL_FACE) gl->cull_face = enabled != 0;
    else if(cap == GL_SCISSOR_TEST) gl->scissor_test = enabled != 0;
}

void webgl_depth_func(webgl_ctx *gl, unsigned func)
{
    if(!gl) return;
    make_current(gl);
    glDepthFunc((GLenum) func);
    gl->depth_func = (GLenum) func;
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
    gl->clear_depth = depth;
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
    gl->depth_range[0] = near_val;
    gl->depth_range[1] = far_val;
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
    glColorMask(r ? GL_TRUE : GL_FALSE, g ? GL_TRUE : GL_FALSE, b ? GL_TRUE : GL_FALSE, a ? GL_TRUE : GL_FALSE);
    gl->color_mask[0] = r != 0; gl->color_mask[1] = g != 0;
    gl->color_mask[2] = b != 0; gl->color_mask[3] = a != 0;
}

void webgl_depth_mask(webgl_ctx *gl, int flag)
{
    if(!gl) return;
    make_current(gl);
    glDepthMask(flag ? GL_TRUE : GL_FALSE);
    gl->depth_mask = flag != 0;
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
    glScissor(x, y, w, h);
    gl->scissor[0] = x; gl->scissor[1] = y; gl->scissor[2] = w; gl->scissor[3] = h;
}

void webgl_pixel_storei(webgl_ctx *gl, unsigned pname, int value)
{
    if(!gl) return;
    if(pname == 0x9240u) { gl->unpack_flip_y = value != 0; return; }
    if(pname == 0x9241u) { gl->unpack_premultiply = value != 0; return; }
    make_current(gl);
    glPixelStorei((GLenum) pname, value);
    if(pname == GL_PACK_ALIGNMENT) gl->pack_alignment = value;
    else if(pname == GL_UNPACK_ALIGNMENT) gl->unpack_alignment = value;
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
        case 0x0D33: return gl->max_texture_size;
        case 0x8869: return gl->max_vertex_attribs;
        case 0x8872: return gl->max_texture_units;
        case 0x8B4C: return 4; /* MAX_VERTEX_TEXTURE_IMAGE_UNITS：electroShock 用它判断顶点纹理取址 */
        case 0x8B4D: return gl->max_texture_units;
        case 0x8DFC: return 8;
        case 0x8DFB: return 64;
        case 0x8DFD: return 64;
        case 0x851C: return gl->max_texture_size;
        case 0x84E8: return gl->max_texture_size;
        case 0x8CDF: return 1;
        case 0x8073: return gl->max_texture_size;
        case 0x88FF: return 256;
        case 0x8824: return 1;
        case 0x8A2F: return 0;
        case 0x8A30: return 0;
        case 0x8A2B: return 0;
        case 0x8A2D: return 0;
        case 0x84FD: return 0;
        case 0x8D57: return 0;
        case 0x8D6B: return -1;
        case 0x85B5: return (int) gl->bound_vertex_array;
        case 0x8A28: return 0;
        case 0x88ED: return 0;
        case 0x88EF: return 0;
        case 0x8B8D: return (int) gl->current_program;
        case 0x8894: return (int) gl->bound_array_buffer;
        case 0x8895: return (int) gl->bound_element_buffer;
        case 0x8069: return (int) gl->bound_texture[gl->active_unit];
        case 0x84E0: return gl->active_unit + 0x84C0;
        case 0x8CA6: return (int) gl->bound_framebuffer;
        case 0x8CA7: return (int) gl->bound_renderbuffer;
        case 0x0D05: return gl->pack_alignment;
        case 0x0CF5: return gl->unpack_alignment;
        case 0x9240: return gl->unpack_flip_y ? 1 : 0;
        case 0x9241: return gl->unpack_premultiply ? 1 : 0;
        case 0x0B71: return gl->depth_test ? 1 : 0;
        case 0x0BE2: return gl->blend ? 1 : 0;
        case 0x0B44: return gl->cull_face ? 1 : 0;
        case 0x0C11: return gl->scissor_test ? 1 : 0;
        case 0x0B72: return 0; /* DEPTH_WRITEMASK 近似 */
        default: return fallback;
    }
}

int webgl_get_parameter_array(webgl_ctx *gl, unsigned pname, float *out, int max)
{
    if(!gl || !out || max <= 0) return 0;
    switch(pname)
    {
        case 0x0BA2:
            if(max < 4) return 0;
            for(int i = 0; i < 4; ++i) out[i] = (float) gl->viewport[i];
            return 4;
        case 0x0C10:
            if(max < 4) return 0;
            for(int i = 0; i < 4; ++i) out[i] = (float) gl->scissor[i];
            return 4;
        case 0x0D3A:
            if(max < 2) return 0;
            out[0] = (float) gl->max_texture_size;
            out[1] = (float) gl->max_texture_size;
            return 2;
        case 0x0C22:
            if(max < 4) return 0;
            for(int i = 0; i < 4; ++i) out[i] = gl->clear_color[i];
            return 4;
        case 0x0C23:
            if(max < 4) return 0;
            for(int i = 0; i < 4; ++i) out[i] = gl->color_mask[i] ? 1.0f : 0.0f;
            return 4;
        case 0x0B73:
            out[0] = gl->clear_depth;
            return 1;
        case 0x0B70:
            if(max < 2) return 0;
            out[0] = gl->depth_range[0];
            out[1] = gl->depth_range[1];
            return 2;
        case 0x846D:
        case 0x846E:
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
        case 0x1F01: return "webglance ZCat GLES";
        case 0x1F02: return gl && gl->webgl2 ? "WebGL 2.0 (webglance ZCat GLES)" : "WebGL 1.0 (webglance ZCat GLES)";
        case 0x8B8C: return gl && gl->webgl2 ? "WebGL GLSL ES 3.00 (webglance ZCat GLES)" : "WebGL GLSL ES 1.0 (webglance ZCat GLES)";
        case 0x1F03: return "";
        default: return "";
    }
}

/* ---------------------------------------------------------------- pixels/textures */

void webgl_read_pixels(webgl_ctx *gl, int x, int y, int w, int h, unsigned format, unsigned type, void *out)
{
    if(!gl || !out) return;
    make_current(gl);
    glReadPixels(x, y, w, h, (GLenum) format, (GLenum) type, out);
}

void webgl_tex_image2d(webgl_ctx *gl, unsigned target, int level, int internal_format, int w, int h, int border,
                       unsigned format, unsigned type, const void *data)
{
    if(!gl) return;
    make_current(gl);
    glTexImage2D((GLenum) target, level, internal_format, w, h, border,
                 (GLenum) format, (GLenum) type, data);
}

void webgl_tex_image2d_canvas(webgl_ctx *gl, unsigned target, int level, int internal_format,
                              int w, int h, int border, unsigned format, unsigned type,
                              const unsigned char *rgba)
{
    if(!gl || !rgba || w <= 0 || h <= 0) return;
    if(!gl->unpack_flip_y && !gl->unpack_premultiply)
    {
        webgl_tex_image2d(gl, target, level, internal_format, w, h, border, format, type, rgba);
        return;
    }
    size_t row = (size_t) w * 4;
    std::vector<unsigned char> tmp((size_t) h * row);
    for(int y = 0; y < h; ++y)
    {
        int src_y = gl->unpack_flip_y ? (h - 1 - y) : y;
        const unsigned char *src = rgba + (size_t) src_y * row;
        unsigned char *dst = tmp.data() + (size_t) y * row;
        if(gl->unpack_premultiply)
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
    glTexSubImage2D((GLenum) target, level, x, y, w, h, (GLenum) format, (GLenum) type, data);
}

void webgl_tex_sub_image2d_canvas(webgl_ctx *gl, unsigned target, int level, int x, int y,
                                  int src_w, int src_h, unsigned format, unsigned type,
                                  const unsigned char *rgba)
{
    if(!gl || !rgba || src_w <= 0 || src_h <= 0) return;
    if(!gl->unpack_flip_y && !gl->unpack_premultiply)
    {
        webgl_tex_sub_image2d(gl, target, level, x, y, src_w, src_h, format, type, rgba);
        return;
    }
    size_t row = (size_t) src_w * 4;
    std::vector<unsigned char> tmp((size_t) src_h * row);
    for(int y = 0; y < src_h; ++y)
    {
        int src_y = gl->unpack_flip_y ? (src_h - 1 - y) : y;
        const unsigned char *src = rgba + (size_t) src_y * row;
        unsigned char *dst = tmp.data() + (size_t) y * row;
        if(gl->unpack_premultiply)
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
    if(target != GL_TEXTURE_2D) return; /* 3D/array 纹理在 ZCat 里只占位 */
    make_current(gl);
    glTexParameteri((GLenum) target, (GLenum) pname, value);
}

void webgl_generate_mipmap(webgl_ctx *gl, unsigned target)
{
    if(!gl) return;
    /* ZCat 的 cube map 只保留最后上传的一面，没有真正的六面 mip 链；
     * glGenerateMipmap(TEXTURE_CUBE_MAP) 在软件后端里会卡住整帧（Aquarium
     * 天空盒六面加载完后即停在这里），直接跳过。 */
    if(target == GL_TEXTURE_CUBE_MAP) return;
    make_current(gl);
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
    glTexImage3D((GLenum) target, level, (GLint) internal_format, w, h, d, border,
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
