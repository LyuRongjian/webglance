// Webgl_host.h - Phase 62: The smallest host layer of WebGL
// Design caliber:
// - External exposure only to opaque `webgl_ctx` and a group of Primitive calls, without bringing in GL header files js_dom.cpp;
// - Default realization is PortableGL (single-headed file software); if configured on Android
// `WEBGLANCE_WEBGL_GLES=1`, same set of interfaces converted to EGL + GLES2;
// - PortableGL The shadow is the C function pointer, does not resolve GLSL. Press common WebGL teaching/presentation pages here
// The statement shape is a shim: attribute position, mat4 unit, pure colour/vailing/ texture segment colourer.
// Unidentifiable shadow will fail at the link stage and give the information log instead of pretending success.
// -C. Software painter backend: frame-level command buffer, cross-draw global depth sort,
// Tiled + optional edges; Stage 70 adds an optional 16-bit software z-buffer and near-level cropping.
// This is used to cover the error of the intersection geometry and the closeness of the lens. It does not engrave the full GLES semantics, but retains the same JS /host API portal.
// Pixels format: RGBA8, non-preplication, line preference, stride=w*4, origin top left (consistent with canvas_ity).
// webgl_host.h —— 阶段62：WebGL 1 的最小宿主层
// 设计口径：
// - 对外只暴露 opaque `webgl_ctx` 和一组 primitive 调用，不把 GL 头文件带进 js_dom.cpp；
// - 默认实现是 PortableGL（单头文件软件光栅化）；Android 上若配置
// `WEBGLANCE_WEBGL_GLES=1`，同一套接口改用 EGL + GLES2；
// - PortableGL 的 shader 是 C 函数指针，不解析 GLSL。这里按“常见 WebGL 教学页/演示页”
// 的声明形状做一层 shim：attribute 位置、mat4 uniform、纯色/varying/纹理片段着色器。
// 无法识别的 shader 会在 link 阶段失败并给出 info log，而不是假装成功。
// - `WEBGLANCE_PAINTER=1` 时改走 C 软件画家后端：帧级命令缓冲、跨 draw 全局深度排序、
// 平涂 + 可选描边；阶段70 增加可选的 16 位软件 z-buffer 与近平面裁剪，
// 用来兜住相交几何和镜头贴近时的覆盖错误。它不复刻完整 GLES 语义，但保留同一套 JS/宿主 API 入口。
// 像素格式：RGBA8、非预乘、行优先、stride=w*4、原点在左上（与 canvas_ity 一致）。
#ifndef WEBGLANCE_WEBGL_HOST_H
#define WEBGLANCE_WEBGL_HOST_H

#include <cstddef>

