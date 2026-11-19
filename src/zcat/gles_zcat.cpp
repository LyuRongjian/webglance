/*
 * gles_zcat.cpp —— 以 ZCat 为底的简化 GLES 2.0 / 3.x 实现。
 *
 * 覆盖 gl32.h 中全部 358 个入口；其中核心资源 / 绘制 / 纹理 / FBO
 * 走真实的 CPU 数据与 ZCat 软光栅，其余入口为近似实现或占位。
 * 本编译单元不包含 PortableGL，也不链接主程序。
 */
#define KHRONOS_STATIC 1
#include "gles_zcat.h"
#include "zcat.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

using mini_ele::zcat::Framebuffer;
using mini_ele::zcat::Painter;
using mini_ele::zcat::Target;

namespace
{

struct ZBuffer
{
    std::vector<unsigned char> data;
};

struct ZTexture
{
    int width = 0;
    int height = 0;
    GLenum internal_format = GL_RGBA;
    GLenum format = GL_RGBA;
    GLenum type = GL_UNSIGNED_BYTE;
    std::vector<unsigned char> data;
    GLint min_filter = GL_LINEAR;
    GLint mag_filter = GL_LINEAR;
    GLint wrap_s = GL_REPEAT;
    GLint wrap_t = GL_REPEAT;
};

struct ZAttrib
{
    GLuint     buffer = 0;
    GLint      size = 4;
    GLenum     type = GL_FLOAT;
    GLboolean  normalized = GL_FALSE;
    GLsizei    stride = 0;
    const void *pointer = nullptr;
    bool       enabled = false;
    GLuint     divisor = 0;
};

struct ZVao
{
    std::map<GLuint, ZAttrib> attribs;
    GLuint element_buffer = 0;
};

struct ZShader
{
    GLenum type = 0;
    std::string source;
    bool compiled = false;
};

struct ZProgram
{
    std::vector<GLuint> shaders;
    bool linked = false;
    float color[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float mvp[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};

struct ZRenderbuffer
{
    int width = 0;
    int height = 0;
    GLenum format = GL_RGBA4;
};

struct ZFramebuffer
{
    GLuint texture = 0;
    GLuint depth_texture = 0;
    GLuint renderbuffer = 0;
    GLuint depth_renderbuffer = 0;
    int width = 0;
    int height = 0;
    Framebuffer fb;
};

struct ZGles
{
    bool ready = false;
    int width = 0;
    int height = 0;

    Framebuffer default_fb;
    Painter painter;

    GLint viewport[4] = {0, 0, 0, 0};
    float clear_color[4] = {0, 0, 0, 1};
    float clear_depth = 1.0f;
    bool depth_test = false;
    bool blend = false;
    bool cull_face = false;

    GLuint next_id = 1;
    GLuint current_program = 0;
    GLuint bound_array_buffer = 0;
    GLuint bound_element_buffer = 0;
    GLuint bound_framebuffer = 0;
    GLuint bound_renderbuffer = 0;
    GLuint bound_texture[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    GLuint active_texture = 0;
    GLuint current_vao = 0;
    GLenum last_error = GL_NO_ERROR;

    std::unordered_map<GLuint, ZBuffer> buffers;
    std::unordered_map<GLuint, ZTexture> textures;
    std::unordered_map<GLuint, ZShader> shaders;
    std::unordered_map<GLuint, ZProgram> programs;
    std::unordered_map<GLuint, ZVao> vaos;
    std::unordered_map<GLuint, ZRenderbuffer> renderbuffers;
    std::unordered_map<GLuint, ZFramebuffer> framebuffers;

    std::vector<unsigned char> rgba;
};

ZGles g;

static void ensure_init()
{
    if(g.ready) return;
    g.width = g.height = 1;
    g.default_fb.resize(1, 1);
    g.default_fb.clear(0u);
    g.viewport[0] = g.viewport[1] = 0;
    g.viewport[2] = g.viewport[3] = 1;
    g.painter.configure(false, false, true);
    g.ready = true;
}

static Target make_target(int width, int height, uint32_t *pixels)
{
    Target t;
    t.width = width;
    t.height = height;
    t.pixels = pixels;
    t.rshift = 24;
    t.gshift = 16;
    t.bshift = 8;
    t.ashift = 0;
    t.viewport[0] = g.viewport[0];
    t.viewport[1] = g.viewport[1];
    t.viewport[2] = g.viewport[2];
    t.viewport[3] = g.viewport[3];
    t.depth_test = g.depth_test;
    return t;
}

static Target target()
{
    if(g.bound_framebuffer)
    {
        auto it = g.framebuffers.find(g.bound_framebuffer);
        if(it != g.framebuffers.end() && it->second.width > 0 && it->second.height > 0)
        {
            if(it->second.fb.pixels.size() != (size_t) it->second.width * (size_t) it->second.height)
                it->second.fb.resize(it->second.width, it->second.height);
            return make_target(it->second.width, it->second.height, it->second.fb.pixels.data());
        }
        Target empty;
        return empty;
    }
    return make_target(g.width, g.height, g.default_fb.pixels.data());
}

static void flush()
{
    if(!g.ready) return;
    Target t = target();
    if(t.pixels) g.painter.flush(t);
}

static ZVao &vao()
{
    return g.vaos[g.current_vao];
}

static ZProgram *program()
{
    auto it = g.programs.find(g.current_program);
    return it == g.programs.end() ? nullptr : &it->second;
}

static GLuint gen_id()
{
    ensure_init();
    return g.next_id++;
}

static void buffer_subdata(GLuint buffer, GLintptr offset, GLsizeiptr size, const void *data)
{
    if(!data || size <= 0) return;
    ZBuffer &b = g.buffers[buffer];
    size_t need = (size_t) offset + (size_t) size;
    if(b.data.size() < need) b.data.resize(need);
    std::memcpy(b.data.data() + offset, data, (size_t) size);
}

static void read_attrib(GLuint index, int vertex, float out[4])
{
    out[0] = 0.0f;
    out[1] = 0.0f;
    out[2] = 0.0f;
    out[3] = 1.0f;
    auto vit = vao().attribs.find(index);
    if(vit == vao().attribs.end() || !vit->second.enabled) return;
    const ZAttrib &a = vit->second;
    auto bit = g.buffers.find(a.buffer);
    if(bit == g.buffers.end()) return;
    size_t comps = (size_t) std::max(1, (int) a.size);
    size_t comp_size = (a.type == GL_FLOAT || a.type == GL_INT || a.type == GL_UNSIGNED_INT) ? 4
                     : (a.type == GL_SHORT || a.type == GL_UNSIGNED_SHORT || a.type == GL_HALF_FLOAT) ? 2 : 1;
    size_t stride = a.stride ? (size_t) a.stride : comps * comp_size;
    size_t offset = (size_t) (uintptr_t) a.pointer + stride * (size_t) vertex;
    if(offset + comps * comp_size > bit->second.data.size()) return;
    const unsigned char *p = bit->second.data.data() + offset;
    for(size_t i = 0; i < 4; ++i)
    {
        float v = (i == 3) ? 1.0f : 0.0f;
        if(i >= comps)
        {
            out[i] = v;
            continue;
        }
        if(a.type == GL_FLOAT) std::memcpy(&v, p + i * 4, 4);
        else if(a.type == GL_BYTE) v = (float) ((const signed char *) p)[i];
        else if(a.type == GL_UNSIGNED_BYTE) v = (float) p[i];
        else if(a.type == GL_SHORT) v = (float) ((const short *) p)[i];
        else if(a.type == GL_UNSIGNED_SHORT) v = (float) ((const unsigned short *) p)[i];
        else if(a.type == GL_INT) v = (float) ((const int *) p)[i];
        else if(a.type == GL_UNSIGNED_INT) v = (float) ((const unsigned int *) p)[i];
        out[i] = v;
    }
}

static void draw_primitive(GLenum mode, const std::vector<GLuint> &indices, bool indexed)
{
    ensure_init();
    ZProgram *p = program();
    if(!p || !p->linked) return;
    Target t = target();
    if(!t.pixels) return;

    size_t count = indices.size();
    if(count < 3) return;

    for(size_t i = 0; i + 2 < count; i += 3)
    {
        float model[3][3];
        float clip[3][4];
        for(int v = 0; v < 3; ++v)
        {
            GLuint idx = indexed ? indices[i + (size_t) v] : (GLuint) (i + (size_t) v);
            float a[4];
            read_attrib(0, (int) idx, a);
            model[v][0] = a[0];
            model[v][1] = a[1];
            model[v][2] = a[2];
            float x = a[0], y = a[1], z = a[2], w = 1.0f;
            const float *m = p->mvp;
            float cx = m[0] * x + m[4] * y + m[8] * z + m[12] * w;
            float cy = m[1] * x + m[5] * y + m[9] * z + m[13] * w;
            float cz = m[2] * x + m[6] * y + m[10] * z + m[14] * w;
            float cw = m[3] * x + m[7] * y + m[11] * z + m[15] * w;
            clip[v][0] = cx;
            clip[v][1] = cy;
            clip[v][2] = cz;
            clip[v][3] = cw;
        }
        g.painter.add_triangle(t, model, clip, p->color);
    }
    (void) mode;
    (void) indexed;
    flush();
}

static void set_info_log(char *dst, GLsizei buf_size, GLsizei *length, const char *text)
{
    if(!dst || buf_size <= 0) return;
    GLsizei n = (GLsizei) std::strlen(text);
    n = std::min(n, (GLsizei) (buf_size - 1));
    std::memcpy(dst, text, (size_t) n);
    dst[n] = '\0';
    if(length) *length = n;
}

} // namespace

extern "C" {

int zglCreateContext(int width, int height)
{
    if(width <= 0 || height <= 0) return 0;
    g = ZGles{};
    g.width = width;
    g.height = height;
    g.default_fb.resize(width, height);
    g.default_fb.clear(0u);
    g.viewport[0] = g.viewport[1] = 0;
    g.viewport[2] = width;
    g.viewport[3] = height;
    g.painter.configure(false, false, true);
    g.ready = true;
    return 1;
}

void zglDestroyContext()
{
    g = ZGles{};
}

int zglContextReady() { return g.ready ? 1 : 0; }
int zglGetWidth() { return g.width; }
int zglGetHeight() { return g.height; }

const unsigned char *zglGetPixels(int *width, int *height)
{
    ensure_init();
    flush();
    size_t need = (size_t) g.width * (size_t) g.height * 4;
    if(g.rgba.size() != need) g.rgba.resize(need);
    for(int y = 0; y < g.height; ++y)
    {
        for(int x = 0; x < g.width; ++x)
        {
            uint32_t p = g.default_fb.pixels[(size_t) y * (size_t) g.width + (size_t) x];
            unsigned char *q = g.rgba.data() + ((size_t) y * (size_t) g.width + (size_t) x) * 4;
            q[0] = (unsigned char) ((p >> 24) & 0xFFu);
            q[1] = (unsigned char) ((p >> 16) & 0xFFu);
            q[2] = (unsigned char) ((p >> 8) & 0xFFu);
            q[3] = (unsigned char) (p & 0xFFu);
        }
    }
    if(width) *width = g.width;
    if(height) *height = g.height;
    return g.rgba.data();
}

/* ---------------- GLES2 核心状态 ---------------- */

GL_APICALL void GL_APIENTRY glActiveTexture(GLenum texture) { g.active_texture = texture - GL_TEXTURE0; if(g.active_texture > 7) g.active_texture = 0; }
GL_APICALL void GL_APIENTRY glBindBuffer(GLenum target, GLuint buffer)
{
    if(target == GL_ELEMENT_ARRAY_BUFFER) { g.bound_element_buffer = buffer; vao().element_buffer = buffer; }
    else g.bound_array_buffer = buffer;
}
GL_APICALL void GL_APIENTRY glBindFramebuffer(GLenum, GLuint framebuffer)
{
    flush();
    g.bound_framebuffer = framebuffer;
    if(framebuffer)
    {
        ZFramebuffer &f = g.framebuffers[framebuffer];
        if(f.width <= 0 || f.height <= 0) { f.width = g.width; f.height = g.height; }
        f.fb.resize(f.width, f.height);
    }
}
GL_APICALL void GL_APIENTRY glBindRenderbuffer(GLenum, GLuint renderbuffer) { g.bound_renderbuffer = renderbuffer; }
GL_APICALL void GL_APIENTRY glBindTexture(GLenum target, GLuint texture) { if(target == GL_TEXTURE_2D) g.bound_texture[g.active_texture] = texture; }
GL_APICALL void GL_APIENTRY glBlendFunc(GLenum, GLenum) { g.blend = true; }
GL_APICALL void GL_APIENTRY glBlendFuncSeparate(GLenum, GLenum, GLenum, GLenum) { g.blend = true; }
GL_APICALL void GL_APIENTRY glBlendColor(GLfloat, GLfloat, GLfloat, GLfloat) {}
GL_APICALL void GL_APIENTRY glBlendEquation(GLenum) {}
GL_APICALL void GL_APIENTRY glBlendEquationSeparate(GLenum, GLenum) {}
GL_APICALL void GL_APIENTRY glBufferData(GLenum, GLsizeiptr size, const void *data, GLenum)
{
    if(size < 0) return;
    ZBuffer &b = g.buffers[g.bound_array_buffer];
    b.data.resize((size_t) size);
    if(data && size > 0) std::memcpy(b.data.data(), data, (size_t) size);
    else if(!data) std::memset(b.data.data(), 0, (size_t) size);
}
GL_APICALL void GL_APIENTRY glBufferSubData(GLenum, GLintptr offset, GLsizeiptr size, const void *data)
{
    buffer_subdata(g.bound_array_buffer, offset, size, data);
}
GL_APICALL GLenum GL_APIENTRY glCheckFramebufferStatus(GLenum)
{
    if(!g.bound_framebuffer) return GL_FRAMEBUFFER_COMPLETE;
    auto it = g.framebuffers.find(g.bound_framebuffer);
    if(it == g.framebuffers.end()) return GL_FRAMEBUFFER_COMPLETE;
    const ZFramebuffer &f = it->second;
    if(f.width <= 0 || f.height <= 0) return GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT;
    if(!f.texture && !f.renderbuffer) return GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT;
    return GL_FRAMEBUFFER_COMPLETE;
}
GL_APICALL void GL_APIENTRY glClear(GLbitfield mask)
{
    ensure_init();
    if(mask & GL_COLOR_BUFFER_BIT)
    {
        flush();
        Target t = target();
        if(t.pixels) g.painter.clear(t, g.clear_color);
    }
    if(mask & GL_DEPTH_BUFFER_BIT)
    {
        flush();
        g.painter.reset_depth(target());
    }
}
GL_APICALL void GL_APIENTRY glClearColor(GLfloat r, GLfloat gg, GLfloat b, GLfloat a) { g.clear_color[0]=r; g.clear_color[1]=gg; g.clear_color[2]=b; g.clear_color[3]=a; }
GL_APICALL void GL_APIENTRY glClearDepthf(GLfloat d) { g.clear_depth = d; }
GL_APICALL void GL_APIENTRY glClearStencil(GLint) {}
GL_APICALL void GL_APIENTRY glColorMask(GLboolean, GLboolean, GLboolean, GLboolean) {}
GL_APICALL void GL_APIENTRY glCullFace(GLenum) { g.cull_face = true; }
GL_APICALL void GL_APIENTRY glDepthFunc(GLenum) { g.depth_test = true; }
GL_APICALL void GL_APIENTRY glDepthMask(GLboolean) {}
GL_APICALL void GL_APIENTRY glDisable(GLenum cap)
{
    if(cap == GL_DEPTH_TEST) g.depth_test = false;
    else if(cap == GL_BLEND) g.blend = false;
    else if(cap == GL_CULL_FACE) g.cull_face = false;
}
GL_APICALL void GL_APIENTRY glEnable(GLenum cap)
{
    if(cap == GL_DEPTH_TEST) g.depth_test = true;
    else if(cap == GL_BLEND) g.blend = true;
    else if(cap == GL_CULL_FACE) g.cull_face = true;
}
GL_APICALL void GL_APIENTRY glDisableVertexAttribArray(GLuint index) { vao().attribs[index].enabled = false; }
GL_APICALL void GL_APIENTRY glEnableVertexAttribArray(GLuint index) { vao().attribs[index].enabled = true; }
GL_APICALL void GL_APIENTRY glVertexAttribPointer(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void *pointer)
{
    ZAttrib &a = vao().attribs[index];
    a.buffer = g.bound_array_buffer;
    a.size = size;
    a.type = type;
    a.normalized = normalized;
    a.stride = stride;
    a.pointer = pointer;
    a.enabled = true;
}
GL_APICALL void GL_APIENTRY glVertexAttribDivisor(GLuint index, GLuint divisor) { vao().attribs[index].divisor = divisor; }
GL_APICALL void GL_APIENTRY glDrawArrays(GLenum mode, GLint first, GLsizei count)
{
    std::vector<GLuint> indices((size_t) std::max(0, count));
    for(size_t i = 0; i < indices.size(); ++i) indices[i] = (GLuint) (first + (GLint) i);
    draw_primitive(mode, indices, false);
}
GL_APICALL void GL_APIENTRY glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices)
{
    auto bit = g.buffers.find(g.bound_element_buffer);
    if(bit == g.buffers.end() || !indices) return;
    size_t esize = type == GL_UNSIGNED_BYTE ? 1 : type == GL_UNSIGNED_SHORT ? 2 : 4;
    size_t off = (size_t) (uintptr_t) indices;
    std::vector<GLuint> idx((size_t) std::max(0, count));
    for(size_t i = 0; i < idx.size(); ++i)
    {
        size_t p = off + i * esize;
        if(p + esize > bit->second.data.size()) return;
        if(esize == 1) idx[i] = bit->second.data[p];
        else if(esize == 2) { unsigned short v; std::memcpy(&v, bit->second.data.data() + p, 2); idx[i] = v; }
        else { unsigned int v; std::memcpy(&v, bit->second.data.data() + p, 4); idx[i] = v; }
    }
    draw_primitive(mode, idx, true);
}
GL_APICALL void GL_APIENTRY glDrawArraysInstanced(GLenum mode, GLint first, GLsizei count, GLsizei instancecount)
{
    for(GLsizei i = 0; i < instancecount; ++i) glDrawArrays(mode, first, count);
}
GL_APICALL void GL_APIENTRY glDrawElementsInstanced(GLenum mode, GLsizei count, GLenum type, const void *indices, GLsizei instancecount)
{
    for(GLsizei i = 0; i < instancecount; ++i) glDrawElements(mode, count, type, indices);
}
GL_APICALL void GL_APIENTRY glFinish(void) { flush(); }
GL_APICALL void GL_APIENTRY glFlush(void) { flush(); }
GL_APICALL void GL_APIENTRY glViewport(GLint x, GLint y, GLsizei w, GLsizei h) { g.viewport[0]=x; g.viewport[1]=y; g.viewport[2]=w; g.viewport[3]=h; }
GL_APICALL void GL_APIENTRY glScissor(GLint, GLint, GLsizei, GLsizei) {}

/* ---------------- 资源对象 ---------------- */

GL_APICALL void GL_APIENTRY glGenBuffers(GLsizei n, GLuint *buffers) { for(GLsizei i=0;i<n;++i) buffers[i]=gen_id(); }
GL_APICALL void GL_APIENTRY glDeleteBuffers(GLsizei n, const GLuint *buffers)
{
    for(GLsizei i=0;i<n;++i) { g.buffers.erase(buffers[i]); if(g.bound_array_buffer==buffers[i]) g.bound_array_buffer=0; }
}
GL_APICALL GLboolean GL_APIENTRY glIsBuffer(GLuint b) { return g.buffers.count(b) ? GL_TRUE : GL_FALSE; }

GL_APICALL void GL_APIENTRY glGenTextures(GLsizei n, GLuint *textures) { for(GLsizei i=0;i<n;++i) textures[i]=gen_id(); }
GL_APICALL void GL_APIENTRY glDeleteTextures(GLsizei n, const GLuint *textures)
{
    for(GLsizei i=0;i<n;++i)
    {
        g.textures.erase(textures[i]);
        for(int u=0;u<8;++u) if(g.bound_texture[u]==textures[i]) g.bound_texture[u]=0;
    }
}
GL_APICALL GLboolean GL_APIENTRY glIsTexture(GLuint t) { return g.textures.count(t) ? GL_TRUE : GL_FALSE; }
GL_APICALL void GL_APIENTRY glTexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint, GLenum format, GLenum type, const void *pixels)
{
    if(target != GL_TEXTURE_2D || level != 0) return;
    ZTexture &t = g.textures[g.bound_texture[g.active_texture]];
    t.width = width; t.height = height;
    t.internal_format = (GLenum) internalformat;
    t.format = format; t.type = type;
    size_t need = (size_t) std::max(0, width) * (size_t) std::max(0, height) * 4;
    t.data.assign(need, 0);
    if(pixels && need) std::memcpy(t.data.data(), pixels, need);
}
GL_APICALL void GL_APIENTRY glTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum, GLenum, const void *pixels)
{
    if(target != GL_TEXTURE_2D || level != 0 || !pixels) return;
    ZTexture &t = g.textures[g.bound_texture[g.active_texture]];
    for(int y=0;y<height;++y)
    {
        int dy = yoffset + y;
        if(dy < 0 || dy >= t.height) continue;
        for(int x=0;x<width;++x)
        {
            int dx = xoffset + x;
            if(dx < 0 || dx >= t.width) continue;
            std::memcpy(t.data.data() + ((size_t)dy*t.width+dx)*4,
                        (const unsigned char*)pixels + ((size_t)y*width+x)*4, 4);
        }
    }
}
GL_APICALL void GL_APIENTRY glTexParameteri(GLenum target, GLenum pname, GLint param)
{
    if(target != GL_TEXTURE_2D) return;
    ZTexture &t = g.textures[g.bound_texture[g.active_texture]];
    if(pname == GL_TEXTURE_MIN_FILTER) t.min_filter = param;
    else if(pname == GL_TEXTURE_MAG_FILTER) t.mag_filter = param;
    else if(pname == GL_TEXTURE_WRAP_S) t.wrap_s = param;
    else if(pname == GL_TEXTURE_WRAP_T) t.wrap_t = param;
}
GL_APICALL void GL_APIENTRY glTexParameteriv(GLenum target, GLenum pname, const GLint *params) { if(params) glTexParameteri(target, pname, params[0]); }
GL_APICALL void GL_APIENTRY glGetTexParameteriv(GLenum target, GLenum pname, GLint *params)
{
    if(!params || target != GL_TEXTURE_2D) return;
    ZTexture &t = g.textures[g.bound_texture[g.active_texture]];
    if(pname == GL_TEXTURE_MIN_FILTER) *params = t.min_filter;
    else if(pname == GL_TEXTURE_MAG_FILTER) *params = t.mag_filter;
    else if(pname == GL_TEXTURE_WRAP_S) *params = t.wrap_s;
    else if(pname == GL_TEXTURE_WRAP_T) *params = t.wrap_t;
    else *params = 0;
}
GL_APICALL void GL_APIENTRY glTexStorage2D(GLenum target, GLsizei, GLenum internalformat, GLsizei width, GLsizei height)
{
    glTexImage2D(target, 0, (GLint) internalformat, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
}
GL_APICALL void GL_APIENTRY glGenerateMipmap(GLenum) {}

GL_APICALL void GL_APIENTRY glGenFramebuffers(GLsizei n, GLuint *framebuffers) { for(GLsizei i=0;i<n;++i) framebuffers[i]=gen_id(); }
GL_APICALL void GL_APIENTRY glDeleteFramebuffers(GLsizei n, const GLuint *framebuffers)
{
    for(GLsizei i=0;i<n;++i)
    {
        if(g.bound_framebuffer == framebuffers[i]) { flush(); g.bound_framebuffer = 0; }
        g.framebuffers.erase(framebuffers[i]);
    }
}
GL_APICALL GLboolean GL_APIENTRY glIsFramebuffer(GLuint f) { return g.framebuffers.count(f) ? GL_TRUE : GL_FALSE; }
GL_APICALL void GL_APIENTRY glFramebufferTexture2D(GLenum, GLenum attachment, GLenum, GLuint texture, GLint)
{
    if(!g.bound_framebuffer) return;
    ZFramebuffer &f = g.framebuffers[g.bound_framebuffer];
    if(attachment == GL_COLOR_ATTACHMENT0)
    {
        f.texture = texture;
        auto it = g.textures.find(texture);
        if(it != g.textures.end() && it->second.width > 0)
        {
            f.width = it->second.width;
            f.height = it->second.height;
            f.fb.resize(f.width, f.height);
        }
    }
    else if(attachment == GL_DEPTH_ATTACHMENT) f.depth_texture = texture;
    if(f.width <= 0) { f.width = g.width; f.height = g.height; f.fb.resize(f.width, f.height); }
}
GL_APICALL void GL_APIENTRY glFramebufferRenderbuffer(GLenum, GLenum attachment, GLenum, GLuint renderbuffer)
{
    if(!g.bound_framebuffer) return;
    ZFramebuffer &f = g.framebuffers[g.bound_framebuffer];
    if(attachment == GL_COLOR_ATTACHMENT0)
    {
        f.renderbuffer = renderbuffer;
        auto it = g.renderbuffers.find(renderbuffer);
        if(it != g.renderbuffers.end() && it->second.width > 0)
        {
            f.width = it->second.width;
            f.height = it->second.height;
            f.fb.resize(f.width, f.height);
        }
    }
    else if(attachment == GL_DEPTH_ATTACHMENT) f.depth_renderbuffer = renderbuffer;
    if(f.width <= 0) { f.width = g.width; f.height = g.height; f.fb.resize(f.width, f.height); }
}
GL_APICALL void GL_APIENTRY glGetFramebufferAttachmentParameteriv(GLenum, GLenum attachment, GLenum pname, GLint *params)
{
    if(!params) return;
    *params = 0;
    auto it = g.framebuffers.find(g.bound_framebuffer);
    if(it == g.framebuffers.end()) return;
    if(pname == GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE)
        *params = attachment == GL_COLOR_ATTACHMENT0 && it->second.texture ? GL_TEXTURE
                : attachment == GL_DEPTH_ATTACHMENT && it->second.depth_texture ? GL_TEXTURE
                : attachment == GL_COLOR_ATTACHMENT0 && it->second.renderbuffer ? GL_RENDERBUFFER
                : attachment == GL_DEPTH_ATTACHMENT && it->second.depth_renderbuffer ? GL_RENDERBUFFER : GL_NONE;
    else if(pname == GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME)
        *params = attachment == GL_COLOR_ATTACHMENT0 ? (GLint)(it->second.texture ? it->second.texture : it->second.renderbuffer)
                : (GLint)(it->second.depth_texture ? it->second.depth_texture : it->second.depth_renderbuffer);
}

GL_APICALL void GL_APIENTRY glGenRenderbuffers(GLsizei n, GLuint *renderbuffers) { for(GLsizei i=0;i<n;++i) renderbuffers[i]=gen_id(); }
GL_APICALL void GL_APIENTRY glDeleteRenderbuffers(GLsizei n, const GLuint *renderbuffers)
{
    for(GLsizei i=0;i<n;++i) { if(g.bound_renderbuffer==renderbuffers[i]) g.bound_renderbuffer=0; g.renderbuffers.erase(renderbuffers[i]); }
}
GL_APICALL GLboolean GL_APIENTRY glIsRenderbuffer(GLuint r) { return g.renderbuffers.count(r) ? GL_TRUE : GL_FALSE; }
GL_APICALL void GL_APIENTRY glRenderbufferStorage(GLenum, GLenum internalformat, GLsizei width, GLsizei height)
{
    ZRenderbuffer &r = g.renderbuffers[g.bound_renderbuffer];
    r.width = width; r.height = height; r.format = internalformat;
}
GL_APICALL void GL_APIENTRY glRenderbufferStorageMultisample(GLenum target, GLsizei, GLenum internalformat, GLsizei width, GLsizei height)
{
    glRenderbufferStorage(target, internalformat, width, height);
}
GL_APICALL void GL_APIENTRY glGetRenderbufferParameteriv(GLenum, GLenum pname, GLint *params)
{
    if(!params) return;
    ZRenderbuffer &r = g.renderbuffers[g.bound_renderbuffer];
    if(pname == GL_RENDERBUFFER_WIDTH) *params = r.width;
    else if(pname == GL_RENDERBUFFER_HEIGHT) *params = r.height;
    else if(pname == GL_RENDERBUFFER_INTERNAL_FORMAT) *params = (GLint) r.format;
    else *params = 0;
}

GL_APICALL void GL_APIENTRY glGenVertexArrays(GLsizei n, GLuint *arrays) { for(GLsizei i=0;i<n;++i) arrays[i]=gen_id(); }
GL_APICALL void GL_APIENTRY glDeleteVertexArrays(GLsizei n, const GLuint *arrays)
{
    for(GLsizei i=0;i<n;++i) { g.vaos.erase(arrays[i]); if(g.current_vao==arrays[i]) g.current_vao=0; }
}
GL_APICALL void GL_APIENTRY glBindVertexArray(GLuint array)
{
    g.current_vao = array;
    g.bound_element_buffer = vao().element_buffer;
}
GL_APICALL GLboolean GL_APIENTRY glIsVertexArray(GLuint a) { return g.vaos.count(a) ? GL_TRUE : GL_FALSE; }

/* ---------------- 着色器/程序 ---------------- */

GL_APICALL GLuint GL_APIENTRY glCreateShader(GLenum type) { GLuint id=gen_id(); g.shaders[id].type=type; return id; }
GL_APICALL void GL_APIENTRY glDeleteShader(GLuint shader) { g.shaders.erase(shader); }
GL_APICALL GLboolean GL_APIENTRY glIsShader(GLuint s) { return g.shaders.count(s) ? GL_TRUE : GL_FALSE; }
GL_APICALL void GL_APIENTRY glShaderSource(GLuint shader, GLsizei count, const GLchar *const*string, const GLint *length)
{
    auto it = g.shaders.find(shader);
    if(it == g.shaders.end() || !string) return;
    it->second.source.clear();
    for(GLsizei i=0;i<count;++i)
    {
        if(!string[i]) continue;
        if(length && length[i] >= 0) it->second.source.append(string[i], (size_t) length[i]);
        else it->second.source.append(string[i]);
    }
}
GL_APICALL void GL_APIENTRY glCompileShader(GLuint shader)
{
    auto it = g.shaders.find(shader);
    if(it != g.shaders.end()) it->second.compiled = true;
}
GL_APICALL void GL_APIENTRY glGetShaderiv(GLuint shader, GLenum pname, GLint *params)
{
    if(!params) return;
    auto it = g.shaders.find(shader);
    if(pname == GL_COMPILE_STATUS) *params = (it != g.shaders.end() && it->second.compiled) ? 1 : 0;
    else if(pname == GL_SHADER_TYPE && it != g.shaders.end()) *params = (GLint) it->second.type;
    else *params = 0;
}
GL_APICALL void GL_APIENTRY glGetShaderInfoLog(GLuint, GLsizei bufSize, GLsizei *length, GLchar *infoLog) { set_info_log(infoLog, bufSize, length, "ZCat GLES approximate shader"); }
GL_APICALL void GL_APIENTRY glGetShaderSource(GLuint shader, GLsizei bufSize, GLsizei *length, GLchar *source)
{
    auto it = g.shaders.find(shader);
    if(it == g.shaders.end()) { set_info_log(source, bufSize, length, ""); return; }
    set_info_log(source, bufSize, length, it->second.source.c_str());
}

GL_APICALL GLuint GL_APIENTRY glCreateProgram(void) { GLuint id=gen_id(); g.programs[id] = ZProgram{}; return id; }
GL_APICALL void GL_APIENTRY glDeleteProgram(GLuint program) { g.programs.erase(program); if(g.current_program==program) g.current_program=0; }
GL_APICALL GLboolean GL_APIENTRY glIsProgram(GLuint p) { return g.programs.count(p) ? GL_TRUE : GL_FALSE; }
GL_APICALL void GL_APIENTRY glAttachShader(GLuint program, GLuint shader)
{
    if(!g.programs.count(program) || !g.shaders.count(shader)) return;
    g.programs[program].shaders.push_back(shader);
}
GL_APICALL void GL_APIENTRY glDetachShader(GLuint program, GLuint shader)
{
    auto it = g.programs.find(program);
    if(it == g.programs.end()) return;
    auto &v = it->second.shaders;
    v.erase(std::remove(v.begin(), v.end(), shader), v.end());
}
GL_APICALL void GL_APIENTRY glGetAttachedShaders(GLuint program, GLsizei maxCount, GLsizei *count, GLuint *shaders)
{
    auto it = g.programs.find(program);
    if(it == g.programs.end()) { if(count) *count = 0; return; }
    GLsizei n = 0;
    for(auto s : it->second.shaders) { if(n >= maxCount) break; shaders[n++] = s; }
    if(count) *count = n;
}
GL_APICALL void GL_APIENTRY glBindAttribLocation(GLuint, GLuint, const GLchar *) {}
GL_APICALL GLint GL_APIENTRY glGetAttribLocation(GLuint program, const GLchar *name)
{
    if(!g.programs.count(program) || !name) return -1;
    std::string n(name);
    if(n.find("Pos") != std::string::npos || n.find("pos") != std::string::npos ||
       n.find("Vertex") != std::string::npos || n.find("vertex") != std::string::npos) return 0;
    return -1;
}
GL_APICALL GLint GL_APIENTRY glGetUniformLocation(GLuint program, const GLchar *name)
{
    if(!g.programs.count(program) || !name) return -1;
    std::string n(name);
    if(n.find("Color") != std::string::npos || n.find("color") != std::string::npos) return 0;
    if(n.find("MVP") != std::string::npos || n.find("Matrix") != std::string::npos ||
       n.find("matrix") != std::string::npos || n.find("mvp") != std::string::npos) return 1;
    return 2;
}
GL_APICALL void GL_APIENTRY glLinkProgram(GLuint program)
{
    auto it = g.programs.find(program);
    if(it == g.programs.end()) return;
    bool vs=false, fs=false;
    for(auto s : it->second.shaders)
    {
        auto sit = g.shaders.find(s);
        if(sit == g.shaders.end() || !sit->second.compiled) continue;
        if(sit->second.type == GL_VERTEX_SHADER) vs = true;
        if(sit->second.type == GL_FRAGMENT_SHADER) fs = true;
    }
    it->second.linked = vs && fs;
}
GL_APICALL void GL_APIENTRY glUseProgram(GLuint program) { g.current_program = program; }
GL_APICALL void GL_APIENTRY glGetProgramiv(GLuint program, GLenum pname, GLint *params)
{
    if(!params) return;
    auto it = g.programs.find(program);
    if(pname == GL_LINK_STATUS) *params = (it != g.programs.end() && it->second.linked) ? 1 : 0;
    else if(pname == GL_ATTACHED_SHADERS && it != g.programs.end()) *params = (GLint) it->second.shaders.size();
    else *params = 0;
}
GL_APICALL void GL_APIENTRY glGetProgramInfoLog(GLuint, GLsizei bufSize, GLsizei *length, GLchar *infoLog) { set_info_log(infoLog, bufSize, length, "ZCat GLES approximate program"); }
GL_APICALL void GL_APIENTRY glGetActiveAttrib(GLuint, GLuint index, GLsizei bufSize, GLsizei *length, GLint *size, GLenum *type, GLchar *name)
{
    if(size) *size = 1;
    if(type) *type = GL_FLOAT_VEC3;
    set_info_log(name, bufSize, length, index == 0 ? "aPos" : "");
}
GL_APICALL void GL_APIENTRY glGetActiveUniform(GLuint, GLuint index, GLsizei bufSize, GLsizei *length, GLint *size, GLenum *type, GLchar *name)
{
    if(size) *size = 1;
    if(type) *type = index == 0 ? GL_FLOAT_VEC4 : GL_FLOAT_MAT4;
    set_info_log(name, bufSize, length, index == 0 ? "uColor" : "uMVP");
}

/* ---------------- uniform ---------------- */

GL_APICALL void GL_APIENTRY glUniform1i(GLint, GLint) {}
GL_APICALL void GL_APIENTRY glUniform1f(GLint, GLfloat) {}
GL_APICALL void GL_APIENTRY glUniform2f(GLint, GLfloat, GLfloat) {}
GL_APICALL void GL_APIENTRY glUniform3f(GLint, GLfloat, GLfloat, GLfloat) {}
GL_APICALL void GL_APIENTRY glUniform4f(GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3)
{
    ZProgram *p = program();
    if(p && location == 0) { p->color[0]=v0; p->color[1]=v1; p->color[2]=v2; p->color[3]=v3; }
}
GL_APICALL void GL_APIENTRY glUniform4fv(GLint location, GLsizei count, const GLfloat *value)
{
    if(value && count > 0) glUniform4f(location, value[0], value[1], value[2], value[3]);
}
GL_APICALL void GL_APIENTRY glUniformMatrix4fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat *value)
{
    ZProgram *p = program();
    if(!p || !value) return;
    if(location == 1 && count > 0)
    {
        if(transpose)
        {
            for(int r=0;r<4;++r) for(int c=0;c<4;++c) p->mvp[r*4+c] = value[c*4+r];
        }
        else std::memcpy(p->mvp, value, sizeof(float)*16);
    }
}

/* ---------------- 像素/查询 ---------------- */

GL_APICALL GLenum GL_APIENTRY glGetError(void)
{
    GLenum e = g.last_error;
    g.last_error = GL_NO_ERROR;
    return e;
}
GL_APICALL const GLubyte *GL_APIENTRY glGetString(GLenum name)
{
    if(name == GL_VENDOR) return (const GLubyte *) "ZCat";
    if(name == GL_RENDERER) return (const GLubyte *) "ZCat software GLES";
    if(name == GL_VERSION) return (const GLubyte *) "OpenGL ES 3.2 ZCat";
    if(name == GL_SHADING_LANGUAGE_VERSION) return (const GLubyte *) "OpenGL ES GLSL ES 3.20 ZCat";
    return (const GLubyte *) "";
}
GL_APICALL const GLubyte *GL_APIENTRY glGetStringi(GLenum, GLuint) { return (const GLubyte *) ""; }
GL_APICALL void GL_APIENTRY glGetIntegerv(GLenum pname, GLint *data)
{
    if(!data) return;
    if(pname == GL_VIEWPORT) { for(int i=0;i<4;++i) data[i]=g.viewport[i]; }
    else if(pname == GL_FRAMEBUFFER_BINDING) data[0]=(GLint)g.bound_framebuffer;
    else if(pname == GL_RENDERBUFFER_BINDING) data[0]=(GLint)g.bound_renderbuffer;
    else if(pname == GL_ARRAY_BUFFER_BINDING) data[0]=(GLint)g.bound_array_buffer;
    else if(pname == GL_ELEMENT_ARRAY_BUFFER_BINDING) data[0]=(GLint)g.bound_element_buffer;
    else if(pname == GL_CURRENT_PROGRAM) data[0]=(GLint)g.current_program;
    else if(pname == GL_VERTEX_ARRAY_BINDING) data[0]=(GLint)g.current_vao;
    else if(pname == GL_MAX_TEXTURE_SIZE || pname == GL_MAX_RENDERBUFFER_SIZE) data[0]=4096;
    else data[0]=0;
}
GL_APICALL void GL_APIENTRY glGetFloatv(GLenum pname, GLfloat *data)
{
    if(!data) return;
    if(pname == GL_COLOR_CLEAR_VALUE) { for(int i=0;i<4;++i) data[i]=g.clear_color[i]; }
    else if(pname == GL_DEPTH_CLEAR_VALUE) data[0]=g.clear_depth;
    else data[0]=0.0f;
}
GL_APICALL void GL_APIENTRY glGetBooleanv(GLenum pname, GLboolean *data)
{
    if(!data) return;
    GLint v[4] = {0, 0, 0, 0}; glGetIntegerv(pname, v); data[0] = v[0] ? GL_TRUE : GL_FALSE;
}
GL_APICALL void GL_APIENTRY glReadPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, void *pixels)
{
    if(!pixels || format != GL_RGBA || type != GL_UNSIGNED_BYTE) return;
    flush();
    Target t = target();
    if(!t.pixels) return;
    unsigned char *out = (unsigned char *) pixels;
    for(int row=0; row<height; ++row)
    {
        int sy = y + row;
        int dy = height - 1 - row;
        if(sy < 0 || sy >= t.height) continue;
        for(int col=0; col<width; ++col)
        {
            int sx = x + col;
            if(sx < 0 || sx >= t.width) continue;
            uint32_t p = t.pixels[(size_t) sy * (size_t) t.width + (size_t) sx];
            unsigned char *q = out + ((size_t) dy * (size_t) width + (size_t) col) * 4;
            q[0] = (unsigned char)((p >> t.rshift) & 0xFFu);
            q[1] = (unsigned char)((p >> t.gshift) & 0xFFu);
            q[2] = (unsigned char)((p >> t.bshift) & 0xFFu);
            q[3] = (unsigned char)((p >> t.ashift) & 0xFFu);
        }
    }
}

