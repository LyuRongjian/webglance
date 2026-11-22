/*
 * glsl_eval.h —— 受限 GLSL ES 1.0 解释器
 *
 * 只接教学/演示页常见的 shader 形状：
 *   attribute/uniform/varying/const + void main()
 *   float/vec2/vec3/vec4/mat2/mat3/mat4/sampler2D
 *   四则、swizzle、构造器、texture2D、mix/clamp/step 等简单内置
 *   if/else、for/while/do、简单自定义函数、局部变量、赋值
 *   fragment 侧 gl_FragCoord / gl_FrontFacing
 *
 * 不接：数组、结构体、纹理数组、递归、out/inout 参数、复杂控制流。
 * 这个模块不依赖 PortableGL，宿主负责把 attribute/uniform/varying 的布局喂进来。
 */
#ifndef MINI_ELE_GLSL_EVAL_H
#define MINI_ELE_GLSL_EVAL_H

#include <string>
#include <vector>

namespace mini_ele
{

struct GlslAttrDesc
{
    std::string name;
    std::string type;
    int         location = -1;
};

struct GlslUniformDesc
{
    std::string name;
    std::string type;
    int         offset = -1;
    int         size   = 0;
};

struct GlslVaryingDesc
{
    std::string name;
    std::string type;
    int         offset = -1; /* 在 fs_input / vs_output 里的 float 下标 */
    int         floats = 0;  /* 这个 varying 占几个 float */
};

struct GlslProgram;

/* 采样回调：unit 是纹理单元，u/v 是纹理坐标，out 返回 RGBA。 */
using GlslSampleFn = void (*)(void *user, int unit, float u, float v, float out[4]);

/* cube 采样回调：dir 是三维方向，宿主自己选面并算 uv。 */
using GlslSampleCubeFn = void (*)(void *user, int unit, const float dir[3], float out[4]);

/* 把 ES 3.x 源码压成解释器认识的形状（见实现注释）。 */
std::string glsl_es3_normalize(const std::string &src, bool is_vertex);

/*
 * 编译 vertex + fragment。成功返回非空，并填 out_varyings。
 * 失败返回 nullptr，info 写原因。
 */
GlslProgram *glsl_compile(const std::string &vertex_src,
                          const std::string &fragment_src,
                          const std::vector<GlslAttrDesc> &attrs,
                          const std::vector<GlslUniformDesc> &uniforms,
                          std::vector<GlslVaryingDesc> *out_varyings,
                          std::string *info);

void glsl_free(GlslProgram *p);

int glsl_varying_floats(const GlslProgram *p);
int glsl_uses_discard(const GlslProgram *p);
/* Fragment shader assigns gl_FragDepth: depth test must run after shading. */
int glsl_uses_fragdepth(const GlslProgram *p);
/* gl_PointCoord for the current point fragment (normalized, origin bottom-left). */
void glsl_set_point_coord(GlslProgram *p, float u, float v);
/* Read back the values written by the last run of the stage (for late-z / point size). */
int glsl_last_frag_depth(const GlslProgram *p, float *out);
int glsl_last_point_size(const GlslProgram *p, float *out);

/*
 * attribs 指向 pgl_vec4 数组的第一个 float，每个 attribute 固定 4 个 float。
 * uniform_data 指向宿主 webgl_uniforms::data[]，按 GlslUniformDesc.offset 读取。
 * 返回 0 表示运行时求值失败（错误可从 glsl_last_error 拿）。
 */
int glsl_run_vertex(GlslProgram *p, const float *attribs, const float *uniform_data,
                    float *varyings_out, float out_position[4]);

/*
 * Draw boundary. Call once before the first fragment of a draw: uniform-fed
 * globals are then initialised once per draw instead of once per sample, and
 * only the varying-fed ones are refreshed per sample. A caller that never
 * calls this keeps the older per-sample behaviour.
 */
void glsl_fs_begin_draw(GlslProgram *p);

int glsl_run_fragment(GlslProgram *p, const float *varyings_in, const float *uniform_data,
                      const float frag_coord[4], int front_facing,
                      GlslSampleFn sample, void *sample_user, int *out_discarded,
                      float out_color[4]);

int glsl_run_fragment_cube(GlslProgram *p, const float *varyings_in, const float *uniform_data,
                           const float frag_coord[4], int front_facing,
                           GlslSampleFn sample, void *sample_user,
                           GlslSampleCubeFn sample_cube, void *sample_cube_user,
                           int *out_discarded, float out_color[4]);

const char *glsl_last_error(const GlslProgram *p);

} /* namespace mini_ele */

#endif /* MINI_ELE_GLSL_EVAL_H */