namespace mini_ele
{

struct canvas_entry;
struct webgl_ctx;

webgl_ctx *webgl_create(canvas_entry *owner, int width, int height);
// Stage 68: WebGL After drawing, you need to dirty the owner canvas box. webgl_ctx Untransparent layers,
// Here's a read-only accesser, js packs get canvas_entry and go canvas_changed.
// 阶段68：WebGL 绘制后需要把 owner 画布盒子标脏。webgl_ctx 对 JS 层不透明，
// 这里给一个只读访问器，js 包装层拿到 canvas_entry 后走 canvas_changed。
canvas_entry *webgl_owner(webgl_ctx *gl);
void       webgl_destroy(webgl_ctx *gl);
void       webgl_set_webgl2(webgl_ctx *gl, int enabled);
int        webgl_is_webgl2(const webgl_ctx *gl);
void       webgl_set_immediate_sw(webgl_ctx *gl, int enabled);
int        webgl_is_immediate_sw(const webgl_ctx *gl);
// Stage 69: Software painter frame command buffer. frame_empty For the JS packaging layer to determine whether"this frame has been marked as dirty"
// Flush sorts and fills commands once at the end of this frame/readPixels/painting.
// 阶段69：软件画家 帧级命令缓冲。frame_empty 用于 JS 包装层判断“这一帧是否已经标脏过”，
// flush 在本帧末尾/readPixels/画布贴图前把命令一次性排序并填充。
int        webgl_frame_empty(const webgl_ctx *gl);
void       webgl_flush(webgl_ctx *gl);
int        webgl_width(const webgl_ctx *gl);
int        webgl_height(const webgl_ctx *gl);
int        webgl_resize(webgl_ctx *gl, int width, int height);
void       webgl_touch(webgl_ctx *gl);
int        webgl_version(const webgl_ctx *gl);

// Read the current framebuffer as RGBA8 (top left point). returns the pointer to the ctx all.
// 把当前 framebuffer 读成 RGBA8（左上原点）。返回的指针归 ctx 所有。
const unsigned char *webgl_pixels(webgl_ctx *gl, int *width, int *height);

// --- WebGL Object ---
// The id of shadow/program/buffer/texture is allocated by the host; JS side is used only for integers that are not transparent.
// 0 Unanimously denotes failure/non-existence, and corresponds to the null of WebGL (JS the packaging layer turns 0 into null).
// --- WebGL 对象 ---
// shader/program/buffer/texture 的 id 由宿主分配；JS 侧只当不透明整数用。
// 0 统一表示失败/不存在，和 WebGL 的 null 对应（JS 包装层会把 0 变成 null）。
unsigned webgl_create_shader(webgl_ctx *gl, unsigned type);
void     webgl_delete_shader(webgl_ctx *gl, unsigned shader);
int      webgl_shader_source(webgl_ctx *gl, unsigned shader, const char *source);
int      webgl_compile_shader(webgl_ctx *gl, unsigned shader);
const char *webgl_shader_info(webgl_ctx *gl, unsigned shader);
const char *webgl_shader_source_text(webgl_ctx *gl, unsigned shader);
int      webgl_shader_compiled(webgl_ctx *gl, unsigned shader);
unsigned webgl_shader_type(webgl_ctx *gl, unsigned shader);

unsigned webgl_create_program(webgl_ctx *gl);
void     webgl_delete_program(webgl_ctx *gl, unsigned program);
int      webgl_attach_shader(webgl_ctx *gl, unsigned program, unsigned shader);
int      webgl_link_program(webgl_ctx *gl, unsigned program);
const char *webgl_program_info(webgl_ctx *gl, unsigned program);
int      webgl_program_linked(webgl_ctx *gl, unsigned program);
int      webgl_program_active_attribs(webgl_ctx *gl, unsigned program);
int      webgl_program_active_uniforms(webgl_ctx *gl, unsigned program);
int      webgl_program_shader(webgl_ctx *gl, unsigned program, int fragment);
int      webgl_get_active_attrib(webgl_ctx *gl, unsigned program, int index,
                                 const char **name, unsigned *type);
int      webgl_get_active_uniform(webgl_ctx *gl, unsigned program, int index,
                                  const char **name, unsigned *type, int *size);
int      webgl_use_program(webgl_ctx *gl, unsigned program);
int      webgl_get_attrib_location(webgl_ctx *gl, unsigned program, const char *name);
int      webgl_get_uniform_location(webgl_ctx *gl, unsigned program, const char *name);

unsigned webgl_create_buffer(webgl_ctx *gl);
void     webgl_delete_buffer(webgl_ctx *gl, unsigned buffer);
void     webgl_bind_buffer(webgl_ctx *gl, unsigned target, unsigned buffer);
void     webgl_buffer_data(webgl_ctx *gl, unsigned target, const void *data, size_t bytes, unsigned usage);
void     webgl_buffer_sub_data(webgl_ctx *gl, unsigned target, size_t offset, const void *data, size_t bytes);

unsigned webgl_create_texture(webgl_ctx *gl);
void     webgl_delete_texture(webgl_ctx *gl, unsigned texture);
void     webgl_bind_texture(webgl_ctx *gl, unsigned target, unsigned texture);
void     webgl_active_texture(webgl_ctx *gl, unsigned unit);

/* --- framebuffer / render-to-texture（阶段64） --- */
unsigned webgl_create_framebuffer(webgl_ctx *gl);
void     webgl_delete_framebuffer(webgl_ctx *gl, unsigned framebuffer);
void     webgl_bind_framebuffer(webgl_ctx *gl, unsigned target, unsigned framebuffer);
int      webgl_framebuffer_texture2d(webgl_ctx *gl, unsigned target, unsigned attachment,
                                     unsigned textarget, unsigned texture, int level);
unsigned webgl_check_framebuffer_status(webgl_ctx *gl, unsigned target);

void webgl_enable_vertex_attrib(webgl_ctx *gl, unsigned index, int enabled);
void webgl_vertex_attrib_pointer(webgl_ctx *gl, unsigned index, int size, unsigned type, int normalized,
                                 int stride, size_t offset);

void webgl_uniform_matrix4(webgl_ctx *gl, unsigned program, int location, int transpose, const float *v);
void webgl_uniform_matrix3(webgl_ctx *gl, unsigned program, int location, int transpose, const float *v);
void webgl_uniform_matrix2(webgl_ctx *gl, unsigned program, int location, int transpose, const float *v);
void webgl_uniform4(webgl_ctx *gl, unsigned program, int location, const float *v);
void webgl_uniform3(webgl_ctx *gl, unsigned program, int location, const float *v);
void webgl_uniform2(webgl_ctx *gl, unsigned program, int location, const float *v);
void webgl_uniform1f(webgl_ctx *gl, unsigned program, int location, float v);
void webgl_uniform1i(webgl_ctx *gl, unsigned program, int location, int v);
void webgl_uniform1fv(webgl_ctx *gl, unsigned program, int location, const float *v, int count);
void webgl_uniform1iv(webgl_ctx *gl, unsigned program, int location, const int *v, int count);

void webgl_draw_arrays(webgl_ctx *gl, unsigned mode, int first, int count);
void webgl_draw_elements(webgl_ctx *gl, unsigned mode, int count, unsigned type, size_t offset);

/* --- 阶段67：WebGL2 Lite --- */
unsigned webgl_create_vertex_array(webgl_ctx *gl);
void     webgl_bind_vertex_array(webgl_ctx *gl, unsigned array);
void     webgl_delete_vertex_array(webgl_ctx *gl, unsigned array);
int      webgl_is_vertex_array(webgl_ctx *gl, unsigned array);
void     webgl_vertex_attrib_divisor(webgl_ctx *gl, unsigned index, unsigned divisor);
void     webgl_draw_arrays_instanced(webgl_ctx *gl, unsigned mode, int first, int count, int instances);
void     webgl_draw_elements_instanced(webgl_ctx *gl, unsigned mode, int count, unsigned type,
                                       size_t offset, int instances);
void     webgl_draw_buffers(webgl_ctx *gl, int count, const unsigned *bufs);
void     webgl_read_buffer(webgl_ctx *gl, unsigned mode);

unsigned webgl_create_renderbuffer(webgl_ctx *gl);
void     webgl_bind_renderbuffer(webgl_ctx *gl, unsigned target, unsigned renderbuffer);
void     webgl_delete_renderbuffer(webgl_ctx *gl, unsigned renderbuffer);
void     webgl_renderbuffer_storage(webgl_ctx *gl, unsigned target, unsigned internal_format, int w, int h);
void     webgl_framebuffer_renderbuffer(webgl_ctx *gl, unsigned target, unsigned attachment,
                                        unsigned renderbuffer_target, unsigned renderbuffer);

void     webgl_blit_framebuffer(webgl_ctx *gl, int sx0, int sy0, int sx1, int sy1,
                                int dx0, int dy0, int dx1, int dy1, unsigned mask, unsigned filter);
void     webgl_clear_buffer_fv(webgl_ctx *gl, unsigned buffer, int drawbuffer, const float *v);
void     webgl_clear_buffer_iv(webgl_ctx *gl, unsigned buffer, int drawbuffer, const int *v);
void     webgl_clear_buffer_uiv(webgl_ctx *gl, unsigned buffer, int drawbuffer, const unsigned *v);
void     webgl_clear_buffer_fi(webgl_ctx *gl, unsigned buffer, int drawbuffer, float depth, int stencil);

/* --- 状态 --- */
void webgl_viewport(webgl_ctx *gl, int x, int y, int w, int h);
void webgl_clear_color(webgl_ctx *gl, float r, float g, float b, float a);
void webgl_clear(webgl_ctx *gl, unsigned mask);
void webgl_enable(webgl_ctx *gl, unsigned cap, int enabled);
void webgl_depth_func(webgl_ctx *gl, unsigned func);
void webgl_blend_func(webgl_ctx *gl, unsigned src, unsigned dst);
void webgl_blend_func_separate(webgl_ctx *gl, unsigned src_rgb, unsigned dst_rgb, unsigned src_a, unsigned dst_a);
void webgl_blend_equation(webgl_ctx *gl, unsigned mode);
void webgl_blend_equation_separate(webgl_ctx *gl, unsigned mode_rgb, unsigned mode_alpha);
void webgl_clear_depth(webgl_ctx *gl, float depth);
void webgl_clear_stencil(webgl_ctx *gl, int value);
void webgl_stencil_mask(webgl_ctx *gl, unsigned mask);
void webgl_stencil_func(webgl_ctx *gl, unsigned func, int ref, unsigned mask);
void webgl_stencil_op(webgl_ctx *gl, unsigned sfail, unsigned dpfail, unsigned dppass);
void webgl_depth_range(webgl_ctx *gl, float near_val, float far_val);
void webgl_cull_face(webgl_ctx *gl, unsigned mode);
void webgl_front_face(webgl_ctx *gl, unsigned mode);
void webgl_color_mask(webgl_ctx *gl, int r, int g, int b, int a);
void webgl_depth_mask(webgl_ctx *gl, int flag);
void webgl_line_width(webgl_ctx *gl, float width);
void webgl_polygon_offset(webgl_ctx *gl, float factor, float units);
void webgl_scissor(webgl_ctx *gl, int x, int y, int w, int h);
void webgl_pixel_storei(webgl_ctx *gl, unsigned pname, int value);
unsigned webgl_get_error(webgl_ctx *gl);
int webgl_get_parameter_int(webgl_ctx *gl, unsigned pname, int fallback);
int webgl_get_parameter_array(webgl_ctx *gl, unsigned pname, float *out, int max);
const char *webgl_get_string(webgl_ctx *gl, unsigned pname);

void webgl_read_pixels(webgl_ctx *gl, int x, int y, int w, int h, unsigned format, unsigned type, void *out);
void webgl_tex_image2d(webgl_ctx *gl, unsigned target, int level, int internal_format, int w, int h, int border,
                       unsigned format, unsigned type, const void *data);
void webgl_tex_image2d_canvas(webgl_ctx *gl, unsigned target, int level, int internal_format,
                              int w, int h, int border, unsigned format, unsigned type,
                              const unsigned char *rgba);
void webgl_tex_sub_image2d(webgl_ctx *gl, unsigned target, int level, int x, int y, int w, int h,
                           unsigned format, unsigned type, const void *data);
void webgl_tex_sub_image2d_canvas(webgl_ctx *gl, unsigned target, int level, int x, int y,
                                  int src_w, int src_h, unsigned format, unsigned type,
                                  const unsigned char *rgba);
void webgl_tex_parameteri(webgl_ctx *gl, unsigned target, unsigned pname, int value);
void webgl_generate_mipmap(webgl_ctx *gl, unsigned target);

/* --- 阶段67：WebGL2 纹理/缓冲 --- */
void webgl_tex_storage2d(webgl_ctx *gl, unsigned target, int levels, unsigned internal_format, int w, int h);
void webgl_tex_storage3d(webgl_ctx *gl, unsigned target, int levels, unsigned internal_format,
                         int w, int h, int d);
void webgl_tex_image3d(webgl_ctx *gl, unsigned target, int level, unsigned internal_format,
                       int w, int h, int d, int border, unsigned format, unsigned type, const void *data);
void webgl_tex_sub_image3d(webgl_ctx *gl, unsigned target, int level, int x, int y, int z,
                           int w, int h, int d, unsigned format, unsigned type, const void *data);
int  webgl_get_buffer_sub_data(webgl_ctx *gl, unsigned target, size_t offset, void *out, size_t bytes);

} /* namespace mini_ele */

#endif /* WEBGLANCE_WEBGL_HOST_H */