/* ---------------- GLES3 近似 ---------------- */

GL_APICALL void GL_APIENTRY glDrawBuffers(GLsizei, const GLenum *) {}
GL_APICALL void GL_APIENTRY glReadBuffer(GLenum) {}
GL_APICALL void GL_APIENTRY glBlitFramebuffer(GLint sx0, GLint sy0, GLint sx1, GLint sy1,
                                              GLint dx0, GLint dy0, GLint dx1, GLint dy1,
                                              GLbitfield mask, GLenum)
{
    if(!(mask & GL_COLOR_BUFFER_BIT)) return;
    flush();
    Target src = target();
    Target dst = make_target(g.width, g.height, g.default_fb.pixels.data());
    if(!src.pixels || !dst.pixels || src.width == dst.width && src.pixels == dst.pixels) return;
    int sw = std::abs(sx1-sx0), sh = std::abs(sy1-sy0);
    int dw = std::abs(dx1-dx0), dh = std::abs(dy1-dy0);
    if(sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
    for(int y=0;y<dh;++y)
    {
        int ddy = dy0 + (dy1>=dy0 ? y : -y);
        if(ddy < 0 || ddy >= dst.height) continue;
        int ssy = sy0 + (int)((long long)y*sh/dh);
        if(ssy < 0 || ssy >= src.height) continue;
        for(int x=0;x<dw;++x)
        {
            int ddx = dx0 + (dx1>=dx0 ? x : -x);
            if(ddx < 0 || ddx >= dst.width) continue;
            int ssx = sx0 + (int)((long long)x*sw/dw);
            if(ssx < 0 || ssx >= src.width) continue;
            dst.pixels[(size_t)ddy*dst.width+ddx] = src.pixels[(size_t)ssy*src.width+ssx];
        }
    }
}
GL_APICALL void GL_APIENTRY glClearBufferfv(GLenum buffer, GLint, const GLfloat *value)
{
    if(!value) return;
    if(buffer == GL_COLOR) glClearColor(value[0],value[1],value[2],value[3]), glClear(GL_COLOR_BUFFER_BIT);
    else if(buffer == GL_DEPTH) glClearDepthf(value[0]), glClear(GL_DEPTH_BUFFER_BIT);
}
GL_APICALL void GL_APIENTRY glClearBufferiv(GLenum buffer, GLint, const GLint *value)
{
    if(value && buffer == GL_COLOR) glClearColor((float)value[0]/255.0f,(float)value[1]/255.0f,(float)value[2]/255.0f,(float)value[3]/255.0f), glClear(GL_COLOR_BUFFER_BIT);
}
GL_APICALL void GL_APIENTRY glClearBufferuiv(GLenum buffer, GLint, const GLuint *value)
{
    if(value && buffer == GL_COLOR) glClearColor((float)value[0]/255.0f,(float)value[1]/255.0f,(float)value[2]/255.0f,(float)value[3]/255.0f), glClear(GL_COLOR_BUFFER_BIT);
}
GL_APICALL void GL_APIENTRY glClearBufferfi(GLenum buffer, GLint, GLfloat depth, GLint)
{
    if(buffer == GL_DEPTH_STENCIL) { glClearDepthf(depth); glClear(GL_DEPTH_BUFFER_BIT); }
}

#include "gles_stubs.inc"

} // extern "C"
