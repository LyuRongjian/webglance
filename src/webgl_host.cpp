/*
 * webgl_host.cpp —— 阶段62：WebGL 1 宿主层（PortableGL 软件后端）
 *
 * 这里只做“GL 调用 + GLSL 形状识别”，不碰 JS 语义。重点边界写在这：
 *  - PortableGL 不解析 GLSL。这里的 shim 只认常见教学/演示 shader 的形状：
 *      attribute vec3/vec4 position、attribute vec4 color、attribute vec2 texcoord；
 *      uniform mat4（1 个或 2 个矩阵）；
 *      varying vec4 color / varying vec2 texcoord；
 *      fragment 写 gl_FragColor = 常量 / varying / texture2D(...)。
 *    其它写法在 link 阶段失败，getProgramInfoLog 给出原因。
 *  - 纹理只支持 RGBA/UNSIGNED_BYTE 的 texImage2D 原始字节；不接受 HTMLImageElement。
 *  - 本后端的 framebuffer 是 PortableGL 的 backbuf，读回时上下翻转成 Canvas 的左上原点。
 */
#include "webgl_host.h"
#include "canvas_host.h"
#include "glsl_eval.h"
#include "swpaint/swpaint.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#define PGL_PREFIX_TYPES
#define PORTABLEGL_IMPLEMENTATION
#include "portablegl.h"

namespace mini_ele
{

struct webgl_ctx;

namespace
{

struct shader_obj
{
    unsigned    type     = 0;
    std::string source;
    bool        compiled = false;
    std::string info;
};

struct buffer_obj
{
    unsigned gl_id = 0;
    // WebGL2 get BufferSubData copy CPU
    // WebGL2 getBufferSubData 的 CPU 副本
    std::vector<unsigned char> data;
};

struct texture_level
{
    int      width  = 0;
    int      height = 0;
    unsigned format = 0x1908u; /* GL_RGBA */
    unsigned type   = 0x1401u; /* GL_UNSIGNED_BYTE */
    std::vector<unsigned char> data;
};

struct texture_obj
{
    unsigned gl_id    = 0;
    int      width    = 0;
    int      height   = 0;
    unsigned format   = 0x1908u;
    unsigned type     = 0x1401u;
    // Software painters own texture content; non-software painters are still held by PortableGL.
    // 软件画家 自有纹理内容；非 软件画家 仍由 PortableGL 持有。
    std::map<int, texture_level> levels;
    int      min_filter = 0x2601; /* GL_LINEAR */
    int      mag_filter = 0x2601;
    int      wrap_s     = 0x2901; /* GL_REPEAT */
    int      wrap_t     = 0x2901;
    bool     mipmap     = false;
};

struct renderbuffer_obj
{
    unsigned gl_id  = 0;
    int      width  = 0;
    int      height = 0;
    unsigned format = 0;
    // Software painter CPU renderbuffer. The current approximation achieves the retention of only one RGBA8 -sized placeholder storage,
    // Depth/template attachments are not involved in pixel operations.
    // 软件画家 CPU renderbuffer。当前近似实现只保留一份 RGBA8 大小的占位存储，
    // 深度/模板附件不参与像素运算。
    std::vector<unsigned char> data;
};

struct framebuffer_obj
{
    unsigned gl_id       = 0;
    unsigned texture_key = 0;
    unsigned depth_texture_key = 0;
    unsigned renderbuffer_key = 0;
    unsigned depth_renderbuffer_key = 0;
    int      width       = 0;
    int      height      = 0;
    // Software painters directly lower the drawing results on their FBO pixels and avoid borrowing backbuf again.
    // 软件画家 直接把绘制结果落在自己的 FBO 像素上，避免再向 PortableGL 借 backbuf。
    swpaint::Framebuffer zfb;
};

struct attrib_info
{
    std::string name;
    std::string type;
    int         location = -1;
};

struct uniform_info
{
    std::string name;
    std::string type;
    // Subscript for float in uniform_data
    // 在 uniform_data[] 里的 float 下标
    int         offset = -1;
    // Number of float values
    // 浮点值个数
    int         size   = 0;
    // Sampler2D slot, 0.3;-1 for non-sampler
    // sampler2D 的槽位，0..3；-1 表示非采样器
    int         sampler_slot = -1;
};

// C side shadow gets uniform blocks. The layout has to be stable.
// C 侧 shader 函数拿到的 uniform 块。布局必须稳定，别塞 std::string。
struct webgl_uniforms
{
    pgl_mat4 mat0;
    pgl_mat4 mat1;
    pgl_vec4 color;
    int      pos_loc   = 0;
    int      pos_size  = 3;
    // 0 = non-multiple matrix, 1 = one MVP, 2 = prevention * modelview
    // 0=不乘矩阵，1=一个 MVP，2=projection * modelview
    int      mat_mode  = 0;
    int      color_loc = -1;
    int      tex_loc   = -1;
    int      out_color = 0;
    int      out_tex   = 0;
    // 0 = constant colour, 1 = varying colour, 2 = pure texture, 3 = colour* texture
    // 0=常量色，1=varying 色，2=纯纹理，3=色 * 纹理
    int      frag_mode = 0;
    int      tex_unit  = 0;
    unsigned tex_name  = 0;
    // Limited Multiple Textures: Up to 4 sampler2D, shared with textor varying.
    // 有限多纹理：最多 4 个 sampler2D，共用同一组 texcoord varying。
    int      sampler_count = 0;
    int      sampler_units[4] = {0, 0, 0, 0};
    unsigned sampler_tex[4]   = {0, 0, 0, 0};
    // Mini_ele *, interpreter path
    // mini_ele::GlslProgram*，解释器路径
    void    *glsl        = nullptr;
    // Webgl_ctx *, texture sampling
    // webgl_ctx*，纹理采样用
    void    *glsl_ctx    = nullptr;
    float    data[128];
};

struct program_obj
{
    unsigned    gl_id       = 0;
    unsigned    vs          = 0;
    unsigned    fs          = 0;
    bool        linked      = false;
    std::string info;
    std::vector<attrib_info>  attribs;
    std::vector<uniform_info> uniforms;
    std::shared_ptr<mini_ele::GlslProgram> glsl_program;
    webgl_uniforms uni;
};

static unsigned glsl_bound_texture(webgl_ctx *gl, int unit);

static void glsl_sample_texture(void *user, int unit, float u, float v, float out[4])
{
    webgl_uniforms *w = static_cast<webgl_uniforms *>(user);
    webgl_ctx *gl = w ? static_cast<webgl_ctx *>(w->glsl_ctx) : nullptr;
    unsigned tex = glsl_bound_texture(gl, unit);
    pgl_vec4 c = texture2D(tex, u, v);
    out[0] = c.x;
    out[1] = c.y;
    out[2] = c.z;
    out[3] = c.w;
}

static void webgl_vertex_shader(float *vs_output, pgl_vec4 *vertex_attribs, Shader_Builtins *builtins,
                                void *uniforms)
{
    webgl_uniforms *u = static_cast<webgl_uniforms *>(uniforms);
    if(!u) return;

    if(u->glsl)
    {
        float pos[4] = {0, 0, 0, 1};
        glsl_run_vertex(static_cast<GlslProgram *>(u->glsl),
                        vertex_attribs ? &vertex_attribs[0].x : nullptr,
                        u->data, vs_output, pos);
        builtins->gl_Position = make_v4(pos[0], pos[1], pos[2], pos[3]);
        return;
    }

    pgl_vec4 pos = vertex_attribs[u->pos_loc];
    if(u->pos_size == 3) pos.w = 1.0f;

    pgl_vec4 clip = pos;
    if(u->mat_mode == 1)
        clip = mult_m4_v4(u->mat0, pos);
    else if(u->mat_mode == 2)
        clip = mult_m4_v4(u->mat0, mult_m4_v4(u->mat1, pos));

    builtins->gl_Position = clip;

    int off = 0;
    if(u->out_color)
    {
        pgl_vec4 c = u->color;
        if(u->color_loc >= 0) c = vertex_attribs[u->color_loc];
        vs_output[off + 0] = c.x;
        vs_output[off + 1] = c.y;
        vs_output[off + 2] = c.z;
        vs_output[off + 3] = c.w;
        off += 4;
    }
    if(u->out_tex)
    {
        pgl_vec4 t = make_v4(0.0f, 0.0f, 0.0f, 1.0f);
        if(u->tex_loc >= 0) t = vertex_attribs[u->tex_loc];
        vs_output[off + 0] = t.x;
        vs_output[off + 1] = t.y;
        off += 2;
    }
}

static void webgl_fragment_shader(float *fs_input, Shader_Builtins *builtins, void *uniforms)
{
    webgl_uniforms *u = static_cast<webgl_uniforms *>(uniforms);
    if(!u) return;

    if(u->glsl)
    {
        int discarded = 0;
        float color[4] = {0, 0, 0, 1};
        float frag_coord[4] = {
            builtins->gl_FragCoord.x, builtins->gl_FragCoord.y,
            builtins->gl_FragCoord.z, builtins->gl_FragCoord.w
        };
        if(!glsl_run_fragment(static_cast<GlslProgram *>(u->glsl), fs_input, u->data,
                              frag_coord, builtins->gl_FrontFacing ? 1 : 0,
                              glsl_sample_texture, u, &discarded, color))
        {
            builtins->gl_FragColor = make_v4(1.0f, 0.0f, 1.0f, 1.0f);
            return;
        }
        if(discarded)
        {
            builtins->discard = GL_TRUE;
            return;
        }
        builtins->gl_FragColor = make_v4(color[0], color[1], color[2], color[3]);
        return;
    }

    pgl_vec4 color = u->color;
    switch(u->frag_mode)
    {
        case 1:
            color = pgl_vec4{fs_input[0], fs_input[1], fs_input[2], fs_input[3]};
            break;
        case 2:
        case 3:
        {
            int uv_off = u->frag_mode == 3 ? 4 : 0;
            pgl_vec4 texel = make_v4(1.0f, 1.0f, 1.0f, 1.0f);
            for(int i = 0; i < u->sampler_count && i < 4; ++i)
            {
                pgl_vec4 t = texture2D(u->sampler_tex[i], fs_input[uv_off + 0], fs_input[uv_off + 1]);
                texel = i == 0 ? t
                              : pgl_vec4{texel.x * t.x, texel.y * t.y, texel.z * t.z, texel.w * t.w};
            }
            if(u->frag_mode == 3)
                color = mult_v4s(pgl_vec4{fs_input[0], fs_input[1], fs_input[2], fs_input[3]}, texel);
            else
                color = texel;
            break;
        }
        default:
            break;
    }
    builtins->gl_FragColor = color;
}

static std::string lower_copy(std::string s)
{
    for(char &c : s) c = (char) std::tolower((unsigned char) c);
    return s;
}

static bool is_word_char(char c)
{
    return std::isalnum((unsigned char) c) || c == '_';
}

static std::string strip_comments(const std::string &src)
{
    std::string out;
    out.reserve(src.size());
    for(size_t i = 0; i < src.size();)
    {
        if(src[i] == '/' && i + 1 < src.size() && src[i + 1] == '/')
        {
            i += 2;
            while(i < src.size() && src[i] != '\n') ++i;
        }
        else if(src[i] == '/' && i + 1 < src.size() && src[i + 1] == '*')
        {
            i += 2;
            while(i + 1 < src.size() && !(src[i] == '*' && src[i + 1] == '/')) ++i;
            i = (i + 1 < src.size()) ? i + 2 : src.size();
        }
        else
            out.push_back(src[i++]);
    }
    return out;
}

static std::string strip_preprocessor(const std::string &src)
{
    std::string out;
    out.reserve(src.size());
    size_t pos = 0;
    while(pos <= src.size())
    {
        size_t end = src.find('\n', pos);
        if(end == std::string::npos) end = src.size();
        std::string line = src.substr(pos, end - pos);
        size_t first = 0;
        while(first < line.size() && std::isspace((unsigned char) line[first])) ++first;
        if(first < line.size() && line[first] == '#')
        {
            // Preprocessor line whole line lost;#version / #ifdef GL_ES
            // 预处理器行整行丢掉；#version / #ifdef GL_ES 对 shim 没意义
        }
        else
            out.append(line).push_back('\n');
        if(end == src.size()) break;
        pos = end + 1;
    }
    return out;
}

static std::vector<std::string> words(const std::string &s)
{
    std::vector<std::string> out;
    size_t i = 0;
    while(i < s.size())
    {
        while(i < s.size() && !is_word_char(s[i])) ++i;
        size_t b = i;
        while(i < s.size() && is_word_char(s[i])) ++i;
        if(i > b) out.push_back(s.substr(b, i - b));
    }
    return out;
}

static std::vector<attrib_info> parse_decls(const std::string &src, const std::string &qualifier)
{
    std::vector<attrib_info> out;
    std::size_t pos = 0;
    while(pos < src.size())
    {
        std::size_t q = src.find(qualifier, pos);
        if(q == std::string::npos) break;
        if(q > 0 && is_word_char(src[q - 1]))
        {
            pos = q + qualifier.size();
            continue;
        }
        std::size_t end = q + qualifier.size();
        if(end < src.size() && is_word_char(src[end]))
        {
            pos = end;
            continue;
        }
        std::size_t semi = src.find(';', end);
        if(semi == std::string::npos) break;

        std::vector<std::string> w = words(src.substr(end, semi - end));
        std::size_t ti = 0;
        while(ti < w.size() && (w[ti] == "lowp" || w[ti] == "mediump" || w[ti] == "highp")) ++ti;
        if(ti + 1 < w.size())
        {
            attrib_info a;
            a.type = w[ti];
            a.name = w[ti + 1];
            a.location = (int) out.size();
            out.push_back(a);
        }
        pos = semi + 1;
    }
    return out;
}

static std::vector<uniform_info> parse_uniform_decls(const std::string &src)
{
    std::vector<attrib_info> raw = parse_decls(src, "uniform");
    std::vector<uniform_info> out;
    for(const attrib_info &a : raw)
    {
        uniform_info u;
        u.name = a.name;
        u.type = a.type;
        if(a.type == "mat4") u.size = 16;
        else if(a.type == "mat3") u.size = 9;
        else if(a.type == "mat2") u.size = 4;
        else if(a.type == "vec4") u.size = 4;
        else if(a.type == "vec3") u.size = 3;
        else if(a.type == "vec2") u.size = 2;
        else u.size = 1;
        out.push_back(u);
    }
    return out;
}

static bool attr_is_vec(const attrib_info &a) { return a.type == "vec2" || a.type == "vec3" || a.type == "vec4"; }

static int find_attr(const std::vector<attrib_info> &attrs, const std::vector<std::string> &prefer,
                     const std::string &type, int exclude = -1)
{
    for(size_t i = 0; i < attrs.size(); ++i)
    {
        if((int) i == exclude) continue;
        std::string n = lower_copy(attrs[i].name);
        for(const std::string &p : prefer)
            if(n.find(p) != std::string::npos) return (int) i;
    }
    for(size_t i = 0; i < attrs.size(); ++i)
    {
        if((int) i == exclude) continue;
        if(type.size() && attrs[i].type != type) continue;
        if(attr_is_vec(attrs[i])) return (int) i;
    }
    return -1;
}

static int varying_float_count(const std::vector<attrib_info> &varyings, const std::string &name)
{
    for(const attrib_info &v : varyings)
        if(v.name == name)
        {
            if(v.type == "vec4") return 4;
            if(v.type == "vec3") return 3;
            if(v.type == "vec2") return 2;
            return 1;
        }
    return 0;
}

static bool contains_word(const std::string &s, const std::string &w)
{
    if(w.empty()) return false;
    size_t pos = 0;
    while((pos = s.find(w, pos)) != std::string::npos)
    {
        bool left  = pos == 0 ? true : !is_word_char(s[pos - 1]);
        bool right = pos + w.size() >= s.size() ? true : !is_word_char(s[pos + w.size()]);
        if(left && right) return true;
        pos += w.size();
    }
    return false;
}

static bool parse_vec4_const(const std::string &expr, pgl_vec4 *out)
{
    std::size_t p = expr.find("vec4");
    if(p == std::string::npos) return false;
    std::size_t l = expr.find('(', p);
    std::size_t r = expr.find(')', l);
    if(l == std::string::npos || r == std::string::npos) return false;
    std::string inner = expr.substr(l + 1, r - l - 1);
    std::vector<float> v;
    const char *s = inner.c_str();
    while(*s && v.size() < 4)
    {
        char *end = nullptr;
        float x = std::strtof(s, &end);
        if(end == s) break;
        v.push_back(x);
        s = end;
        while(*s == ',' || std::isspace((unsigned char) *s)) ++s;
    }
    if(v.size() == 1) v = {v[0], v[0], v[0], v[0]};
    if(v.size() == 2) v = {v[0], v[1], 0.0f, 1.0f};
    if(v.size() == 3) v.push_back(1.0f);
    if(v.size() != 4) return false;
    out->x = v[0]; out->y = v[1]; out->z = v[2]; out->w = v[3];
    return true;
}

static void set_mat_identity(pgl_mat4 *m)
{
    std::memset(m, 0, sizeof(*m));
    (*m)[0] = 1.0f; (*m)[5] = 1.0f; (*m)[10] = 1.0f; (*m)[15] = 1.0f;
}

} /* namespace */

struct sw_attrib_binding
{
    unsigned buffer = 0;
    int      size = 4;
    unsigned type = 0x1406; /* GL_FLOAT */
    int      stride = 0;
    size_t   offset = 0;
    bool     normalized = false;
    unsigned divisor = 0;
    // When not covered by vertex AttribPointer, WebGL uses constant vertex properties.
    // 未被 vertexAttribPointer 覆盖时，WebGL 使用常量顶点属性。
    float    constant[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    bool     has_pointer = false;
};

// WebGL2 VAO Minimum CPU status: attribute pointer, enable position, instance and
// ELEMENT_ARRAY_BUFFER Tie with VAO switch. 0 VAO is the default status.
// WebGL2 VAO 的最小 CPU 状态：attribute 指针、enable 位、实例 divisor 和
// ELEMENT_ARRAY_BUFFER 绑定都随 VAO 切换。0 号 VAO 是默认状态。
struct sw_vao_state
{
    std::unordered_map<unsigned, sw_attrib_binding> attribs;
    std::unordered_map<unsigned, bool> enabled;
    unsigned element_buffer = 0;
};

struct webgl_ctx
{
    canvas_entry *owner = nullptr;
    glContext     gl;
    pix_t        *backbuf = nullptr;
    swpaint::Framebuffer sw_fb;
    int           w = 0;
    int           h = 0;
    int           version = 0;
    std::vector<unsigned char> rgba;
    std::vector<unsigned char> flip;
    // Stage 68:C side, software painter, painter back end, close to taking over WebGL
    // 阶段68：C 侧 软件画家 画家后端，近似接管 WebGL
    bool          sw_paint = false;
    swpaint::Painter sw_painter;
    sw_vao_state sw_default_vao;
    std::unordered_map<unsigned, sw_vao_state> sw_vaos;

    unsigned next_id = 1;
    std::unordered_map<unsigned, shader_obj>  shaders;
    // Std::map: program_obj Address must be stable (uniform pointer hanging here)
    // std::map：program_obj 地址必须稳定（uniform 指针挂在这里）
    std::map<unsigned, program_obj> programs;
    std::unordered_map<unsigned, buffer_obj>  buffers;
    std::unordered_map<unsigned, texture_obj> textures;
    std::map<unsigned, framebuffer_obj> framebuffers;

    unsigned current_program = 0;
    unsigned bound_array_buffer = 0;
    unsigned bound_element_buffer = 0;
    unsigned bound_framebuffer = 0;
    unsigned bound_framebuffer_id = 0;
    unsigned bound_vertex_array = 0;
    unsigned bound_renderbuffer = 0;
    bool     webgl2 = false;
    std::unordered_map<unsigned, GLuint> vertex_arrays;
    std::unordered_map<unsigned, renderbuffer_obj> renderbuffers;
    unsigned bound_textures[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    unsigned bound_texture_keys[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    int      active_unit = 0;
    bool     depth_test = false;
    bool     blend = false;
    bool     cull_face = false;
    bool     scissor_test = false;

    GLint    max_texture_size = 2048;
    GLint    max_vertex_attribs = 8;
    GLint    max_texture_units = 8;

    // Stage 63: Status query and pixel package status
    // 阶段63：状态查询与像素打包状态
    int      viewport[4] = {0, 0, 0, 0};
    int      scissor[4] = {0, 0, 0, 0};
    float    clear_color[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float    clear_depth = 1.0f;
    float    depth_range[2] = {0.0f, 1.0f};
    int      color_mask[4] = {1, 1, 1, 1};
    unsigned blend_eq_rgb = 0x8006u;
    unsigned blend_eq_alpha = 0x8006u;
    int      pack_alignment = 4;
    int      unpack_alignment = 4;
    bool     unpack_flip_y = false;
    bool     unpack_premultiply = false;
};

namespace
{
static unsigned glsl_bound_texture(webgl_ctx *gl, int unit)
{
    return (gl && unit >= 0 && unit < 8) ? gl->bound_textures[unit] : 0;
}

static sw_vao_state &sw_current_vao(webgl_ctx *gl)
{
    if(!gl || gl->bound_vertex_array == 0) return gl->sw_default_vao;
    auto it = gl->sw_vaos.find(gl->bound_vertex_array);
    if(it == gl->sw_vaos.end()) return gl->sw_default_vao;
    return it->second;
}

static framebuffer_obj *sw_bound_framebuffer(webgl_ctx *gl)
{
    if(!gl || gl->bound_framebuffer == 0) return nullptr;
    auto it = gl->framebuffers.find(gl->bound_framebuffer);
    return it == gl->framebuffers.end() ? nullptr : &it->second;
}

static webgl_ctx *g_current = nullptr;

// Software painters recognize their 32-bit packaged pixels: 0x AARRGGBB, and PortableGL default formatting decoupling.
// 软件画家 只认自己的 32 位打包像素：0xAARRGGBB，和 PortableGL 的默认格式解耦。
static swpaint::Target sw_target(webgl_ctx *gl)
{
    swpaint::Target t;
    if(!gl) return t;
    t.width = gl->w;
    t.height = gl->h;
    // Software painters take their 32-bit frame buffer; Backbuf only serves legacy PortableGL paths.
    // 软件画家 走自己的 32 位帧缓冲；backbuf 只服务 legacy PortableGL 路径。
    t.pixels = gl->sw_paint ? gl->sw_fb.pixels.data() : nullptr;
    if(gl->sw_paint && gl->bound_framebuffer)
    {
        framebuffer_obj *fb = sw_bound_framebuffer(gl);
        if(fb && fb->zfb.width > 0 && fb->zfb.height > 0 &&
           fb->zfb.pixels.size() == (size_t) fb->zfb.width * (size_t) fb->zfb.height)
        {
            t.width = fb->zfb.width;
            t.height = fb->zfb.height;
            t.pixels = fb->zfb.pixels.data();
        }
        else
        {
            // Incomplete FBO cannot fall back to the default frame buffer, otherwise clear/draw will contaminate the canvas.
            // 不完整 FBO 不能回落到默认帧缓冲，否则 clear/draw 会污染画布。
            t.width = 0;
            t.height = 0;
            t.pixels = nullptr;
        }
    }
    t.rshift = 16;
    t.gshift = 8;
    t.bshift = 0;
    t.ashift = 24;
    for(int i = 0; i < 4; ++i) t.viewport[i] = gl->viewport[i];
    t.depth_test = gl->depth_test;
    return t;
}

// The canvas can always read the default frame buffer and cannot be used as a canvas for the current binding of FBO.
// 画布贴图永远读默认帧缓冲，不能因为当前绑定了 FBO 就把 FBO 内容当成画布。
static swpaint::Target sw_default_target(webgl_ctx *gl)
{
    swpaint::Target t;
    if(!gl) return t;
    t.width = gl->w;
    t.height = gl->h;
    t.pixels = gl->sw_paint ? gl->sw_fb.pixels.data() : nullptr;
    t.rshift = 16;
    t.gshift = 8;
    t.bshift = 0;
    t.ashift = 24;
    for(int i = 0; i < 4; ++i) t.viewport[i] = gl->viewport[i];
    t.depth_test = gl->depth_test;
    return t;
}

static bool sw_flush(webgl_ctx *gl)
{
    if(!gl || !gl->sw_paint) return false;
    bool touched = gl->sw_painter.flush(sw_target(gl));
    if(touched) webgl_touch(gl);
    return touched;
}

static void sw_alloc_backbuf(webgl_ctx *gl, int width, int height)
{
    if(!gl) return;
    gl->sw_fb.resize(width, height);
    gl->sw_painter.release_depth();
}

// WebGL The constant is the Khronos standard value; PortableGL the GLenum is its own serial number of the count,
// A large number of these are not identical (e.g. GL_ARRAY_BUFFER is not 0x8892 in PortableGL).
// All constants coming in from JS must be translated here once.
// WebGL 的常量是 Khronos 标准值；PortableGL 的 GLenum 是它自己的枚举序号，
// 两者大量不相等（例如 GL_ARRAY_BUFFER 在 PortableGL 里不是 0x8892）。
// 所有从 JS 进来的常量都必须在这里翻译一次。
static GLenum pgl_target(unsigned v)
{
    switch(v)
    {
        case 0x8892: return GL_ARRAY_BUFFER;
        case 0x8893: return GL_ELEMENT_ARRAY_BUFFER;
        case 0x0DE1: return GL_TEXTURE_2D;
        case 0x8513: return GL_TEXTURE_CUBE_MAP;
        case 0x8515: return GL_TEXTURE_CUBE_MAP_POSITIVE_X;
        case 0x8516: return GL_TEXTURE_CUBE_MAP_NEGATIVE_X;
        case 0x8517: return GL_TEXTURE_CUBE_MAP_POSITIVE_Y;
        case 0x8518: return GL_TEXTURE_CUBE_MAP_NEGATIVE_Y;
        case 0x8519: return GL_TEXTURE_CUBE_MAP_POSITIVE_Z;
        case 0x851A: return GL_TEXTURE_CUBE_MAP_NEGATIVE_Z;
        case 0x806F: return GL_TEXTURE_3D;
        case 0x8C1A: return GL_TEXTURE_2D_ARRAY;
        case 0x8D40: return GL_FRAMEBUFFER;
        case 0x8CA8: return GL_READ_FRAMEBUFFER;
        case 0x8CA9: return GL_DRAW_FRAMEBUFFER;
        case 0x8D41: return GL_RENDERBUFFER;
        default: return (GLenum) v;
    }
}

static GLenum pgl_filter(unsigned v)
{
    switch(v)
    {
        case 0x2600: return GL_NEAREST;
        case 0x2601: return GL_LINEAR;
        default: return (GLenum) v;
    }
}

static GLenum pgl_usage(unsigned v)
{
    switch(v)
    {
        case 0x88E0: return GL_STREAM_DRAW;
        case 0x88E4: return GL_STATIC_DRAW;
        case 0x88E8: return GL_DYNAMIC_DRAW;
        default: return (GLenum) v;
    }
}

static GLenum pgl_type(unsigned v)
{
    switch(v)
    {
        case 0x1400: return GL_BYTE;
        case 0x1401: return GL_UNSIGNED_BYTE;
        case 0x1402: return GL_SHORT;
        case 0x1403: return GL_UNSIGNED_SHORT;
        case 0x1404: return GL_INT;
        case 0x1405: return GL_UNSIGNED_INT;
        case 0x1406: return GL_FLOAT;
        default: return (GLenum) v;
    }
}

static GLenum pgl_format(unsigned v)
{
    switch(v)
    {
        case 0x1902: return GL_DEPTH_COMPONENT;
        case 0x1906: return GL_ALPHA;
        case 0x1907: return GL_RGB;
        case 0x1908: return GL_RGBA;
        case 0x1909: return GL_LUMINANCE;
        case 0x190A: return GL_LUMINANCE_ALPHA;
        default: return (GLenum) v;
    }
}

// WebGL2 Sized internalformat-> PortableGL.
// Only the PGL maps are really several of the storage paths; the rest is handed over to PGL so that it can be reported in getError.
// WebGL2 的 sized internalformat -> PortableGL 的内部格式。
// 只映射 PGL 真正有存储路径的几种；其余原样交给 PGL，让它在 getError 里报出来。
static GLenum pgl_internal_format(unsigned v)
{
    switch(v)
    {
        case 0x8051: return GL_RGB;       /* RGB8 */
        case 0x8058: return GL_RGBA;      /* RGBA8 */
        case 0x8814: return GL_RGBA32F;   /* RGBA32F */
        case 0x881A: return GL_RGBA16F;   /* RGBA16F */
        case 0x8C41: return GL_SRGB8;     /* SRGB8 */
        case 0x8C43: return GL_SRGB8_ALPHA8;
        default: return pgl_format(v);
    }
}

static GLenum pgl_color_attachment(unsigned v)
{
    if(v == 0) return GL_NONE;
    if(v >= 0x8CE0 && v <= 0x8CE3)
        return (GLenum) (GL_COLOR_ATTACHMENT0 + (GLint) (v - 0x8CE0));
    return (GLenum) v;
}

static GLenum pgl_framebuffer_attachment(unsigned v)
{
    switch(v)
    {
        case 0x8D00: return GL_DEPTH_ATTACHMENT;
        case 0x8D20: return GL_STENCIL_ATTACHMENT;
        case 0x821A: return GL_DEPTH_STENCIL_ATTACHMENT;
        default: return pgl_color_attachment(v);
    }
}

static GLenum pgl_renderbuffer_format(unsigned v)
{
    switch(v)
    {
        case 0x81A5: return GL_DEPTH_COMPONENT16;
        case 0x81A6: return GL_DEPTH_COMPONENT24;
        case 0x8CAC: return GL_DEPTH_COMPONENT32F;
        case 0x88F0: return GL_DEPTH24_STENCIL8;
        case 0x8D48: return GL_STENCIL_INDEX8;
        default: return (GLenum) v;
    }
}

static GLenum pgl_clear_buffer(unsigned v)
{
    switch(v)
    {
        case 0x1800: return GL_COLOR;
        case 0x1801: return GL_DEPTH;
        case 0x1802: return GL_STENCIL;
        case 0x84F9: return GL_DEPTH_STENCIL;
        default: return (GLenum) v;
    }
}

static GLbitfield pgl_clear_mask(unsigned v)
{
    GLbitfield mask = 0;
    if(v & 0x00004000) mask |= GL_COLOR_BUFFER_BIT;
    if(v & 0x00000100) mask |= GL_DEPTH_BUFFER_BIT;
    if(v & 0x00000400) mask |= GL_STENCIL_BUFFER_BIT;
    return mask;
}

static GLenum pgl_draw_mode(unsigned v)
{
    switch(v)
    {
        case 0: return GL_POINTS;
        case 1: return GL_LINES;
        case 2: return GL_LINE_LOOP;
        case 3: return GL_LINE_STRIP;
        case 4: return GL_TRIANGLES;
        case 5: return GL_TRIANGLE_STRIP;
        case 6: return GL_TRIANGLE_FAN;
        default: return (GLenum) v;
    }
}

static GLenum pgl_cap(unsigned v)
{
    switch(v)
    {
        case 0x0B44: return GL_CULL_FACE;
        case 0x0BE2: return GL_BLEND;
        case 0x0B71: return GL_DEPTH_TEST;
        case 0x0B90: return GL_STENCIL_TEST;
        case 0x0C11: return GL_SCISSOR_TEST;
        case 0x8037: return GL_POLYGON_OFFSET_FILL;
        // PortableGL No sample coverage/ raster disposal status; do not drop it as unknown to PGL.
        // PortableGL 没有采样覆盖率/光栅丢弃状态；不要把它当未知枚举丢给 PGL。
        case 0x809E: /* SAMPLE_ALPHA_TO_COVERAGE */
        case 0x80A0: /* SAMPLE_COVERAGE */
        case 0x8C89: /* RASTERIZER_DISCARD */
            return 0;
        default: return (GLenum) v;
    }
}

static GLenum pgl_depth_func(unsigned v)
{
    switch(v)
    {
        case 0x0200: return GL_NEVER;
        case 0x0201: return GL_LESS;
        case 0x0202: return GL_EQUAL;
        case 0x0203: return GL_LEQUAL;
        case 0x0204: return GL_GREATER;
        case 0x0205: return GL_NOTEQUAL;
        case 0x0206: return GL_GEQUAL;
        case 0x0207: return GL_ALWAYS;
        default: return (GLenum) v;
    }
}

static GLenum pgl_stencil_op(unsigned v)
{
    switch(v)
    {
        case 0x0000: return GL_ZERO;
        case 0x1E00: return GL_KEEP;
        case 0x1E01: return GL_REPLACE;
        case 0x1E02: return GL_INCR;
        case 0x1E03: return GL_DECR;
        case 0x150A: return GL_INVERT;
        case 0x8507: return GL_INCR_WRAP;
        case 0x8508: return GL_DECR_WRAP;
        default: return (GLenum) v;
    }
}

static GLenum pgl_blend(unsigned v)
{
    switch(v)
    {
        case 0: return GL_ZERO;
        case 1: return GL_ONE;
        case 0x0300: return GL_SRC_COLOR;
        case 0x0301: return GL_ONE_MINUS_SRC_COLOR;
        case 0x0302: return GL_SRC_ALPHA;
        case 0x0303: return GL_ONE_MINUS_SRC_ALPHA;
        case 0x0304: return GL_DST_ALPHA;
        case 0x0305: return GL_ONE_MINUS_DST_ALPHA;
        case 0x0306: return GL_DST_COLOR;
        case 0x0307: return GL_ONE_MINUS_DST_COLOR;
        case 0x0308: return GL_SRC_ALPHA_SATURATE;
        default: return (GLenum) v;
    }
}

static GLenum pgl_blend_eq(unsigned v)
{
    switch(v)
    {
        case 0x8006: return GL_FUNC_ADD;
        case 0x8007: return GL_MIN;
        case 0x8008: return GL_MAX;
        case 0x800A: return GL_FUNC_SUBTRACT;
        case 0x800B: return GL_FUNC_REVERSE_SUBTRACT;
        default: return (GLenum) v;
    }
}

static GLenum pgl_cull(unsigned v)
{
    switch(v)
    {
        case 0x0404: return GL_FRONT;
        case 0x0405: return GL_BACK;
        case 0x0408: return GL_FRONT_AND_BACK;
        default: return (GLenum) v;
    }
}

static GLenum pgl_front_face(unsigned v)
{
    switch(v)
    {
        case 0x0900: return GL_CW;
        case 0x0901: return GL_CCW;
        default: return (GLenum) v;
    }
}

static GLenum pgl_tex_pname(unsigned v)
{
    switch(v)
    {
        case 0x2800: return GL_TEXTURE_MAG_FILTER;
        case 0x2801: return GL_TEXTURE_MIN_FILTER;
        case 0x2802: return GL_TEXTURE_WRAP_S;
        case 0x2803: return GL_TEXTURE_WRAP_T;
        default: return (GLenum) v;
    }
}

static GLenum pgl_tex_value(unsigned v)
{
    switch(v)
    {
        case 0x2600: return GL_NEAREST;
        case 0x2601: return GL_LINEAR;
        case 0x2700: return GL_NEAREST_MIPMAP_NEAREST;
        case 0x2701: return GL_LINEAR_MIPMAP_NEAREST;
        case 0x2702: return GL_NEAREST_MIPMAP_LINEAR;
        case 0x2703: return GL_LINEAR_MIPMAP_LINEAR;
        case 0x2901: return GL_REPEAT;
        case 0x812F: return GL_CLAMP_TO_EDGE;
        case 0x8370: return GL_MIRRORED_REPEAT;
        default: return (GLenum) v;
    }
}

static GLenum pgl_texture_unit(unsigned v)
{
    switch(v)
    {
        case 0x84C0: return GL_TEXTURE0;
        case 0x84C1: return GL_TEXTURE1;
        case 0x84C2: return GL_TEXTURE2;
        case 0x84C3: return GL_TEXTURE3;
        case 0x84C4: return GL_TEXTURE4;
        case 0x84C5: return GL_TEXTURE5;
        case 0x84C6: return GL_TEXTURE6;
        case 0x84C7: return GL_TEXTURE7;
        default: return GL_TEXTURE0;
    }
}

static GLenum pgl_pixel_pname(unsigned v)
{
    switch(v)
    {
        case 0x0D05: return GL_PACK_ALIGNMENT;
        case 0x0CF5: return GL_UNPACK_ALIGNMENT;
        default: return (GLenum) v;
    }
}

static void make_current(webgl_ctx *gl)
{
    if(!gl) return;
    if(g_current != gl)
    {
        set_glContext(&gl->gl);
        g_current = gl;
    }
}

static program_obj *find_program(webgl_ctx *gl, unsigned id)
{
    auto it = gl->programs.find(id);
    return it == gl->programs.end() ? nullptr : &it->second;
}

// JS Uiform* calls without program (currently program is the target), so program = 0 falls to curent.
// JS 的 uniform* 调用不带 program（当前 program 就是目标），所以 program=0 时落到 current。
static program_obj *uniform_program(webgl_ctx *gl, unsigned program)
{
    return find_program(gl, program ? program : gl->current_program);
}

static bool uniform_offset(const program_obj *p, int location, int need, size_t *out)
{
    if(!p || !p->linked || location < 0) return false;
    if((size_t) location + (size_t) need > (sizeof(p->uni.data) / sizeof(p->uni.data[0]))) return false;
    if(out) *out = (size_t) location;
    return true;
}
} /* namespace */

webgl_ctx *webgl_create(canvas_entry *owner, int width, int height)
{
    if(width < 1 || height < 1) return nullptr;
    if(width > 4096 || height > 4096)
    {
        std::fprintf(stderr, "[webgl] 画布 %dx%d 超出软件后端上限 4096\n", width, height);
        return nullptr;
    }

    webgl_ctx *gl = new webgl_ctx();
    gl->owner = owner;
    gl->w = width;
    gl->h = height;

    if(!init_glContext(&gl->gl, &gl->backbuf, width, height))
    {
        std::fprintf(stderr, "[webgl] PortableGL 初始化失败（%dx%d）\n", width, height);
        delete gl;
        return nullptr;
    }
    make_current(gl);

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glViewport(0, 0, width, height);

    gl->max_texture_size = 2048;
    gl->max_vertex_attribs = 8;
    gl->max_texture_units = 8;
    gl->viewport[2] = width;
    gl->viewport[3] = height;
    gl->scissor[2] = width;
    gl->scissor[3] = height;
    gl->clear_color[0] = 0.0f;
    gl->clear_color[1] = 0.0f;
    gl->clear_color[2] = 0.0f;
    gl->clear_color[3] = 0.0f;

    const char *sw_env = std::getenv("WEBGLANCE_PAINTER");
    gl->sw_paint = sw_env && sw_env[0] && std::strcmp(sw_env, "0") != 0;
    const char *sw_edge = std::getenv("WEBGLANCE_EDGE");
    // By default, close to browser original WebGL; visible set 1 when Zdog style is required.
    // 默认不描边，视觉上更接近浏览器原生 WebGL；需要 Zdog 风格时显式设 1。
    bool sw_outline = sw_edge && sw_edge[0] && std::strcmp(sw_edge, "0") != 0;
    const char *sw_trace = std::getenv("WEBGLANCE_TRACE");
    bool sw_trace_on = sw_trace && sw_trace[0] && std::strcmp(sw_trace, "0") != 0;
    const char *sw_zbuf = std::getenv("WEBGLANCE_ZBUF");
    bool sw_zbuf_on = !(sw_zbuf && std::strcmp(sw_zbuf, "0") == 0);
    gl->sw_painter.configure(sw_outline, sw_trace_on, sw_zbuf_on);
    if(gl->sw_paint) sw_alloc_backbuf(gl, width, height);
    if(gl->sw_paint) std::fprintf(stderr, "[swpaint] C 软件画家后端接管 WebGL（近似渲染，edge=%d zbuf=%d）\n", sw_outline ? 1 : 0, sw_zbuf_on ? 1 : 0);

    std::fprintf(stderr, "[webgl] %s %dx%d 软件后端就绪\n", gl->sw_paint ? "软件画家 自有帧缓冲" : "PortableGL", width, height);
    return gl;
}

void webgl_destroy(webgl_ctx *gl)
{
    if(!gl) return;
    if(g_current == gl) g_current = nullptr;
    free_glContext(&gl->gl);
    delete gl;
}

int webgl_width(const webgl_ctx *gl) { return gl ? gl->w : 0; }
int webgl_height(const webgl_ctx *gl) { return gl ? gl->h : 0; }
void webgl_set_webgl2(webgl_ctx *gl, int enabled)
{
    if(gl) gl->webgl2 = enabled != 0;
}
int webgl_is_webgl2(const webgl_ctx *gl) { return (gl && gl->webgl2) ? 1 : 0; }
void webgl_set_immediate_sw(webgl_ctx *gl, int enabled)
{
    if(!gl) return;
    bool on = enabled != 0;
    if(on && gl->sw_fb.pixels.size() != (size_t) gl->w * (size_t) gl->h)
        sw_alloc_backbuf(gl, gl->w, gl->h);
    gl->sw_paint = on;
}
int webgl_is_immediate_sw(const webgl_ctx *gl) { return (gl && gl->sw_paint) ? 1 : 0; }
int webgl_frame_empty(const webgl_ctx *gl)
{
    return (!gl || gl->sw_painter.empty()) ? 1 : 0;
}
void webgl_flush(webgl_ctx *gl)
{
    if(!gl) return;
    sw_flush(gl);
}
int webgl_resize(webgl_ctx *gl, int width, int height)
{
    if(!gl || width < 1 || height < 1) return 0;
    if(width > 4096 || height > 4096)
    {
        std::fprintf(stderr, "[webgl] 画布 %dx%d 超出软件后端上限 4096\n", width, height);
        return 0;
    }
    if(gl->w == width && gl->h == height) return 1;

    if(gl->sw_paint)
    {
        // The software painter's famebuffer belongs entirely to himself: reese without touching PortableGL backbuf.
        // 软件画家 的 framebuffer 完全归自己所有：resize 不碰 PortableGL 的 backbuf。
        sw_flush(gl);
        gl->w = width;
        gl->h = height;
        sw_alloc_backbuf(gl, width, height);
        gl->rgba.clear();
        gl->flip.clear();
        gl->viewport[0] = 0;
        gl->viewport[1] = 0;
        gl->viewport[2] = width;
        gl->viewport[3] = height;
        gl->scissor[0] = 0;
        gl->scissor[1] = 0;
        gl->scissor[2] = width;
        gl->scissor[3] = height;
        webgl_touch(gl);
        return 1;
    }

    make_current(gl);
    if(!pglResizeFramebuffer(width, height)) return 0;

    gl->w = width;
    gl->h = height;
    gl->backbuf = (pix_t *) pglGetBackBuffer();
    gl->sw_painter.release_depth();
    gl->rgba.clear();
    gl->flip.clear();

    gl->viewport[0] = 0;
    gl->viewport[1] = 0;
    gl->viewport[2] = width;
    gl->viewport[3] = height;
    glViewport(0, 0, width, height);

    gl->scissor[0] = 0;
    gl->scissor[1] = 0;
    gl->scissor[2] = width;
    gl->scissor[3] = height;
    glScissor(0, 0, width, height);

    webgl_touch(gl);
    return 1;
}
int webgl_version(const webgl_ctx *gl) { return gl ? gl->version : 0; }

void webgl_touch(webgl_ctx *gl)
{
    if(!gl) return;
    ++gl->version;
    if(gl->owner) canvas_touch(gl->owner);
}

canvas_entry *webgl_owner(webgl_ctx *gl)
{
    return gl ? gl->owner : nullptr;
}

const unsigned char *webgl_pixels(webgl_ctx *gl, int *width, int *height)
{
    if(!gl) return nullptr;
    if(gl->sw_paint)
    {
        if(gl->sw_fb.pixels.size() != (size_t) gl->w * (size_t) gl->h)
            sw_alloc_backbuf(gl, gl->w, gl->h);
        sw_flush(gl);
        size_t need = (size_t) gl->w * (size_t) gl->h * 4;
        if(gl->rgba.size() != need) gl->rgba.resize(need);
        swpaint::Target target = sw_default_target(gl);
        for(size_t i = 0, n = (size_t) gl->w * (size_t) gl->h; i < n; ++i)
        {
            unsigned char r, g, b, a;
            target.unpack(gl->sw_fb.pixels[i], &r, &g, &b, &a);
            gl->rgba[i * 4 + 0] = r;
            gl->rgba[i * 4 + 1] = g;
            gl->rgba[i * 4 + 2] = b;
            gl->rgba[i * 4 + 3] = a;
        }
        if(width) *width = gl->w;
        if(height) *height = gl->h;
        return gl->rgba.data();
    }
    make_current(gl);

    size_t need = (size_t) gl->w * (size_t) gl->h * 4;
    if(gl->rgba.size() != need) gl->rgba.resize(need);
    if(gl->flip.size() != need) gl->flip.resize(need);

    // The image always comes from the default famebuffer; JS may be tied to FBO and read back to restore binding.
    // 画面永远来自默认 framebuffer；JS 可能正绑着 FBO，读回后要恢复绑定。
    GLuint bound = gl->bound_framebuffer_id;
    if(bound) glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glReadPixels(0, 0, gl->w, gl->h, GL_RGBA, GL_UNSIGNED_BYTE, gl->flip.data());
    if(bound) glBindFramebuffer(GL_FRAMEBUFFER, bound);
    for(int y = 0; y < gl->h; ++y)
    {
        const unsigned char *src = gl->flip.data() + (size_t) (gl->h - 1 - y) * (size_t) gl->w * 4;
        unsigned char *dst = gl->rgba.data() + (size_t) y * (size_t) gl->w * 4;
        std::memcpy(dst, src, (size_t) gl->w * 4);
    }
    if(width) *width = gl->w;
    if(height) *height = gl->h;
    return gl->rgba.data();
}

/* ---------------------------------------------------------------- shader/program */
unsigned webgl_create_shader(webgl_ctx *gl, unsigned type)
{
    if(!gl) return 0;
    unsigned id = gl->next_id++;
    shader_obj s;
    s.type = type;
    gl->shaders.emplace(id, s);
    return id;
}

void webgl_delete_shader(webgl_ctx *gl, unsigned shader)
{
    if(!gl) return;
    gl->shaders.erase(shader);
}

int webgl_shader_source(webgl_ctx *gl, unsigned shader, const char *source)
{
    if(!gl) return 0;
    auto it = gl->shaders.find(shader);
    if(it == gl->shaders.end()) return 0;
    it->second.source = source ? source : "";
    return 1;
}

const char *webgl_shader_source_text(webgl_ctx *gl, unsigned shader)
{
    if(!gl) return "";
    auto it = gl->shaders.find(shader);
    return it == gl->shaders.end() ? "" : it->second.source.c_str();
}

const char *webgl_shader_info(webgl_ctx *gl, unsigned shader)
{
    if(!gl) return "";
    auto it = gl->shaders.find(shader);
    return it == gl->shaders.end() ? "" : it->second.info.c_str();
}

int webgl_shader_compiled(webgl_ctx *gl, unsigned shader)
{
    if(!gl) return 0;
    auto it = gl->shaders.find(shader);
    return it == gl->shaders.end() ? 0 : (it->second.compiled ? 1 : 0);
}

unsigned webgl_shader_type(webgl_ctx *gl, unsigned shader)
{
    if(!gl) return 0;
    auto it = gl->shaders.find(shader);
    return it == gl->shaders.end() ? 0 : it->second.type;
}

int webgl_compile_shader(webgl_ctx *gl, unsigned shader)
{
    if(!gl) return 0;
    auto it = gl->shaders.find(shader);
    if(it == gl->shaders.end()) return 0;
    shader_obj &s = it->second;
    std::string clean = strip_preprocessor(strip_comments(s.source));
    bool ok = clean.find("void") != std::string::npos && clean.find("main") != std::string::npos;
    s.compiled = ok;
    s.info = ok ? "PortableGL shim compile ok" : "shader 源码缺少 main()";
    return ok ? 1 : 0;
}

unsigned webgl_create_program(webgl_ctx *gl)
{
    if(!gl) return 0;
    unsigned id = gl->next_id++;
    program_obj p;
    set_mat_identity(&p.uni.mat0);
    set_mat_identity(&p.uni.mat1);
    p.uni.color = make_v4(1.0f, 1.0f, 1.0f, 1.0f);
    gl->programs.emplace(id, p);
    return id;
}

void webgl_delete_program(webgl_ctx *gl, unsigned program)
{
    if(!gl) return;
    auto it = gl->programs.find(program);
    if(it != gl->programs.end())
    {
        if(it->second.gl_id && !gl->sw_paint) glDeleteProgram(it->second.gl_id);
        if(gl->current_program == program) gl->current_program = 0;
        gl->programs.erase(it);
    }
}

int webgl_attach_shader(webgl_ctx *gl, unsigned program, unsigned shader)
{
    if(!gl || !shader) return 0;
    auto p = find_program(gl, program);
    if(!p) return 0;
    auto s = gl->shaders.find(shader);
    if(s == gl->shaders.end()) return 0;
    // The PortableGL GL_VERTEX_SHADER count value is a private order number, not 0x8B31 of WebGL.
    // Shadow type enters from JS and press the value WebGL.
    // PortableGL 的 GL_VERTEX_SHADER 枚举值是私有序号，不是 WebGL 的 0x8B31。
    // shader type 从 JS 进来，按 WebGL 的数值比较。
    if(s->second.type == 0x8B31u) p->vs = shader;
    else if(s->second.type == 0x8B30u) p->fs = shader;
    else return 0;
    return 1;
}

static int compile_link_shim(webgl_ctx *gl, program_obj *p)
{
    if(!p->vs || !p->fs)
    {
        p->info = "program 缺少 vertex 或 fragment shader";
        return 0;
    }
    auto vs_it = gl->shaders.find(p->vs);
    auto fs_it = gl->shaders.find(p->fs);
    if(vs_it == gl->shaders.end() || fs_it == gl->shaders.end() || !vs_it->second.compiled || !fs_it->second.compiled)
    {
        p->info = "shader 未编译成功";
        return 0;
    }

    std::string vsrc = strip_preprocessor(strip_comments(vs_it->second.source));
    std::string fsrc = strip_preprocessor(strip_comments(fs_it->second.source));

    std::vector<attrib_info> attrs  = parse_decls(vsrc, "attribute");
    std::vector<attrib_info> varys  = parse_decls(vsrc, "varying");
    std::vector<uniform_info> unis  = parse_uniform_decls(vsrc + "\n" + fsrc);
    if(attrs.empty())
    {
        p->info = "vertex shader 没有 attribute 声明（shim 不支持纯内置输入）";
        return 0;
    }

    p->attribs = attrs;
    p->uniforms = unis;

    // Uniform offset distribution: matrix 16,vec4 4, other by declared size
    // uniform 偏移分配：矩阵 16，vec4 4，其它按声明大小
    int off = 0;
    for(uniform_info &u : p->uniforms)
    {
        u.offset = off;
        off += u.size;
    }
    if(off > 128)
    {
        p->info = "uniform 数量超出 shim 的 128 个 float";
        return 0;
    }

    // Location Properties: Name Priority, Type vec3/vec4
    // 位置属性：名字优先，类型 vec3/vec4
    int pos = find_attr(attrs, {"position", "vertexposition", "pos"}, "vec4", -1);
    if(pos < 0) pos = find_attr(attrs, {"position", "vertexposition", "pos"}, "vec3", -1);
    if(pos < 0) pos = find_attr(attrs, {"position", "vertexposition", "pos"}, "");
    if(pos < 0)
    {
        p->info = "找不到 vec3/vec4 位置 attribute";
        return 0;
    }
    int color = find_attr(attrs, {"color", "colour"}, "vec4", pos);
    int tex   = find_attr(attrs, {"texcoord", "uv", "texcoord0"}, "vec2", pos);

    p->uni.pos_loc  = attrs[pos].location;
    p->uni.pos_size = attrs[pos].type == "vec4" ? 4 : 3;
    p->uni.color_loc = color >= 0 ? attrs[color].location : -1;
    p->uni.tex_loc   = tex >= 0 ? attrs[tex].location : -1;

    // Parse the gl_Position expression
    // 解析 gl_Position 表达式
    std::string vexpr;
    size_t gp = vsrc.find("gl_Position");
    if(gp != std::string::npos)
    {
        size_t eq = vsrc.find('=', gp);
        size_t semi = eq == std::string::npos ? std::string::npos : vsrc.find(';', eq);
        if(eq != std::string::npos && semi != std::string::npos)
            vexpr = vsrc.substr(eq + 1, semi - eq - 1);
    }
    std::vector<std::string> mat_names;
    for(const uniform_info &u : p->uniforms)
        if(u.type == "mat4" && contains_word(vexpr, u.name)) mat_names.push_back(u.name);
    if(mat_names.size() >= 2)
    {
        auto m0 = std::find_if(p->uniforms.begin(), p->uniforms.end(), [&](const uniform_info &u) { return u.name == mat_names[0]; });
        auto m1 = std::find_if(p->uniforms.begin(), p->uniforms.end(), [&](const uniform_info &u) { return u.name == mat_names[1]; });
        (void) m0; (void) m1;
        p->uni.mat_mode = 2;
    }
    else if(mat_names.size() == 1)
        p->uni.mat_mode = 1;
    else
        p->uni.mat_mode = 0;

    // Varying layout: colour in front, texture in back (mip scan for first two floats)
    // varying 布局：颜色在前、纹理坐标在后（PortableGL 的 mip 扫描看前两个 float）
    std::string fs_expr;
    size_t fc = fsrc.find("gl_FragColor");
    if(fc != std::string::npos)
    {
        size_t eq = fsrc.find('=', fc);
        size_t semi = eq == std::string::npos ? std::string::npos : fsrc.find(';', eq);
        if(eq != std::string::npos && semi != std::string::npos)
            fs_expr = fsrc.substr(eq + 1, semi - eq - 1);
    }

    bool fs_tex = fs_expr.find("texture2D") != std::string::npos;
    bool fs_var_color = false;
    for(const attrib_info &v : varys)
        if(v.type == "vec4" && contains_word(fs_expr, v.name)) { fs_var_color = true; break; }

    // Limited multiple textures: allocate 0.3 slots by sampler2D actually appearing in fragment.
    // All samplers share vTex (common lightmap/detail map combination), without arbitrary GLSL.
    // 有限多纹理：按 fragment 里实际出现的 sampler2D 分配 0..3 槽位。
    // 所有采样器共用 vTex（常见 lightmap/detail map 组合），不做任意 GLSL。
    int sampler_count = 0;
    for(uniform_info &u : p->uniforms)
        if(u.type == "sampler2D" && contains_word(fs_expr, u.name) && sampler_count < 4)
            u.sampler_slot = sampler_count++;
    p->uni.sampler_count = sampler_count;

    p->uni.out_color = (color >= 0) ? 1 : (fs_var_color ? 1 : 0);
    p->uni.out_tex   = fs_tex ? 1 : 0;
    if(fs_tex && tex < 0)
    {
        p->info = "fragment 用了 texture2D，但 vertex shader 没有 vec2 texcoord attribute";
        return 0;
    }
    if(fs_tex && sampler_count == 0)
    {
        p->info = "fragment 用了 texture2D，但没有找到 sampler2D uniform";
        return 0;
    }

    if(fs_tex && fs_var_color)
        p->uni.frag_mode = 3;
    else if(fs_tex)
        p->uni.frag_mode = 2;
    else if(fs_var_color)
        p->uni.frag_mode = 1;
    else
    {
        p->uni.frag_mode = 0;
        if(!parse_vec4_const(fs_expr, &p->uni.color)) p->uni.color = make_v4(1.0f, 1.0f, 1.0f, 1.0f);
    }

    if(p->uni.out_color && color < 0) p->uni.color = make_v4(1.0f, 1.0f, 1.0f, 1.0f);

    if(gl->sw_paint)
    {
        p->gl_id = 0;
        p->linked = true;
        p->info = "软件画家 CPU shim link ok";
        return 1;
    }

    int nout = (p->uni.out_color ? 4 : 0) + (p->uni.out_tex ? 2 : 0);
    std::vector<GLenum> interp((size_t) std::max(1, nout), PGL_SMOOTH);
    GLuint id = pglCreateProgram(webgl_vertex_shader, webgl_fragment_shader, nout, interp.data(), GL_FALSE);
    if(!id)
    {
        p->info = "PortableGL pglCreateProgram 失败";
        return 0;
    }
    p->gl_id = id;
    pglSetProgramUniform(id, &p->uni);
    p->linked = true;
    p->info = "PortableGL shim link ok";
    return 1;
}

/* --- 阶段67：GLSL ES 3.00 -> 现有受限解释器能吃的 GLSL ES 1.00 形状 --- */
static bool ident_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

static bool word_at(const std::string& s, size_t pos, const char* w)
{
    size_t n = std::strlen(w);
    if(pos + n > s.size()) return false;
    if(s.compare(pos, n, w) != 0) return false;
    if(pos > 0 && ident_char(s[pos - 1])) return false;
    if(pos + n < s.size() && ident_char(s[pos + n])) return false;
    return true;
}

static std::string ltrim_copy(const std::string& s)
{
    size_t i = 0;
    while(i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r')) ++i;
    return s.substr(i);
}

static std::string first_word(const std::string& s)
{
    std::string t = ltrim_copy(s);
    size_t i = 0;
    while(i < t.size() && ident_char(t[i])) ++i;
    return t.substr(0, i);
}

static void replace_word(std::string& s, const char* from, const char* to)
{
    size_t n = std::strlen(from);
    for(size_t i = 0; i + n <= s.size();)
    {
        if(word_at(s, i, from))
        {
            s.replace(i, n, to);
            i += std::strlen(to);
        }
        else ++i;
    }
}

static void replace_call(std::string& s, const char* from, const char* to)
{
    size_t n = std::strlen(from);
    for(size_t i = 0; i + n < s.size();)
    {
        if(word_at(s, i, from))
        {
            size_t j = i + n;
            while(j < s.size() && (s[j] == ' ' || s[j] == '\t')) ++j;
            if(j < s.size() && s[j] == '(')
            {
                s.replace(i, n, to);
                i += std::strlen(to);
                continue;
            }
        }
        ++i;
    }
}

static std::string remove_layout_qualifiers(const std::string& s)
{
    std::string out;
    for(size_t i = 0; i < s.size();)
    {
        if(word_at(s, i, "layout"))
        {
            size_t j = i + 6;
            while(j < s.size() && (s[j] == ' ' || s[j] == '\t')) ++j;
            if(j < s.size() && s[j] == '(')
            {
                int depth = 0;
                for(; j < s.size(); ++j)
                {
                    if(s[j] == '(') ++depth;
                    else if(s[j] == ')')
                    {
                        --depth;
                        if(depth == 0) { ++j; break; }
                    }
                }
                while(j < s.size() && (s[j] == ' ' || s[j] == '\t')) ++j;
                i = j;
                continue;
            }
        }
        out.push_back(s[i++]);
    }
    return out;
}

static std::string strip_prefix_qualifiers(const std::string& s)
{
    std::string t = s;
    for(;;)
    {
        size_t i = 0;
        while(i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\r')) ++i;
        bool found = false;
        for(const char* q : {"flat", "smooth", "centroid", "noperspective", "invariant"})
        {
            if(word_at(t, i, q))
            {
                size_t j = i + std::strlen(q);
                if(j < t.size() && (t[j] == ' ' || t[j] == '\t'))
                {
                    while(j < t.size() && (t[j] == ' ' || t[j] == '\t')) ++j;
                    t = t.substr(0, i) + t.substr(j);
                    found = true;
                    break;
                }
            }
        }
        if(!found) break;
    }
    return t;
}

static std::string last_word_before_semicolon(const std::string& s)
{
    size_t semi = s.find(';');
    if(semi == std::string::npos) semi = s.size();
    size_t end = semi;
    while(end > 0 && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r')) --end;
    size_t begin = end;
    while(begin > 0 && ident_char(s[begin - 1])) --begin;
    return s.substr(begin, end - begin);
}

static std::string normalize_glsl3(const std::string& src, bool vertex)
{
    std::vector<std::string> frag_out;
    std::string out;
    size_t pos = 0;
    while(pos <= src.size())
    {
        size_t nl = src.find('\n', pos);
        std::string line = src.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = (nl == std::string::npos) ? src.size() + 1 : nl + 1;

        std::string t = strip_prefix_qualifiers(remove_layout_qualifiers(line));
        std::string trimmed = ltrim_copy(t);
        if(trimmed.rfind("#", 0) == 0) continue;
        std::string w = first_word(trimmed);
        if(w == "precision") continue;
        if(w == "invariant" && trimmed.find(';') != std::string::npos) continue;

        if(w == "out")
        {
            if(vertex)
            {
                replace_word(t, "out", "varying");
                out += t;
            }
            else
            {
                std::string name = last_word_before_semicolon(trimmed);
                if(!name.empty()) frag_out.push_back(name);
            }
            out += "\n";
            continue;
        }
        if(w == "in")
        {
            replace_word(t, "in", vertex ? "attribute" : "varying");
            out += t;
        }
        else
        {
            out += t;
        }
        if(nl != std::string::npos) out += "\n";
    }

    for(const std::string& name : frag_out)
        replace_word(out, name.c_str(), "gl_FragColor");
    replace_call(out, "textureLod", "texture2D");
    replace_call(out, "textureGrad", "texture2D");
    replace_call(out, "texture", "texture2D");
    return out;
}

static int compile_link_glsl(webgl_ctx *gl, program_obj *p)
{
    if(!p->vs || !p->fs)
    {
        p->info = "program 缺少 vertex 或 fragment shader";
        return 0;
    }
    auto vs_it = gl->shaders.find(p->vs);
    auto fs_it = gl->shaders.find(p->fs);
    if(vs_it == gl->shaders.end() || fs_it == gl->shaders.end() ||
       !vs_it->second.compiled || !fs_it->second.compiled)
    {
        p->info = "shader 未编译成功";
        return 0;
    }

    std::string vsrc = strip_comments(vs_it->second.source);
    std::string fsrc = strip_comments(fs_it->second.source);
    if(gl->webgl2)
    {
        vsrc = normalize_glsl3(vsrc, true);
        fsrc = normalize_glsl3(fsrc, false);
    }
    vsrc = strip_preprocessor(vsrc);
    fsrc = strip_preprocessor(fsrc);

    std::vector<attrib_info> attrs = parse_decls(vsrc, "attribute");
    std::vector<uniform_info> unis = parse_uniform_decls(vsrc + "\n" + fsrc);
    p->attribs = attrs;
    p->uniforms = unis;

    int off = 0;
    for(uniform_info &u : p->uniforms)
    {
        u.offset = off;
        off += u.size;
    }
    if(off > 128)
    {
        p->info = "uniform 数量超出解释器的 128 个 float";
        return 0;
    }

    std::vector<mini_ele::GlslAttrDesc> ad;
    for(const attrib_info &a : p->attribs)
    {
        mini_ele::GlslAttrDesc d;
        d.name = a.name;
        d.type = a.type;
        d.location = a.location;
        ad.push_back(d);
    }
    std::vector<mini_ele::GlslUniformDesc> ud;
    for(const uniform_info &u : p->uniforms)
    {
        mini_ele::GlslUniformDesc d;
        d.name = u.name;
        d.type = u.type;
        d.offset = u.offset;
        d.size = u.size;
        ud.push_back(d);
    }

    std::vector<mini_ele::GlslVaryingDesc> varyings;
    std::string info;
    mini_ele::GlslProgram *g = mini_ele::glsl_compile(vsrc, fsrc, ad, ud, &varyings, &info);
    if(!g)
    {
        p->info = info.empty() ? "GLSL 解释器 link 失败" : info;
        return 0;
    }

    p->glsl_program = std::shared_ptr<mini_ele::GlslProgram>(g, mini_ele::glsl_free);
    p->uni.glsl = g;
    p->uni.glsl_ctx = gl;
    if(gl->sw_paint)
    {
        p->gl_id = 0;
        p->linked = true;
        p->info = "软件画家 CPU GLSL link ok";
        return 1;
    }

    int nout = std::max(1, mini_ele::glsl_varying_floats(g));
    std::vector<GLenum> interp((size_t) nout, PGL_SMOOTH);
    GLuint id = pglCreateProgram(webgl_vertex_shader, webgl_fragment_shader, nout, interp.data(),
                                 mini_ele::glsl_uses_discard(g) ? GL_TRUE : GL_FALSE);
    if(!id)
    {
        mini_ele::glsl_free(g);
        p->info = "PortableGL pglCreateProgram 失败";
        return 0;
    }

    p->uni.glsl = g;
    p->uni.glsl_ctx = gl;
    p->gl_id = id;
    pglSetProgramUniform(id, &p->uni);
    p->linked = true;
    p->info = "GLSL 解释器 link ok";
    return 1;
}

int webgl_link_program(webgl_ctx *gl, unsigned program)
{
    if(!gl) return 0;
    program_obj *p = uniform_program(gl, program);
    if(!p) return 0;
    p->uni.glsl = nullptr;
    p->uni.glsl_ctx = nullptr;
    p->glsl_program.reset();
    int ok = compile_link_glsl(gl, p);
    if(!ok)
    {
        // The shape the interpreter does not follow back to the original fixed shim.
        // 解释器不接的形状回退到原来的固定 shim。
        ok = compile_link_shim(gl, p);
    }
    p->linked = ok != 0;
    return ok;
}

const char *webgl_program_info(webgl_ctx *gl, unsigned program)
{
    program_obj *p = uniform_program(gl, program);
    return p ? p->info.c_str() : "";
}

int webgl_program_linked(webgl_ctx *gl, unsigned program)
{
    program_obj *p = uniform_program(gl, program);
    return p && p->linked ? 1 : 0;
}

int webgl_program_active_attribs(webgl_ctx *gl, unsigned program)
{
    program_obj *p = uniform_program(gl, program);
    return p ? (int) p->attribs.size() : 0;
}

int webgl_program_active_uniforms(webgl_ctx *gl, unsigned program)
{
    program_obj *p = uniform_program(gl, program);
    return p ? (int) p->uniforms.size() : 0;
}

int webgl_program_shader(webgl_ctx *gl, unsigned program, int fragment)
{
    program_obj *p = uniform_program(gl, program);
    if(!p) return 0;
    return (int) (fragment ? p->fs : p->vs);
}

// Turns the type string of the GLSL type recorded by shim into the type count of WebGL.
// 把 shim 记录的 GLSL 类型字符串翻成 WebGL 的 type 枚举。
static unsigned webgl_type_enum(const std::string &t)
{
    if(t == "float") return 0x1406;
    if(t == "vec2") return 0x8B50;
    if(t == "vec3") return 0x8B51;
    if(t == "vec4") return 0x8B52;
    if(t == "mat2") return 0x8B5A;
    if(t == "mat3") return 0x8B5B;
    if(t == "mat4") return 0x8B5C;
    if(t == "int") return 0x1404;
    if(t == "bool") return 0x8B56;
    return 0x1406;
}

int webgl_get_active_attrib(webgl_ctx *gl, unsigned program, int index,
                            const char **name, unsigned *type)
{
    program_obj *p = uniform_program(gl, program);
    if(!p || index < 0 || index >= (int) p->attribs.size()) return 0;
    const attrib_info &a = p->attribs[(size_t) index];
    if(name) *name = a.name.c_str();
    if(type) *type = webgl_type_enum(a.type);
    return 1;
}

int webgl_get_active_uniform(webgl_ctx *gl, unsigned program, int index,
                             const char **name, unsigned *type, int *size_out)
{
    program_obj *p = uniform_program(gl, program);
    if(!p || index < 0 || index >= (int) p->uniforms.size()) return 0;
    const uniform_info &u = p->uniforms[(size_t) index];
    if(name) *name = u.name.c_str();
    if(type) *type = webgl_type_enum(u.type);
    if(size_out) *size_out = 1;
    return 1;
}

int webgl_get_parameter_array(webgl_ctx *gl, unsigned pname, float *out, int max)
{
    if(!gl || !out || max <= 0) return 0;
    switch(pname)
    {
        case 0x0BA2: /* VIEWPORT */
            if(max < 4) return 0;
            out[0] = (float) gl->viewport[0];
            out[1] = (float) gl->viewport[1];
            out[2] = (float) gl->viewport[2];
            out[3] = (float) gl->viewport[3];
            return 4;
        case 0x0C10: /* SCISSOR_BOX */
            if(max < 4) return 0;
            out[0] = (float) gl->scissor[0];
            out[1] = (float) gl->scissor[1];
            out[2] = (float) gl->scissor[2];
            out[3] = (float) gl->scissor[3];
            return 4;
        case 0x0D3A: /* MAX_VIEWPORT_DIMS */
            if(max < 2) return 0;
            out[0] = (float) gl->max_texture_size;
            out[1] = (float) gl->max_texture_size;
            return 2;
        case 0x0C22: /* COLOR_CLEAR_VALUE */
            if(max < 4) return 0;
            for(int i = 0; i < 4; ++i) out[i] = gl->clear_color[i];
            return 4;
        case 0x0C23: /* COLOR_WRITEMASK */
            if(max < 4) return 0;
            for(int i = 0; i < 4; ++i) out[i] = (float) gl->color_mask[i];
            return 4;
        case 0x0B73: /* DEPTH_CLEAR_VALUE */
            out[0] = gl->clear_depth;
            return 1;
        case 0x0B70: /* DEPTH_RANGE */
            if(max < 2) return 0;
            out[0] = gl->depth_range[0];
            out[1] = gl->depth_range[1];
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

int webgl_use_program(webgl_ctx *gl, unsigned program)
{
    if(!gl) return 0;
    if(!gl->sw_paint) make_current(gl);
    if(!program)
    {
        if(!gl->sw_paint) glUseProgram(0);
        gl->current_program = 0;
        return 1;
    }
    program_obj *p = uniform_program(gl, program);
    if(!p || !p->linked) return 0;
    if(gl->sw_paint)
    {
        gl->current_program = program;
        return 1;
    }
    glUseProgram(p->gl_id);
    pglSetProgramUniform(p->gl_id, &p->uni);
    gl->current_program = program;
    return 1;
}

int webgl_get_attrib_location(webgl_ctx *gl, unsigned program, const char *name)
{
    program_obj *p = uniform_program(gl, program);
    if(!p || !name) return -1;
    for(const attrib_info &a : p->attribs)
        if(a.name == name) return a.location;
    return -1;
}

int webgl_get_uniform_location(webgl_ctx *gl, unsigned program, const char *name)
{
    program_obj *p = uniform_program(gl, program);
    if(!p || !name) return -1;
    for(const uniform_info &u : p->uniforms)
        if(u.name == name) return u.offset;
    return -1;
}

/* ---------------------------------------------------------------- buffer/texture */
unsigned webgl_create_buffer(webgl_ctx *gl)
{
    if(!gl) return 0;
    if(gl->sw_paint)
    {
        unsigned key = gl->next_id++;
        gl->buffers.emplace(key, buffer_obj{});
        return key;
    }
    make_current(gl);
    GLuint id = 0;
    glGenBuffers(1, &id);
    if(!id) return 0;
    unsigned key = gl->next_id++;
    gl->buffers.emplace(key, buffer_obj{id});
    return key;
}

void webgl_delete_buffer(webgl_ctx *gl, unsigned buffer)
{
    if(!gl) return;
    auto it = gl->buffers.find(buffer);
    if(it == gl->buffers.end()) return;
    if(!gl->sw_paint)
    {
        make_current(gl);
        glDeleteBuffers(1, &it->second.gl_id);
    }
    if(gl->bound_array_buffer == buffer) gl->bound_array_buffer = 0;
    if(gl->bound_element_buffer == buffer) gl->bound_element_buffer = 0;
    if(gl->sw_paint)
    {
        auto clear_vao = [buffer](sw_vao_state &v) {
            if(v.element_buffer == buffer) v.element_buffer = 0;
            for(auto &kv : v.attribs)
                if(kv.second.buffer == buffer) kv.second.has_pointer = false;
        };
        clear_vao(gl->sw_default_vao);
        for(auto &kv : gl->sw_vaos) clear_vao(kv.second);
    }
    gl->buffers.erase(it);
}

void webgl_bind_buffer(webgl_ctx *gl, unsigned target, unsigned buffer)
{
    if(!gl) return;
    if(gl->sw_paint)
    {
        if(target == 0x8892u) gl->bound_array_buffer = buffer;   /* ARRAY_BUFFER */
        else if(target == 0x8893u)                                /* ELEMENT_ARRAY_BUFFER */
        {
            sw_current_vao(gl).element_buffer = buffer;
            gl->bound_element_buffer = buffer;
        }
        return;
    }
    make_current(gl);
    GLuint id = 0;
    auto it = gl->buffers.find(buffer);
    if(it != gl->buffers.end()) id = it->second.gl_id;
    GLenum t = pgl_target(target);
    if(t == GL_ARRAY_BUFFER) gl->bound_array_buffer = buffer;
    if(t == GL_ELEMENT_ARRAY_BUFFER) gl->bound_element_buffer = buffer;
    glBindBuffer(t, id);
}

void webgl_buffer_data(webgl_ctx *gl, unsigned target, const void *data, size_t bytes, unsigned usage)
{
    if(!gl) return;
    unsigned key = (target == 0x8893u) ? gl->bound_element_buffer : gl->bound_array_buffer;
    if(!gl->sw_paint)
    {
        make_current(gl);
        glBufferData(pgl_target(target), (GLsizeiptr) bytes, data, pgl_usage(usage));
    }
    auto it = gl->buffers.find(key);
    if(it != gl->buffers.end())
    {
        it->second.data.resize(bytes);
        if(data && bytes) std::memcpy(it->second.data.data(), data, bytes);
    }
}

void webgl_buffer_sub_data(webgl_ctx *gl, unsigned target, size_t offset, const void *data, size_t bytes)
{
    if(!gl) return;
    unsigned key = (target == 0x8893u) ? gl->bound_element_buffer : gl->bound_array_buffer;
    if(!gl->sw_paint)
    {
        make_current(gl);
        glBufferSubData(pgl_target(target), (GLintptr) offset, (GLsizeiptr) bytes, data);
    }
    auto it = gl->buffers.find(key);
    if(it != gl->buffers.end() && data && bytes)
    {
        if(it->second.data.size() < offset + bytes) it->second.data.resize(offset + bytes);
        std::memcpy(it->second.data.data() + offset, data, bytes);
    }
}

/* ---------------------------------------------------------------- texture CPU model */
static size_t sw_texture_bpp(unsigned format, unsigned type)
{
    size_t components = 0;
    if(format == 0x1908u) components = 4;      /* RGBA */
    else if(format == 0x1907u) components = 3; /* RGB */
    else if(format == 0x190Au) components = 2; /* LUMINANCE_ALPHA */
    // Luminance and alpha pixel formats
    // 亮度与 alpha 像素格式
    else if(format == 0x1909u || format == 0x1906u) components = 1;
    if(!components) return 0;
    if(type == 0x1401u) return components;       /* UNSIGNED_BYTE */
    if(type == 0x1403u) return components * 2;   /* UNSIGNED_SHORT */
    if(type == 0x1405u) return components * 4;   /* UNSIGNED_INT */
    if(type == 0x1406u) return components * 4;   /* FLOAT */
    return 0;
}

static texture_obj *sw_bound_texture(webgl_ctx *gl)
{
    if(!gl) return nullptr;
    auto it = gl->textures.find(gl->bound_texture_keys[gl->active_unit]);
    return it == gl->textures.end() ? nullptr : &it->second;
}

static void sw_texture_store2d(webgl_ctx *gl, unsigned target, int level, int w, int h,
                                 unsigned format, unsigned type, const void *data)
{
    if(!gl || level < 0 || w <= 0 || h <= 0) return;
    // Accept TEXTURE_2D with TEXTURE_CUBE_MAP six sides. The software painter doesn't have a real cube sampler,
    // Keep the last upload side as 2D fallback, at least to make the skybox visible instead of the whole blank.
    // 接受 TEXTURE_2D 与 TEXTURE_CUBE_MAP 的六个面。软件画家 没有真正的 cube 采样器，
    // 先保留最后上传的一面作为 2D fallback，至少让 skybox 可见而不是整块空白。
    if(!(target == 0x0DE1u || (target >= 0x8515u && target <= 0x851Au))) return;
    texture_obj *t = sw_bound_texture(gl);
    if(!t) return;
    size_t bpp = sw_texture_bpp(format, type);
    if(!bpp) return;
    texture_level lv;
    lv.width = w;
    lv.height = h;
    lv.format = format;
    lv.type = type;
    lv.data.assign((size_t) w * (size_t) h * bpp, 0);
    if(data) std::memcpy(lv.data.data(), data, lv.data.size());
    t->levels[level] = std::move(lv);
    if(level == 0)
    {
        t->width = w;
        t->height = h;
        t->format = format;
        t->type = type;
    }
}

static void sw_texture_sub2d(webgl_ctx *gl, unsigned target, int level, int x, int y,
                               int w, int h, unsigned format, unsigned type, const void *data)
{
    if(!gl || target != 0x0DE1u || !data || level < 0 || w <= 0 || h <= 0 || x < 0 || y < 0) return;
    texture_obj *t = sw_bound_texture(gl);
    if(!t) return;
    auto it = t->levels.find(level);
    if(it == t->levels.end()) return;
    texture_level &lv = it->second;
    size_t bpp = sw_texture_bpp(format, type);
    if(!bpp || bpp != sw_texture_bpp(lv.format, lv.type)) return;
    if(x + w > lv.width || y + h > lv.height) return;
    size_t src_row = (size_t) w * bpp;
    for(int row = 0; row < h; ++row)
    {
        const unsigned char *src = (const unsigned char *) data + (size_t) row * src_row;
        unsigned char *dst = lv.data.data() + ((size_t) (y + row) * lv.width + (size_t) x) * bpp;
        std::memcpy(dst, src, src_row);
    }
}

unsigned webgl_create_texture(webgl_ctx *gl)
{
    if(!gl) return 0;
    if(gl->sw_paint)
    {
        unsigned key = gl->next_id++;
        gl->textures.emplace(key, texture_obj{});
        return key;
    }
    make_current(gl);
    GLuint id = 0;
    glGenTextures(1, &id);
    if(!id) return 0;
    unsigned key = gl->next_id++;
    gl->textures.emplace(key, texture_obj{id, 0, 0, 0x1908u, 0x1401u});
    return key;
}

void webgl_delete_texture(webgl_ctx *gl, unsigned texture)
{
    if(!gl) return;
    auto it = gl->textures.find(texture);
    if(it == gl->textures.end()) return;
    if(!gl->sw_paint)
    {
        make_current(gl);
        glDeleteTextures(1, &it->second.gl_id);
    }
    for(int i = 0; i < 8; ++i)
        if(gl->bound_texture_keys[i] == texture)
        {
            gl->bound_texture_keys[i] = 0;
            gl->bound_textures[i] = 0;
        }
    if(gl->sw_paint)
    {
        for(auto &kv : gl->framebuffers)
        {
            if(kv.second.texture_key == texture)
            {
                kv.second.texture_key = 0;
                kv.second.zfb.pixels.clear();
                kv.second.width = kv.second.height = 0;
            }
            if(kv.second.depth_texture_key == texture) kv.second.depth_texture_key = 0;
        }
    }
    gl->textures.erase(it);
}

void webgl_bind_texture(webgl_ctx *gl, unsigned target, unsigned texture)
{
    if(!gl) return;
    if(gl->sw_paint)
    {
        // TEXTURE_2D / TEXTURE_CUBE_MAP
        // 毒性 2D / 毒性  CUBE  地图
        if(target == 0x0DE1u || target == 0x8513u)
        {
            gl->bound_textures[gl->active_unit] = texture;
            gl->bound_texture_keys[gl->active_unit] = texture;
        }
        return;
    }
    make_current(gl);
    GLuint id = 0;
    auto it = gl->textures.find(texture);
    if(it != gl->textures.end()) id = it->second.gl_id;
    GLenum t = pgl_target(target);
    glBindTexture(t, id);
    if(t == GL_TEXTURE_2D)
    {
        // Texture subscript for PortableGL
        // PortableGL 的纹理下标
        gl->bound_textures[gl->active_unit] = id;
        // Key of the JS-side object
        // JS 侧对象键
        gl->bound_texture_keys[gl->active_unit] = texture;
    }
}

void webgl_active_texture(webgl_ctx *gl, unsigned unit)
{
    if(!gl) return;
    int idx = (int) unit - 0x84C0;
    if(idx < 0 || idx >= 8) idx = 0;
    gl->active_unit = idx;
    if(gl->sw_paint) return;
    make_current(gl);
    glActiveTexture(pgl_texture_unit(unit));
}

/* ---------------------------------------------------------------- framebuffer */
// FBO The colour attachment is held by CPU pixels under the software painter. For follow-up tex Image2D /sampling at least
// Approximate result, write FBO pixels back into RGBA8 texture 0 before untie/delete.
// FBO 的颜色附件在 软件画家 下由 CPU 像素持有。为了让后续 texImage2D/采样至少拿到
// 近似结果，解绑/删除前把 FBO 像素回写成 RGBA8 纹理 level 0。
static void sw_fbo_sync_texture(webgl_ctx *gl, framebuffer_obj *fb)
{
    if(!gl || !fb || fb->texture_key == 0) return;
    auto tit = gl->textures.find(fb->texture_key);
    if(tit == gl->textures.end()) return;
    texture_obj &tex = tit->second;
    if(fb->zfb.width <= 0 || fb->zfb.height <= 0) return;
    int w = fb->zfb.width;
    int h = fb->zfb.height;
    texture_level &lv = tex.levels[0];
    lv.width = w;
    lv.height = h;
    lv.format = 0x1908u;
    lv.type = 0x1401u;
    lv.data.resize((size_t) w * (size_t) h * 4);
    swpaint::Target target = sw_default_target(gl);
    target.width = w;
    target.height = h;
    target.pixels = fb->zfb.pixels.data();
    for(size_t i = 0, n = (size_t) w * (size_t) h; i < n; ++i)
    {
        unsigned char r, g, b, a;
        target.unpack(fb->zfb.pixels[i], &r, &g, &b, &a);
        lv.data[i * 4 + 0] = r;
        lv.data[i * 4 + 1] = g;
        lv.data[i * 4 + 2] = b;
        lv.data[i * 4 + 3] = a;
    }
    tex.width = w;
    tex.height = h;
}

unsigned webgl_create_framebuffer(webgl_ctx *gl)
{
    if(!gl) return 0;
    if(gl->sw_paint)
    {
        unsigned key = gl->next_id++;
        gl->framebuffers.emplace(key, framebuffer_obj{});
        return key;
    }
    make_current(gl);
    GLuint id = 0;
    glGenFramebuffers(1, &id);
    if(!id) return 0;
    unsigned key = gl->next_id++;
    gl->framebuffers.emplace(key, framebuffer_obj{id});
    return key;
}

void webgl_delete_framebuffer(webgl_ctx *gl, unsigned framebuffer)
{
    if(!gl) return;
    auto it = gl->framebuffers.find(framebuffer);
    if(it == gl->framebuffers.end()) return;
    if(gl->sw_paint)
    {
        if(gl->bound_framebuffer == framebuffer)
        {
            sw_flush(gl);
            sw_fbo_sync_texture(gl, &it->second);
            gl->bound_framebuffer = 0;
            gl->bound_framebuffer_id = 0;
            gl->sw_painter.release_depth();
        }
    }
    else
    {
        make_current(gl);
        glDeleteFramebuffers(1, &it->second.gl_id);
        if(gl->bound_framebuffer == framebuffer)
        {
            gl->bound_framebuffer = 0;
            gl->bound_framebuffer_id = 0;
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }
    }
    gl->framebuffers.erase(it);
}

void webgl_bind_framebuffer(webgl_ctx *gl, unsigned target, unsigned framebuffer)
{
    if(!gl) return;
    if(gl->sw_paint)
    {
        // Toggle target before dropping the command on the previous target, avoiding a triangle to new FBO.
        // 切换目标前先把上一目标上的命令落盘，避免三角形画到新 FBO。
        sw_flush(gl);
        framebuffer_obj *old = sw_bound_framebuffer(gl);
        if(old) sw_fbo_sync_texture(gl, old);
        gl->bound_framebuffer = framebuffer;
        gl->bound_framebuffer_id = 0;
        framebuffer_obj *fb = sw_bound_framebuffer(gl);
        if(fb && fb->width > 0 && fb->height > 0 &&
           fb->zfb.pixels.size() != (size_t) fb->width * (size_t) fb->height)
            fb->zfb.resize(fb->width, fb->height);
        gl->sw_painter.release_depth();
        return;
    }
    make_current(gl);
    GLuint id = 0;
    if(framebuffer)
    {
        auto it = gl->framebuffers.find(framebuffer);
        if(it != gl->framebuffers.end()) id = it->second.gl_id;
    }
    gl->bound_framebuffer = framebuffer;
    gl->bound_framebuffer_id = id;
    glBindFramebuffer(pgl_target(target), id);
}

int webgl_framebuffer_texture2d(webgl_ctx *gl, unsigned target, unsigned attachment, unsigned textarget,
                                unsigned texture, int level)
{
    if(!gl) return 0;
    auto it = gl->textures.find(texture);
    if(gl->sw_paint)
    {
        // Color and depth attachments
        // 颜色与深度附件
        if(attachment != 0x8CE0u && attachment != 0x8D00u) return 0;
        framebuffer_obj *fb = sw_bound_framebuffer(gl);
        if(!fb) return 0;
        int w = 0, h = 0;
        if(it != gl->textures.end())
        {
            auto lit = it->second.levels.find(level);
            if(lit != it->second.levels.end())
            {
                w = lit->second.width;
                h = lit->second.height;
            }
            if(w <= 0) w = it->second.width;
            if(h <= 0) h = it->second.height;
        }
        if(attachment == 0x8D00u)
        {
            fb->depth_texture_key = texture;
        }
        else
        {
            fb->texture_key = texture;
            fb->width = w;
            fb->height = h;
            if(w > 0 && h > 0)
            {
                if(gl->bound_framebuffer && sw_bound_framebuffer(gl) == fb) sw_flush(gl);
                fb->zfb.resize(w, h);
            }
        }
        return 1;
    }
    GLuint tex_id = it == gl->textures.end() ? 0 : it->second.gl_id;
    GLenum att = GL_COLOR_ATTACHMENT0;
    if(attachment == 0x8D00u) att = GL_DEPTH_ATTACHMENT;
    else if(attachment != 0x8CE0u) return 0;
    make_current(gl);
    glFramebufferTexture2D(pgl_target(target), att, pgl_target(textarget), tex_id, level);
    if(gl->bound_framebuffer)
    {
        auto f = gl->framebuffers.find(gl->bound_framebuffer);
        if(f != gl->framebuffers.end())
        {
            f->second.texture_key = texture;
            if(it != gl->textures.end())
            {
                f->second.width = it->second.width;
                f->second.height = it->second.height;
            }
        }
    }
    return 1;
}

unsigned webgl_check_framebuffer_status(webgl_ctx *gl, unsigned target)
{
    if(!gl) return 0x8CD6u;
    if(gl->sw_paint)
    {
        framebuffer_obj *fb = sw_bound_framebuffer(gl);
        // Default famebuffer always complete
        // 默认 framebuffer 永远完整
        if(!fb) return 0x8CD5u;
        if(fb->width > 0 && fb->height > 0 &&
           (fb->texture_key || fb->renderbuffer_key || fb->depth_texture_key || fb->depth_renderbuffer_key))
            return 0x8CD5u;
        return 0x8CD6u;
    }
    make_current(gl);
    return glCheckFramebufferStatus(pgl_target(target)) == GL_FRAMEBUFFER_COMPLETE ? 0x8CD5u : 0x8CD6u;
}

void webgl_enable_vertex_attrib(webgl_ctx *gl, unsigned index, int enabled)
{
    if(!gl) return;
    sw_current_vao(gl).enabled[index] = enabled != 0;
    if(gl->sw_paint) return;
    make_current(gl);
    if(enabled) glEnableVertexAttribArray(index);
    else glDisableVertexAttribArray(index);
}

void webgl_vertex_attrib_pointer(webgl_ctx *gl, unsigned index, int size, unsigned type, int normalized,
                                 int stride, size_t offset)
{
    if(!gl) return;
    sw_attrib_binding b;
    b.buffer = gl->bound_array_buffer;
    b.size = size;
    b.type = type;
    b.stride = stride;
    b.offset = offset;
    b.normalized = normalized != 0;
    b.has_pointer = true;
    sw_current_vao(gl).attribs[index] = b;

    if(gl->sw_paint) return;
    make_current(gl);
    glVertexAttribPointer(index, size, pgl_type(type), normalized ? GL_TRUE : GL_FALSE, stride,
                          (const void *) (uintptr_t) offset);
}

void webgl_uniform_matrix4(webgl_ctx *gl, unsigned program, int location, int transpose, const float *v)
{    (void) transpose;
    program_obj *p = uniform_program(gl, program);
    size_t off = 0;
    if(!v || !uniform_offset(p, location, 16, &off)) return;
    std::memcpy(p->uni.data + off, v, 16 * sizeof(float));
    // The matrix is actually read by the shim: by the order in which gl_Position expressions appear,
    // Fill in the first two mat4 unit in mat0/mat1.
    // 矩阵 uniform 的实际读取由 shim 决定：按 gl_Position 表达式里出现的顺序，
    // 把前两个 mat4 uniform 填进 mat0/mat1。
    std::vector<std::string> names;
    for(const uniform_info &u : p->uniforms)
        if(u.type == "mat4") names.push_back(u.name);
    for(size_t i = 0; i < names.size() && i < 2; ++i)
    {
        const uniform_info *ui = nullptr;
        for(const uniform_info &u : p->uniforms)
            if(u.name == names[i]) { ui = &u; break; }
        if(!ui) continue;
        if(ui->offset == location)
        {
            pgl_mat4 *dst = (i == 0 ? &p->uni.mat0 : &p->uni.mat1);
            std::memcpy(dst, v, 16 * sizeof(float));
        }
    }
}

void webgl_uniform_matrix3(webgl_ctx *gl, unsigned program, int location, int transpose, const float *v)
{
    (void) transpose;
    program_obj *p = uniform_program(gl, program);
    size_t off = 0;
    if(!v || !uniform_offset(p, location, 9, &off)) return;
    std::memcpy(p->uni.data + off, v, 9 * sizeof(float));
}

void webgl_uniform_matrix2(webgl_ctx *gl, unsigned program, int location, int transpose, const float *v)
{
    (void) transpose;
    program_obj *p = uniform_program(gl, program);
    size_t off = 0;
    if(!v || !uniform_offset(p, location, 4, &off)) return;
    std::memcpy(p->uni.data + off, v, 4 * sizeof(float));
}

void webgl_uniform4(webgl_ctx *gl, unsigned program, int location, const float *v)
{
    program_obj *p = uniform_program(gl, program);
    size_t off = 0;
    if(!v || !uniform_offset(p, location, 4, &off)) return;
    std::memcpy(p->uni.data + off, v, 4 * sizeof(float));
}

void webgl_uniform3(webgl_ctx *gl, unsigned program, int location, const float *v)
{
    program_obj *p = uniform_program(gl, program);
    size_t off = 0;
    if(!v || !uniform_offset(p, location, 3, &off)) return;
    std::memcpy(p->uni.data + off, v, 3 * sizeof(float));
}

void webgl_uniform2(webgl_ctx *gl, unsigned program, int location, const float *v)
{
    program_obj *p = uniform_program(gl, program);
    size_t off = 0;
    if(!v || !uniform_offset(p, location, 2, &off)) return;
    std::memcpy(p->uni.data + off, v, 2 * sizeof(float));
}

void webgl_uniform1f(webgl_ctx *gl, unsigned program, int location, float v)
{
    program_obj *p = uniform_program(gl, program);
    size_t off = 0;
    if(!uniform_offset(p, location, 1, &off)) return;
    p->uni.data[off] = v;
}

void webgl_uniform1i(webgl_ctx *gl, unsigned program, int location, int v)
{
    program_obj *p = uniform_program(gl, program);
    size_t off = 0;
    if(!uniform_offset(p, location, 1, &off)) return;
    p->uni.data[off] = (float) v;
    for(const uniform_info &u : p->uniforms)
    {
        if(u.offset == location && u.sampler_slot >= 0)
        {
            if(v >= 0 && v < 8) p->uni.sampler_units[u.sampler_slot] = v;
            return;
        }
    }
    if(v >= 0 && v < 8) p->uni.tex_unit = v;
}

void webgl_uniform1fv(webgl_ctx *gl, unsigned program, int location, const float *v, int count)
{
    program_obj *p = uniform_program(gl, program);
    size_t off = 0;
    if(!v || count <= 0 || !uniform_offset(p, location, count, &off)) return;
    std::memcpy(p->uni.data + off, v, (size_t) count * sizeof(float));
}

void webgl_uniform1iv(webgl_ctx *gl, unsigned program, int location, const int *v, int count)
{
    program_obj *p = uniform_program(gl, program);
    size_t off = 0;
    if(!v || count <= 0 || !uniform_offset(p, location, count, &off)) return;
    for(int i = 0; i < count; i++) p->uni.data[off + (size_t) i] = (float) v[i];
}

/* ---------------------------------------------------------------- draw */
static void bind_sampler_textures(webgl_ctx *gl, program_obj *p)
{
    if(!gl || !p || p->uni.frag_mode < 2) return;
    for(int i = 0; i < p->uni.sampler_count && i < 4; ++i)
    {
        int unit = p->uni.sampler_units[i];
        p->uni.sampler_tex[i] = (unit >= 0 && unit < 8) ? gl->bound_textures[unit] : 0;
    }
    if(p->uni.sampler_count > 0) p->uni.tex_name = p->uni.sampler_tex[0];
}

// Software painters
// Stage 68: C to achieve a Zdog-like painter backend.
// Do not pretend to be complete WebGL : Only triangles/bands/ fanes, MVP count with CPU, sorted and smoothed by z.
// Purpose: To make simple WebGL pages/low-mode demo"like that"when there is no real semantics.
// Unequivocal: Any GLSL, texture sampling, FBO / MRT, shadow graphs, mask, real depth buffer.
// ---------------------------------------------------------------- 软件画家
// 阶段68：用 C 实现一个“Zdog 思路”的近似画家后端。
// 不假装完整 WebGL：只接三角形/条带/扇，MVP 用 CPU 算，按 z 排序后平涂。
// 目的：让简单 WebGL 页面/低模 demo 在没有真实 GPU 语义时也能“像那么回事”。
// 明确不做：任意 GLSL、纹理采样、FBO/MRT、阴影贴图、蒙皮、真实深度缓冲。
static std::string sw_lower(const std::string& s)
{
    std::string r = s;
    for(char& c : r) c = (char) std::tolower((unsigned char) c);
    return r;
}

static bool sw_name_is(const std::string& name, const char *wanted)
{
    return sw_lower(name) == wanted;
}

static bool sw_name_has(const std::string& name, const char *part)
{
    return sw_lower(name).find(part) != std::string::npos;
}

static int sw_find_pos_attr(const program_obj *p)
{
    int fallback = -1;
    for(const attrib_info& a : p->attribs)
    {
        if(a.type != "vec3" && a.type != "vec4") continue;
        if(fallback < 0) fallback = a.location;
        if(sw_name_is(a.name, "apos") || sw_name_is(a.name, "position") ||
           sw_name_is(a.name, "vertexposition") || sw_name_is(a.name, "pos") ||
           sw_name_is(a.name, "a_position") || sw_name_has(a.name, "position"))
            return a.location;
    }
    return fallback;
}

static int sw_find_named_attr(const program_obj *p, const char *name, const char *type)
{
    for(const attrib_info& a : p->attribs)
    {
        if(a.type != type) continue;
        if(sw_name_is(a.name, name)) return a.location;
    }
    return -1;
}

static int sw_find_normal_attr(const program_obj *p)
{
    for(const attrib_info& a : p->attribs)
    {
        if(a.type != "vec3") continue;
        if(sw_name_is(a.name, "anormal") || sw_name_is(a.name, "normal") ||
           sw_name_is(a.name, "a_normal") || sw_name_is(a.name, "vertexnormal"))
            return a.location;
    }
    return -1;
}

static const uniform_info *sw_find_uniform(const program_obj *p, const char *type,
                                             const char *const *names, int count)
{
    for(const uniform_info& u : p->uniforms)
    {
        if(u.type != type) continue;
        for(int i = 0; i < count; ++i)
            if(sw_name_is(u.name, names[i])) return &u;
    }
    return nullptr;
}

static bool sw_read_attrib(webgl_ctx *gl, int index, int vertex, float out[4])
{
    sw_vao_state &vao = sw_current_vao(gl);
    auto bit = vao.attribs.find((unsigned) index);
    if(bit == vao.attribs.end())
    {
        // Unset attribution using default constant (0,0,1).
        // 从未设置过的 attribute 使用默认常量 (0,0,0,1)。
        out[0] = 0.0f; out[1] = 0.0f; out[2] = 0.0f; out[3] = 1.0f;
        return true;
    }
    const sw_attrib_binding& b = bit->second;
    auto eit = vao.enabled.find((unsigned) index);
    if(!b.has_pointer || (eit != vao.enabled.end() && !eit->second))
    {
        for(int i = 0; i < 4; ++i) out[i] = b.constant[i];
        return true;
    }
    auto buf = gl->buffers.find(b.buffer);
    if(buf == gl->buffers.end() || b.size <= 0) return false;

    int comp_size = 4;
    switch(b.type)
    {
        // BYTE and UNSIGNED_BYTE component types
        // BYTE 与 UNSIGNED_BYTE 分量类型
        case 0x1400: case 0x1401: comp_size = 1; break;
        // SHORT and UNSIGNED_SHORT component types
        // SHORT 与 UNSIGNED_SHORT 分量类型
        case 0x1402: case 0x1403: comp_size = 2; break;
        case 0x1406: comp_size = 4; break;            /* FLOAT */
        default: return false;
    }
    int stride = b.stride > 0 ? b.stride : b.size * comp_size;
    size_t off = b.offset + (size_t) vertex * (size_t) stride;
    if(off + (size_t) b.size * (size_t) comp_size > buf->second.data.size()) return false;

    const unsigned char *base = buf->second.data.data() + off;
    for(int i = 0; i < 4; ++i)
    {
        if(i >= b.size) { out[i] = (i == 3) ? 1.0f : 0.0f; continue; }
        float v = 0.0f;
        switch(b.type)
        {
            case 0x1406: v = ((const float *) base)[i]; break;
            case 0x1400:
            {
                signed char c = ((const signed char *) base)[i];
                v = b.normalized ? std::max(-1.0f, (float) c / 127.0f) : (float) c;
                break;
            }
            case 0x1401:
            {
                unsigned char c = ((const unsigned char *) base)[i];
                v = b.normalized ? (float) c / 255.0f : (float) c;
                break;
            }
            case 0x1402:
            {
                short c = ((const short *) base)[i];
                v = b.normalized ? std::max(-1.0f, (float) c / 32767.0f) : (float) c;
                break;
            }
            case 0x1403:
            {
                unsigned short c = ((const unsigned short *) base)[i];
                v = b.normalized ? (float) c / 65535.0f : (float) c;
                break;
            }
        }
        out[i] = v;
    }
    return true;
}

static void sw_mat_mul(const float *a, const float *b, float *out)
{
    for(int c = 0; c < 4; ++c)
        for(int r = 0; r < 4; ++r)
        {
            float v = 0.0f;
            for(int k = 0; k < 4; ++k) v += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = v;
        }
}

static void sw_mat_vec(const float *m, const float v[4], float out[4])
{
    for(int r = 0; r < 4; ++r)
        out[r] = m[0 * 4 + r] * v[0] + m[1 * 4 + r] * v[1] +
                 m[2 * 4 + r] * v[2] + m[3 * 4 + r] * v[3];
}

static void sw_build_mvp(const program_obj *p, float out[16])
{
    for(int i = 0; i < 16; ++i) out[i] = (i % 5 == 0) ? 1.0f : 0.0f;

    std::vector<const uniform_info *> mats;
    const uniform_info *best = nullptr;
    for(const uniform_info& u : p->uniforms)
    {
        if(u.type != "mat4" || u.offset < 0) continue;
        mats.push_back(&u);
        if(sw_name_is(u.name, "umvp") || sw_name_is(u.name, "mvp") ||
           sw_name_has(u.name, "modelviewprojection") || sw_name_has(u.name, "mvp"))
            best = &u;
    }
    if(best)
    {
        std::memcpy(out, p->uni.data + best->offset, 16 * sizeof(float));
        return;
    }
    if(mats.size() == 1)
    {
        std::memcpy(out, p->uni.data + mats[0]->offset, 16 * sizeof(float));
        return;
    }
    if(mats.size() >= 2)
    {
        float tmp[16];
        sw_mat_mul(p->uni.data + mats[0]->offset, p->uni.data + mats[1]->offset, tmp);
        std::memcpy(out, tmp, sizeof(tmp));
    }
}

static void sw_uniform_color(const program_obj *p, float out[4])
{
    out[0] = 0.93f; out[1] = 0.52f; out[2] = 0.34f; out[3] = 1.0f;
    static const char *const names[] = {"ucolor", "color", "fragcolor", "u_fragcolor", "basecolor", "tint"};
    const uniform_info *u = sw_find_uniform(p, "vec4", names, 6);
    bool vec3 = false;
    if(!u)
    {
        u = sw_find_uniform(p, "vec3", names, 6);
        vec3 = u != nullptr;
    }
    if(!u || u->offset < 0) return;
    out[0] = p->uni.data[u->offset + 0];
    out[1] = p->uni.data[u->offset + 1];
    out[2] = p->uni.data[u->offset + 2];
    out[3] = vec3 ? 1.0f : p->uni.data[u->offset + 3];
}

static bool sw_get_vertex(webgl_ctx *gl, const program_obj *p, int vertex, int pos_loc,
                            int normal_loc, const float mvp[16], float model[3],
                            float clip[4], float normal[3])
{
    float v[4];
    if(!sw_read_attrib(gl, pos_loc, vertex, v)) return false;
    model[0] = v[0]; model[1] = v[1]; model[2] = v[2];
    float in[4] = {v[0], v[1], v[2], v[3]};
    sw_vao_state &vao = sw_current_vao(gl);
    auto bit = vao.attribs.find((unsigned) pos_loc);
    if(bit == vao.attribs.end() || bit->second.size < 4) in[3] = 1.0f;
    sw_mat_vec(mvp, in, clip);

    normal[0] = normal[1] = normal[2] = 0.0f;
    if(normal_loc >= 0)
    {
        float n[4];
        if(sw_read_attrib(gl, normal_loc, vertex, n))
        {
            normal[0] = n[0]; normal[1] = n[1]; normal[2] = n[2];
        }
    }
    return true;
}

static void sw_render(webgl_ctx *gl, unsigned mode, const std::vector<int>& verts, int instances)
{
    if(!gl) return;
    if(gl->sw_paint)
    {
        swpaint::Target target = sw_target(gl);
        if(!target.pixels || target.width <= 0 || target.height <= 0) return;
    }
    else if(!gl->backbuf) return;
    auto pit = gl->programs.find(gl->current_program);
    if(pit == gl->programs.end() || !pit->second.linked) return;
    const program_obj *p = &pit->second;

    int pos_loc = sw_find_pos_attr(p);
    if(pos_loc < 0) return;
    int normal_loc = sw_find_normal_attr(p);
    float mvp[16];
    sw_build_mvp(p, mvp);
    float color[4];
    sw_uniform_color(p, color);

    int step = 3;
    if(mode == 0x0005) step = 1; /* TRIANGLE_STRIP */
    if(mode == 0x0006) step = 1; /* TRIANGLE_FAN */
    if(mode != 0x0004 && mode != 0x0005 && mode != 0x0006) return;
    if(instances < 1) instances = 1;
    swpaint::Target target = sw_target(gl);

    for(int inst = 0; inst < instances; ++inst)
    {
        for(size_t i = 0; i + 2 < verts.size(); i += (size_t) step)
        {
            int i0, i1, i2;
            if(mode == 0x0004)
            {
                i0 = verts[i]; i1 = verts[i + 1]; i2 = verts[i + 2];
            }
            else if(mode == 0x0005)
            {
                i0 = verts[i]; i1 = verts[i + 1]; i2 = verts[i + 2];
                if((i / (size_t) step) & 1) std::swap(i1, i2);
            }
            else
            {
                i0 = verts[0]; i1 = verts[i + 1]; i2 = verts[i + 2];
            }
            float m[3][3], c[3][4], n[3][3];
            if(!sw_get_vertex(gl, p, i0, pos_loc, normal_loc, mvp, m[0], c[0], n[0]) ||
               !sw_get_vertex(gl, p, i1, pos_loc, normal_loc, mvp, m[1], c[1], n[1]) ||
               !sw_get_vertex(gl, p, i2, pos_loc, normal_loc, mvp, m[2], c[2], n[2]))
                continue;
            gl->sw_painter.add_triangle(target, m, c, color);
        }
    }

    // Long frame/hidden window bottom: Avoid command buffers against boundless growth.
    // 长帧/隐藏窗口兜底：避免命令缓冲无界增长。
    if(gl->sw_painter.triangle_count() > 8192) sw_flush(gl);
}

void webgl_draw_arrays(webgl_ctx *gl, unsigned mode, int first, int count)
{
    if(!gl || !count) return;
    if(gl->sw_paint)
    {
        std::vector<int> verts;
        verts.reserve((size_t) count);
        for(int i = 0; i < count; ++i) verts.push_back(first + i);
        sw_render(gl, mode, verts, 1);
        return;
    }
    make_current(gl);
    program_obj *p = find_program(gl, gl->current_program);
    bind_sampler_textures(gl, p);
    glDrawArrays(pgl_draw_mode(mode), first, count);
    webgl_touch(gl);
}

void webgl_draw_elements(webgl_ctx *gl, unsigned mode, int count, unsigned type, size_t offset)
{
    if(!gl || !count) return;
    if(gl->sw_paint)
    {
        auto it = gl->buffers.find(gl->bound_element_buffer);
        if(it == gl->buffers.end()) return;
        size_t esize = type == 0x1401 ? 1 : (type == 0x1403 ? 2 : 4);
        std::vector<int> verts;
        verts.reserve((size_t) count);
        const unsigned char *base = it->second.data.data();
        size_t total = it->second.data.size();
        for(int i = 0; i < count; ++i)
        {
            size_t at = offset + (size_t) i * esize;
            if(at + esize > total) break;
            unsigned idx = 0;
            if(type == 0x1401) idx = base[at];
            else if(type == 0x1403) idx = *(const unsigned short *) (base + at);
            else idx = *(const unsigned int *) (base + at);
            verts.push_back((int) idx);
        }
        sw_render(gl, mode, verts, 1);
        return;
    }
    make_current(gl);
    program_obj *p = find_program(gl, gl->current_program);
    bind_sampler_textures(gl, p);
    glDrawElements(pgl_draw_mode(mode), count, pgl_type(type), (const void *) (uintptr_t) offset);
    webgl_touch(gl);
}

/* ---------------------------------------------------------------- WebGL2 Lite */
unsigned webgl_create_vertex_array(webgl_ctx *gl)
{
    if(!gl) return 0;
    if(gl->sw_paint)
    {
        unsigned key = gl->next_id++;
        gl->vertex_arrays.emplace(key, 0);
        gl->sw_vaos.emplace(key, sw_vao_state{});
        return key;
    }
    make_current(gl);
    GLuint id = 0;
    glGenVertexArrays(1, &id);
    if(!id) return 0;
    unsigned key = gl->next_id++;
    gl->vertex_arrays.emplace(key, id);
    return key;
}

void webgl_bind_vertex_array(webgl_ctx *gl, unsigned array)
{
    if(!gl) return;
    if(gl->sw_paint)
    {
        gl->bound_vertex_array = array;
        gl->bound_element_buffer = sw_current_vao(gl).element_buffer;
        return;
    }
    make_current(gl);
    GLuint id = 0;
    auto it = gl->vertex_arrays.find(array);
    if(it != gl->vertex_arrays.end()) id = it->second;
    glBindVertexArray(id);
    gl->bound_vertex_array = array;
}

void webgl_delete_vertex_array(webgl_ctx *gl, unsigned array)
{
    if(!gl) return;
    auto it = gl->vertex_arrays.find(array);
    if(it == gl->vertex_arrays.end()) return;
    if(!gl->sw_paint)
    {
        make_current(gl);
        glDeleteVertexArrays(1, &it->second);
    }
    gl->sw_vaos.erase(array);
    if(gl->bound_vertex_array == array)
    {
        gl->bound_vertex_array = 0;
        gl->bound_element_buffer = sw_current_vao(gl).element_buffer;
    }
    gl->vertex_arrays.erase(it);
}

int webgl_is_vertex_array(webgl_ctx *gl, unsigned array)
{
    return (gl && gl->vertex_arrays.find(array) != gl->vertex_arrays.end()) ? 1 : 0;
}

void webgl_vertex_attrib_divisor(webgl_ctx *gl, unsigned index, unsigned divisor)
{
    if(!gl) return;
    sw_current_vao(gl).attribs[index].divisor = divisor;
    // Software painter's instanced drawing with duplicate geometry, does not consume divisor
    // 软件画家 的 instanced 绘制用重复几何，不消费 divisor
    if(gl->sw_paint) return;
    make_current(gl);
    glVertexAttribDivisor(index, divisor);
}

void webgl_draw_arrays_instanced(webgl_ctx *gl, unsigned mode, int first, int count, int instances)
{
    if(!gl || count <= 0 || instances <= 0) return;
    if(gl->sw_paint)
    {
        std::vector<int> verts;
        verts.reserve((size_t) count);
        for(int i = 0; i < count; ++i) verts.push_back(first + i);
        sw_render(gl, mode, verts, instances);
        return;
    }
    make_current(gl);
    program_obj *p = find_program(gl, gl->current_program);
    bind_sampler_textures(gl, p);
    glDrawArraysInstanced(pgl_draw_mode(mode), first, count, instances);
    webgl_touch(gl);
}

void webgl_draw_elements_instanced(webgl_ctx *gl, unsigned mode, int count, unsigned type,
                                   size_t offset, int instances)
{
    if(!gl || count <= 0 || instances <= 0) return;
    if(gl->sw_paint)
    {
        auto it = gl->buffers.find(gl->bound_element_buffer);
        if(it == gl->buffers.end()) return;
        size_t esize = type == 0x1401 ? 1 : (type == 0x1403 ? 2 : 4);
        std::vector<int> verts;
        verts.reserve((size_t) count);
        const unsigned char *base = it->second.data.data();
        size_t total = it->second.data.size();
        for(int i = 0; i < count; ++i)
        {
            size_t at = offset + (size_t) i * esize;
            if(at + esize > total) break;
            unsigned idx = 0;
            if(type == 0x1401) idx = base[at];
            else if(type == 0x1403) idx = *(const unsigned short *) (base + at);
            else idx = *(const unsigned int *) (base + at);
            verts.push_back((int) idx);
        }
        sw_render(gl, mode, verts, instances);
        return;
    }
    make_current(gl);
    program_obj *p = find_program(gl, gl->current_program);
    bind_sampler_textures(gl, p);
    glDrawElementsInstanced(pgl_draw_mode(mode), count, pgl_type(type),
                            (const void *) (uintptr_t) offset, instances);
    webgl_touch(gl);
}

void webgl_draw_buffers(webgl_ctx *gl, int count, const unsigned *bufs)
{
    if(!gl || count <= 0 || !bufs) return;
    // Software painters only keep COLOR0, the rest of the draw buffer almost ignored
    // 软件画家 只保留 COLOR0，其余 draw buffer 近似忽略
    if(gl->sw_paint) return;
    make_current(gl);
    std::vector<GLenum> mapped((size_t) count);
    for(int i = 0; i < count; ++i) mapped[(size_t) i] = pgl_color_attachment(bufs[i]);
    glDrawBuffers(count, mapped.data());
}

void webgl_read_buffer(webgl_ctx *gl, unsigned)
{
    if(!gl) return;
    // Single colour attachment, READ_BUFFER Fixed COLOR0
    // 单颜色附件，READ_BUFFER 固定 COLOR0
    if(gl->sw_paint) return;
    make_current(gl);
}

unsigned webgl_create_renderbuffer(webgl_ctx *gl)
{
    if(!gl) return 0;
    if(gl->sw_paint)
    {
        unsigned key = gl->next_id++;
        gl->renderbuffers.emplace(key, renderbuffer_obj{});
        return key;
    }
    make_current(gl);
    GLuint id = 0;
    glGenRenderbuffers(1, &id);
    if(!id) return 0;
    unsigned key = gl->next_id++;
    renderbuffer_obj rb;
    rb.gl_id = id;
    gl->renderbuffers.emplace(key, rb);
    return key;
}

void webgl_bind_renderbuffer(webgl_ctx *gl, unsigned target, unsigned renderbuffer)
{
    if(!gl) return;
    if(gl->sw_paint)
    {
        gl->bound_renderbuffer = renderbuffer;
        return;
    }
    make_current(gl);
    GLuint id = 0;
    auto it = gl->renderbuffers.find(renderbuffer);
    if(it != gl->renderbuffers.end()) id = it->second.gl_id;
    glBindRenderbuffer(pgl_target(target), id);
    gl->bound_renderbuffer = renderbuffer;
}

void webgl_delete_renderbuffer(webgl_ctx *gl, unsigned renderbuffer)
{
    if(!gl) return;
    auto it = gl->renderbuffers.find(renderbuffer);
    if(it == gl->renderbuffers.end()) return;
    if(!gl->sw_paint)
    {
        make_current(gl);
        glDeleteRenderbuffers(1, &it->second.gl_id);
    }
    if(gl->bound_renderbuffer == renderbuffer) gl->bound_renderbuffer = 0;
    if(gl->sw_paint)
    {
        for(auto &kv : gl->framebuffers)
        {
            if(kv.second.renderbuffer_key == renderbuffer)
            {
                kv.second.renderbuffer_key = 0;
                kv.second.zfb.pixels.clear();
                kv.second.width = kv.second.height = 0;
            }
            if(kv.second.depth_renderbuffer_key == renderbuffer) kv.second.depth_renderbuffer_key = 0;
        }
    }
    gl->renderbuffers.erase(it);
}

void webgl_renderbuffer_storage(webgl_ctx *gl, unsigned target, unsigned internal_format, int w, int h)
{
    if(!gl) return;
    if(gl->sw_paint)
    {
        auto it = gl->renderbuffers.find(gl->bound_renderbuffer);
        if(it == gl->renderbuffers.end() || w < 0 || h < 0) return;
        renderbuffer_obj &rb = it->second;
        rb.width = w;
        rb.height = h;
        rb.format = internal_format;
        rb.data.assign((size_t) w * (size_t) h * 4u, 0u);
        return;
    }
    make_current(gl);
    glRenderbufferStorage(pgl_target(target), pgl_renderbuffer_format(internal_format), w, h);
}

void webgl_framebuffer_renderbuffer(webgl_ctx *gl, unsigned target, unsigned attachment,
                                    unsigned renderbuffer_target, unsigned renderbuffer)
{
    if(!gl) return;
    if(gl->sw_paint)
    {
        framebuffer_obj *fb = sw_bound_framebuffer(gl);
        if(!fb) return;
        auto it = gl->renderbuffers.find(renderbuffer);
        if(attachment == 0x8D00u)
        {
            fb->depth_renderbuffer_key = renderbuffer;
            if(it != gl->renderbuffers.end() && fb->width <= 0 && it->second.width > 0)
            {
                fb->width = it->second.width;
                fb->height = it->second.height;
                sw_flush(gl);
                fb->zfb.resize(fb->width, fb->height);
            }
        }
        else if(attachment == 0x8CE0u)                                        /* COLOR0 */
        {
            fb->renderbuffer_key = renderbuffer;
            if(it != gl->renderbuffers.end())
            {
                fb->width = it->second.width;
                fb->height = it->second.height;
                if(fb->width > 0 && fb->height > 0)
                {
                    sw_flush(gl);
                    fb->zfb.resize(fb->width, fb->height);
                }
            }
        }
        return;
    }
    make_current(gl);
    GLuint id = 0;
    auto it = gl->renderbuffers.find(renderbuffer);
    if(it != gl->renderbuffers.end()) id = it->second.gl_id;
    glFramebufferRenderbuffer(pgl_target(target), pgl_framebuffer_attachment(attachment),
                              pgl_target(renderbuffer_target), id);
}

void webgl_blit_framebuffer(webgl_ctx *gl, int sx0, int sy0, int sx1, int sy1,
                            int dx0, int dy0, int dx1, int dy1, unsigned mask, unsigned filter)
{
    if(!gl) return;
    if(gl->sw_paint)
    {
        // Software painter close to copying only COLOR_BUFFER_BIT
        // 软件画家 近似实现只复制 COLOR_BUFFER_BIT
        if(!(mask & 0x4000u)) return;
        sw_flush(gl);
        framebuffer_obj *srcfb = sw_bound_framebuffer(gl);
        if(!srcfb || srcfb->zfb.pixels.empty()) return;
        swpaint::Target src = sw_target(gl);
        if(!src.pixels) return;
        swpaint::Target dst = sw_default_target(gl);
        if(!dst.pixels) return;
        int sw = std::abs(sx1 - sx0);
        int sh = std::abs(sy1 - sy0);
        int dw = std::abs(dx1 - dx0);
        int dh = std::abs(dy1 - dy0);
        if(sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
        for(int y = 0; y < dh; ++y)
        {
            int dy = dy0 + ((dy1 >= dy0) ? y : -y);
            if(dy < 0 || dy >= dst.height) continue;
            int sy = sy0 + (int) ((long long) y * sh / dh);
            if(sy < 0 || sy >= src.height) continue;
            for(int x = 0; x < dw; ++x)
            {
                int dx = dx0 + ((dx1 >= dx0) ? x : -x);
                if(dx < 0 || dx >= dst.width) continue;
                int sx = sx0 + (int) ((long long) x * sw / dw);
                if(sx < 0 || sx >= src.width) continue;
                dst.pixels[(size_t) dy * (size_t) dst.width + (size_t) dx] =
                    src.pixels[(size_t) sy * (size_t) src.width + (size_t) sx];
            }
        }
        (void) filter;
        webgl_touch(gl);
        return;
    }
    make_current(gl);
    glBlitFramebuffer(sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1,
                      pgl_clear_mask(mask), pgl_filter(filter));
    webgl_touch(gl);
}

static void sw_clear_color_buffer(webgl_ctx *gl, const float *v)
{
    if(!gl || !v) return;
    sw_flush(gl);
    swpaint::Target target = sw_target(gl);
    if(target.pixels) gl->sw_painter.clear(target, v);
    else gl->sw_painter.reset_depth(target);
    webgl_touch(gl);
}

void webgl_clear_buffer_fv(webgl_ctx *gl, unsigned buffer, int drawbuffer, const float *v)
{
    if(!gl || !v) return;
    if(gl->sw_paint)
    {
        if(buffer == 0x4000u) sw_clear_color_buffer(gl, v); /* COLOR */
        else if(buffer == 0x1801u)                            /* DEPTH */
        {
            sw_flush(gl);
            gl->sw_painter.reset_depth(sw_target(gl));
            webgl_touch(gl);
        }
        return;
    }
    make_current(gl);
    glClearBufferfv(pgl_clear_buffer(buffer), drawbuffer, v);
    webgl_touch(gl);
}

void webgl_clear_buffer_iv(webgl_ctx *gl, unsigned buffer, int drawbuffer, const int *v)
{
    if(!gl || !v) return;
    if(gl->sw_paint)
    {
        if(buffer == 0x4000u)
        {
            float c[4] = {(float) v[0] / 255.0f, (float) v[1] / 255.0f,
                          (float) v[2] / 255.0f, (float) v[3] / 255.0f};
            sw_clear_color_buffer(gl, c);
        }
        return;
    }
    make_current(gl);
    glClearBufferiv(pgl_clear_buffer(buffer), drawbuffer, v);
    webgl_touch(gl);
}

void webgl_clear_buffer_uiv(webgl_ctx *gl, unsigned buffer, int drawbuffer, const unsigned *v)
{
    if(!gl || !v) return;
    if(gl->sw_paint)
    {
        if(buffer == 0x4000u)
        {
            float c[4] = {(float) v[0] / 255.0f, (float) v[1] / 255.0f,
                          (float) v[2] / 255.0f, (float) v[3] / 255.0f};
            sw_clear_color_buffer(gl, c);
        }
        return;
    }
    make_current(gl);
    std::vector<GLuint> tmp(4);
    for(int i = 0; i < 4; ++i) tmp[(size_t) i] = v[i];
    glClearBufferuiv(pgl_clear_buffer(buffer), drawbuffer, tmp.data());
    webgl_touch(gl);
}

void webgl_clear_buffer_fi(webgl_ctx *gl, unsigned buffer, int drawbuffer, float depth, int stencil)
{
    if(!gl) return;
    if(gl->sw_paint)
    {
        if(buffer == 0x1801u)
        {
            sw_flush(gl);
            gl->sw_painter.reset_depth(sw_target(gl));
            webgl_touch(gl);
        }
        (void) drawbuffer;
        (void) depth;
        (void) stencil;
        return;
    }
    make_current(gl);
    glClearBufferfi(pgl_clear_buffer(buffer), drawbuffer, depth, stencil);
    webgl_touch(gl);
}

/* ---------------------------------------------------------------- state */
void webgl_viewport(webgl_ctx *gl, int x, int y, int w, int h)
{
    if(!gl) return;
    gl->viewport[0] = x;
    gl->viewport[1] = y;
    gl->viewport[2] = w;
    gl->viewport[3] = h;
    make_current(gl); glViewport(x, y, w, h);
}
void webgl_clear_color(webgl_ctx *gl, float r, float g, float b, float a)
{
    if(!gl) return;
    gl->clear_color[0] = r;
    gl->clear_color[1] = g;
    gl->clear_color[2] = b;
    gl->clear_color[3] = a;
    make_current(gl); glClearColor(r, g, b, a);
}
void webgl_clear(webgl_ctx *gl, unsigned mask)
{
    if(!gl) return;
    if(gl->sw_paint)
    {
        // Clear is the common frame starting point: drop the previous order and empty the backbuf.
        // clear 是常见的帧起点：先把上一批命令落盘，再清空 backbuf。
        sw_flush(gl);
        swpaint::Target target = sw_target(gl);
        if(mask & 0x4000u) gl->sw_painter.clear(target, gl->clear_color); /* COLOR_BUFFER_BIT */
        // Software painters do not have an independent desktop; every frame clears the software z-buffer,
        // Avoids the whole frame being blocked at the previous frame depth while the page is clear.
        // 软件画家 没有独立 depth attachment；每帧 clear 都重置软件 z-buffer，
        // 避免页面只清 color 时上一帧深度把新帧整片挡掉。
        gl->sw_painter.reset_depth(target);
        webgl_touch(gl);
        return;
    }
    make_current(gl); glClear(pgl_clear_mask(mask)); webgl_touch(gl);
}
void webgl_enable(webgl_ctx *gl, unsigned cap, int enabled)
{
    if(!gl) return;
    if(cap == 0x0B71) gl->depth_test = enabled != 0;       /* DEPTH_TEST */
    if(cap == 0x0BE2) gl->blend = enabled != 0;            /* BLEND */
    if(cap == 0x0B44) gl->cull_face = enabled != 0;        /* CULL_FACE */
    if(cap == 0x0C11) gl->scissor_test = enabled != 0;     /* SCISSOR_TEST */
    make_current(gl);
    GLenum c = pgl_cap(cap);
    if(!c) return;
    if(enabled) glEnable(c); else glDisable(c);
}
void webgl_depth_func(webgl_ctx *gl, unsigned func)
{
    if(!gl) return;
    make_current(gl); glDepthFunc(pgl_depth_func(func));
}
void webgl_blend_func(webgl_ctx *gl, unsigned src, unsigned dst)
{
    if(!gl) return;
    make_current(gl); glBlendFunc(pgl_blend(src), pgl_blend(dst));
}
void webgl_blend_func_separate(webgl_ctx *gl, unsigned src_rgb, unsigned dst_rgb, unsigned src_a, unsigned dst_a)
{
    if(!gl) return;
    make_current(gl); glBlendFuncSeparate(pgl_blend(src_rgb), pgl_blend(dst_rgb), pgl_blend(src_a), pgl_blend(dst_a));
}
void webgl_blend_equation(webgl_ctx *gl, unsigned mode)
{
    if(!gl) return;
    gl->blend_eq_rgb = mode;
    gl->blend_eq_alpha = mode;
    make_current(gl); glBlendEquation(pgl_blend_eq(mode));
}
void webgl_blend_equation_separate(webgl_ctx *gl, unsigned mode_rgb, unsigned mode_alpha)
{
    if(!gl) return;
    gl->blend_eq_rgb = mode_rgb;
    gl->blend_eq_alpha = mode_alpha;
    make_current(gl); glBlendEquationSeparate(pgl_blend_eq(mode_rgb), pgl_blend_eq(mode_alpha));
}
void webgl_clear_depth(webgl_ctx *gl, float depth)
{
    if(!gl) return;
    gl->clear_depth = depth;
    make_current(gl); glClearDepth((GLdouble) depth);
}
void webgl_clear_stencil(webgl_ctx *gl, int value)
{
    if(!gl) return;
    make_current(gl); glClearStencil(value);
}
void webgl_stencil_mask(webgl_ctx *gl, unsigned mask)
{
    if(!gl) return;
    make_current(gl); glStencilMask(mask);
}
void webgl_stencil_func(webgl_ctx *gl, unsigned func, int ref, unsigned mask)
{
    if(!gl) return;
    make_current(gl); glStencilFunc(pgl_depth_func(func), ref, mask);
}
void webgl_stencil_op(webgl_ctx *gl, unsigned sfail, unsigned dpfail, unsigned dppass)
{
    if(!gl) return;
    make_current(gl);
    glStencilOp(pgl_stencil_op(sfail), pgl_stencil_op(dpfail), pgl_stencil_op(dppass));
}
void webgl_depth_range(webgl_ctx *gl, float near_val, float far_val)
{
    if(!gl) return;
    gl->depth_range[0] = near_val;
    gl->depth_range[1] = far_val;
    make_current(gl); glDepthRange((GLdouble) near_val, (GLdouble) far_val);
}
void webgl_cull_face(webgl_ctx *gl, unsigned mode)
{
    if(!gl) return;
    make_current(gl); glCullFace(pgl_cull(mode));
}
void webgl_front_face(webgl_ctx *gl, unsigned mode)
{
    if(!gl) return;
    make_current(gl); glFrontFace(pgl_front_face(mode));
}
void webgl_color_mask(webgl_ctx *gl, int r, int g, int b, int a)
{
    if(!gl) return;
    gl->color_mask[0] = r ? 1 : 0;
    gl->color_mask[1] = g ? 1 : 0;
    gl->color_mask[2] = b ? 1 : 0;
    gl->color_mask[3] = a ? 1 : 0;
    make_current(gl); glColorMask(r, g, b, a);
}
void webgl_depth_mask(webgl_ctx *gl, int flag)
{
    if(!gl) return;
    make_current(gl); glDepthMask(flag);
}
void webgl_line_width(webgl_ctx *gl, float width)
{
    if(!gl) return;
    make_current(gl); glLineWidth(width);
}
void webgl_polygon_offset(webgl_ctx *gl, float factor, float units)
{
    if(!gl) return;
    make_current(gl); glPolygonOffset(factor, units);
}
void webgl_scissor(webgl_ctx *gl, int x, int y, int w, int h)
{
    if(!gl) return;
    gl->scissor[0] = x;
    gl->scissor[1] = y;
    gl->scissor[2] = w;
    gl->scissor[3] = h;
    make_current(gl); glScissor(x, y, w, h);
}
void webgl_pixel_storei(webgl_ctx *gl, unsigned pname, int value)
{
    if(!gl) return;
    // WebGL Private packing status: PortableGL Without these two counts, save and upload canvas
    // WebGL 私有打包状态：PortableGL 没有这两个枚举，自己存，上传 canvas 时执行
    if(pname == 0x9240) { gl->unpack_flip_y = value != 0; return; }
    if(pname == 0x9241) { gl->unpack_premultiply = value != 0; return; }
    if(pname == 0x0D05) gl->pack_alignment = value;
    if(pname == 0x0CF5) gl->unpack_alignment = value;
    make_current(gl); glPixelStorei(pgl_pixel_pname(pname), value);
}
unsigned webgl_get_error(webgl_ctx *gl)
{
    if(!gl) return 0x0502u; /* INVALID_OPERATION */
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
    make_current(gl);
    switch(pname)
    {
        case 0x0D33: return gl->max_texture_size;      /* MAX_TEXTURE_SIZE */
        case 0x8869: return gl->max_vertex_attribs;    /* MAX_VERTEX_ATTRIBS */
        case 0x8872: return gl->max_texture_units;     /* MAX_TEXTURE_IMAGE_UNITS */
        // MAX_VERTEX_TEXTURE_IMAGE_UNITS : Lite Declaration 4 slots
        // MAX_VERTEX_TEXTURE_IMAGE_UNITS：Lite 声明 4 个槽位
        case 0x8B4C: return 4;
        case 0x8B4D: return gl->max_texture_units;     /* MAX_COMBINED_TEXTURE_IMAGE_UNITS */
        case 0x8DFC: return 8;
        case 0x8DFB: return 64;
        case 0x8DFD: return 64;
        case 0x851C: return gl->max_texture_size;      /* MAX_CUBE_MAP_TEXTURE_SIZE */
        case 0x84E8: return gl->max_texture_size;      /* MAX_RENDERBUFFER_SIZE */
        case 0x8CDF: return 1;                          /* MAX_COLOR_ATTACHMENTS */
        case 0x8073: return gl->max_texture_size;       /* MAX_3D_TEXTURE_SIZE */
        case 0x88FF: return 256;                       /* MAX_ARRAY_TEXTURE_LAYERS */
        // MAX_DRAW_BUFFERS (Lite first only guarantee single colour attachments)
        // MAX_DRAW_BUFFERS（Lite 先只保证单颜色附件）
        case 0x8824: return 1;
        // MAX_UNIFORM_BUFFER_BINDINGS : UBO Not achieved
        // MAX_UNIFORM_BUFFER_BINDINGS：UBO 未实现
        case 0x8A2F: return 0;
        case 0x8A30: return 0;                          /* MAX_UNIFORM_BLOCK_SIZE */
        case 0x8A2B: return 0;                          /* MAX_VERTEX_UNIFORM_BLOCKS */
        case 0x8A2D: return 0;                          /* MAX_FRAGMENT_UNIFORM_BLOCKS */
        case 0x84FD: return 0;                          /* MAX_TEXTURE_LOD_BIAS */
        case 0x8D57: return 0;                          /* MAX_SAMPLES */
        // MAX_ELEMENT_INDEX By JS side to 2^32-1
        // MAX_ELEMENT_INDEX 由 JS 侧给 2^32-1
        case 0x8D6B: return -1;
        case 0x85B5: return (GLint) gl->bound_vertex_array; /* VERTEX_ARRAY_BINDING */
        case 0x8A28: return 0;                          /* UNIFORM_BUFFER_BINDING */
        case 0x88ED: return 0;                          /* PIXEL_PACK_BUFFER_BINDING */
        case 0x88EF: return 0;                          /* PIXEL_UNPACK_BUFFER_BINDING */
        case 0x8B8D: return (int) gl->current_program;  /* CURRENT_PROGRAM */
        case 0x8894: return (int) gl->bound_array_buffer; /* ARRAY_BUFFER_BINDING */
        case 0x8895: return (int) gl->bound_element_buffer; /* ELEMENT_ARRAY_BUFFER_BINDING */
        case 0x8069: return (int) gl->bound_texture_keys[gl->active_unit]; /* TEXTURE_BINDING_2D */
        case 0x84E0: return gl->active_unit + 0x84C0;  /* ACTIVE_TEXTURE */
        case 0x8CA6: return (int) gl->bound_framebuffer; /* FRAMEBUFFER_BINDING */
        case 0x8CA7: return (int) gl->bound_renderbuffer; /* RENDERBUFFER_BINDING */
        case 0x0D05: return gl->pack_alignment;        /* PACK_ALIGNMENT */
        case 0x0CF5: return gl->unpack_alignment;      /* UNPACK_ALIGNMENT */
        case 0x9240: return gl->unpack_flip_y ? 1 : 0; /* UNPACK_FLIP_Y_WEBGL */
        case 0x9241: return gl->unpack_premultiply ? 1 : 0;
        case 0x0B71: return gl->depth_test ? 1 : 0;    /* DEPTH_TEST */
        case 0x0BE2: return gl->blend ? 1 : 0;         /* BLEND */
        case 0x0B44: return gl->cull_face ? 1 : 0;     /* CULL_FACE */
        case 0x0C11: return gl->scissor_test ? 1 : 0;  /* SCISSOR_TEST */
        default: return fallback;
    }
}

const char *webgl_get_string(webgl_ctx *gl, unsigned pname)
{
    switch(pname)
    {
        case 0x1F00: return "webglance";                 /* VENDOR */
        case 0x1F01:
            if(gl && gl->sw_paint) return "webglance 软件画家";
            return gl && gl->webgl2 ? "webglance PortableGL (WebGL2 Lite)" : "webglance PortableGL";
        case 0x1F02:
            if(gl && gl->sw_paint) return gl->webgl2 ? "WebGL 2.0 (webglance 软件画家)" : "WebGL 1.0 (webglance 软件画家)";
            return gl && gl->webgl2 ? "WebGL 2.0 (webglance WebGL2 Lite)" : "WebGL 1.0 (webglance PortableGL)";
        case 0x8B8C:
            if(gl && gl->sw_paint) return "WebGL GLSL ES 3.00 (webglance 软件画家 受限解释器)";
            return gl && gl->webgl2 ? "WebGL GLSL ES 3.00 (webglance 受限解释器)" : "WebGL GLSL ES 1.0 (shim)";
        case 0x1F03: return "";                          /* EXTENSIONS */
        default: return "";
    }
}

void webgl_read_pixels(webgl_ctx *gl, int x, int y, int w, int h, unsigned format, unsigned type, void *out)
{
    if(!gl || !out) return;
    if(gl->sw_paint)
    {
        sw_flush(gl);
        // RGBA and UNSIGNED_BYTE readback formats
        // RGBA 与 UNSIGNED_BYTE 读回格式
        if(format != 0x1908u || type != 0x1401u || w <= 0 || h <= 0) return;
        unsigned char *dst = (unsigned char *) out;
        swpaint::Target target = sw_target(gl);
        if(!target.pixels || target.width <= 0 || target.height <= 0) return;
        int tw = target.width;
        int th = target.height;
        for(int row = 0; row < h; ++row)
        {
            int src_y = th - 1 - (y + row);
            if(src_y < 0 || src_y >= th) continue;
            for(int col = 0; col < w; ++col)
            {
                int src_x = x + col;
                if(src_x < 0 || src_x >= tw) continue;
                unsigned char r, g, b, a;
                target.unpack(target.pixels[(size_t) src_y * (size_t) tw + (size_t) src_x],
                              &r, &g, &b, &a);
                size_t at = ((size_t) row * (size_t) w + (size_t) col) * 4;
                dst[at + 0] = r;
                dst[at + 1] = g;
                dst[at + 2] = b;
                dst[at + 3] = a;
            }
        }
        return;
    }
    make_current(gl);
    glReadPixels(x, y, w, h, pgl_format(format), pgl_type(type), out);
}

void webgl_tex_image2d(webgl_ctx *gl, unsigned target, int level, int internal_format, int w, int h, int border,
                       unsigned format, unsigned type, const void *data)
{
    if(!gl) return;
    if(gl->sw_paint)
    {
        (void) internal_format; (void) border;
        sw_texture_store2d(gl, target, level, w, h, format, type, data);
        return;
    }
    make_current(gl);
    glTexImage2D(pgl_target(target), level, (GLint) pgl_format((unsigned) internal_format), w, h, border,
                 pgl_format(format), pgl_type(type), data);
    if(target == 0x0DE1u)
    {
        auto it = gl->textures.find(gl->bound_texture_keys[gl->active_unit]);
        if(it != gl->textures.end())
        {
            it->second.width = w;
            it->second.height = h;
            it->second.format = format;
            it->second.type = type;
        }
    }
}

// Stage 63: Canvas-> texture source. canvas_pixels() For top-down RGBA8,
// WebGL of UNPACK_FLIP_Y_WEBGL / UNPACK_PREMULTIPLY_ALPHA_WEBGL executed here.
// 阶段63：canvas -> texture 源。canvas_pixels() 给的是自上而下的 RGBA8，
// WebGL 的 UNPACK_FLIP_Y_WEBGL / UNPACK_PREMULTIPLY_ALPHA_WEBGL 在这里执行。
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
        unsigned char       *dst = tmp.data() + (size_t) y * row;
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
        else
        {
            std::memcpy(dst, src, row);
        }
    }
    webgl_tex_image2d(gl, target, level, internal_format, w, h, border, format, type, tmp.data());
}

void webgl_tex_sub_image2d(webgl_ctx *gl, unsigned target, int level, int x, int y, int w, int h,
                           unsigned format, unsigned type, const void *data)
{
    if(!gl || !data || w <= 0 || h <= 0) return;
    if(gl->sw_paint)
    {
        sw_texture_sub2d(gl, target, level, x, y, w, h, format, type, data);
        return;
    }
    make_current(gl);
    glTexSubImage2D(pgl_target(target), level, x, y, w, h, pgl_format(format), pgl_type(type), data);
}

void webgl_tex_sub_image2d_canvas(webgl_ctx *gl, unsigned target, int level, int x, int y,
                                  int src_w, int src_h, unsigned format, unsigned type,
                                  const unsigned char *rgba)
{
    if(!gl || !rgba || src_w <= 0 || src_h <= 0 || x < 0 || y < 0) return;
    size_t row = (size_t) src_w * 4;
    std::vector<unsigned char> tmp((size_t) src_h * row);
    for(int row_i = 0; row_i < src_h; ++row_i)
    {
        int src_y = gl->unpack_flip_y ? (src_h - 1 - row_i) : row_i;
        const unsigned char *src = rgba + (size_t) src_y * row;
        unsigned char       *dst = tmp.data() + (size_t) row_i * row;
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
        else
        {
            std::memcpy(dst, src, row);
        }
    }
    webgl_tex_sub_image2d(gl, target, level, x, y, src_w, src_h, format, type, tmp.data());
}

void webgl_tex_parameteri(webgl_ctx *gl, unsigned target, unsigned pname, int value)
{
    if(!gl) return;
    if(gl->sw_paint)
    {
        if(target != 0x0DE1u) return;
        texture_obj *t = sw_bound_texture(gl);
        if(!t) return;
        if(pname == 0x2800u) t->mag_filter = value;
        else if(pname == 0x2801u) t->min_filter = value;
        else if(pname == 0x2802u) t->wrap_s = value;
        else if(pname == 0x2803u) t->wrap_t = value;
        return;
    }
    make_current(gl); glTexParameteri(pgl_target(target), pgl_tex_pname(pname), (GLint) pgl_tex_value((unsigned) value));
}
void webgl_generate_mipmap(webgl_ctx *gl, unsigned target)
{
    if(!gl) return;
    if(gl->sw_paint)
    {
        if(target == 0x0DE1u)
        {
            texture_obj *t = sw_bound_texture(gl);
            if(t) t->mipmap = true;
        }
        return;
    }
    make_current(gl); glGenerateMipmap(pgl_target(target));
}

void webgl_tex_storage2d(webgl_ctx *gl, unsigned target, int levels, unsigned internal_format, int w, int h)
{
    if(!gl) return;
    unsigned type = (internal_format == 0x8814 || internal_format == 0x881A) ? 0x1406u : 0x1401u;
    if(gl->sw_paint)
    {
        sw_texture_store2d(gl, target, 0, w, h, 0x1908u, type, nullptr);
        texture_obj *t = sw_bound_texture(gl);
        if(t) t->mipmap = levels > 1;
        return;
    }
    make_current(gl);
    glTexImage2D(pgl_target(target), 0, (GLint) pgl_internal_format(internal_format),
                 w, h, 0, GL_RGBA, type == 0x1406u ? GL_FLOAT : GL_UNSIGNED_BYTE, nullptr);
    (void) levels;
}

void webgl_tex_storage3d(webgl_ctx *gl, unsigned target, int levels, unsigned internal_format,
                         int w, int h, int d)
{
    if(!gl) return;
    // 3D texture left to P0-B; do not rotate here PortableGL
    // 3D 纹理留到 P0-B；这里不转 PortableGL
    if(gl->sw_paint) return;
    make_current(gl);
    unsigned type = (internal_format == 0x8814 || internal_format == 0x881A) ? GL_FLOAT : GL_UNSIGNED_BYTE;
    glTexImage3D(pgl_target(target), 0, (GLint) pgl_internal_format(internal_format),
                 w, h, d, 0, GL_RGBA, type, nullptr);
    (void) levels;
}

void webgl_tex_image3d(webgl_ctx *gl, unsigned target, int level, unsigned internal_format,
                       int w, int h, int d, int border, unsigned format, unsigned type, const void *data)
{
    if(!gl) return;
    // 3D texture left to P0-B; do not rotate here PortableGL
    // 3D 纹理留到 P0-B；这里不转 PortableGL
    if(gl->sw_paint) return;
    make_current(gl);
    glTexImage3D(pgl_target(target), level, (GLint) pgl_internal_format(internal_format),
                 w, h, d, border, pgl_format(format), pgl_type(type), data);
}

void webgl_tex_sub_image3d(webgl_ctx *gl, unsigned target, int level, int x, int y, int z,
                           int w, int h, int d, unsigned format, unsigned type, const void *data)
{
    if(!gl) return;
    // 3D texture left to P0-B; do not rotate here PortableGL
    // 3D 纹理留到 P0-B；这里不转 PortableGL
    if(gl->sw_paint) return;
    make_current(gl);
    glTexSubImage3D(pgl_target(target), level, x, y, z, w, h, d,
                    pgl_format(format), pgl_type(type), data);
}

int webgl_get_buffer_sub_data(webgl_ctx *gl, unsigned target, size_t offset, void *out, size_t bytes)
{
    if(!gl || !out || !bytes) return 0;
    unsigned key = (target == 0x8893u) ? gl->bound_element_buffer : gl->bound_array_buffer;
    auto it = gl->buffers.find(key);
    if(it == gl->buffers.end() || offset >= it->second.data.size()) return 0;
    size_t n = it->second.data.size() - offset;
    if(n > bytes) n = bytes;
    std::memcpy(out, it->second.data.data() + offset, n);
    return (int) n;
}

} /* namespace mini_ele */
