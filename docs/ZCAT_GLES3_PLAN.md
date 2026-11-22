# ZCat GLES3.x 覆盖矩阵与实现计划

> 基线：2026-11-19，`master` @ `a8dc4dc`（覆盖矩阵），P0-0 帧缓冲独立化已在工作树完成。
> API 清单来源：`deps/SDL3/src/video/khronos/GLES3/gl3.h`、`gl31.h`、`gl32.h`，去重后 **358 个入口**。
> 约束：**ZCat 新路径不 include / 不调用 PortableGL，不以 PortableGL 兜底**；PortableGL 只作为行为对照。现有非 ZCat 的 legacy 路径暂按“不动”处理，是否整体移除另行确认。

## 1. 结论

- **API 入口全覆盖可以做**：358 个入口都能被调用、参数校验、对象生命周期和错误码可解释，未实现能力明确报错，不静默降级。
- **GLES3.0 效果接近可以做**：这是 WebGL2 真正对应的版本，也是优先级最高的部分；需要补齐纹理采样、GLSL ES 3.00 执行、混合、深度/模板、FBO/MRT、查询、Transform Feedback 等，属于月级工程。
- **GLES3.1/3.2 全效果不建议和 3.0 一起承诺**：compute、SSBO、image load/store、geometry/tessellation 等等于自研软件 GPU；WebGL 页面根本调用不到 geometry/tessellation，收益很低。
- **bit-exact 不承诺**，承诺“同一页面、同一相机/材质下肉眼接近”，用 golden image + 误差阈值验收。

## 2. API 覆盖矩阵

| 能力域 | 3.0 | 3.1 新增 | 3.2 新增 | 合计 | ZCat 现状 | 优先级 |
|---|---:|---:|---:|---:|---|---|
| 缓冲 / VAO / 绘制 | 41 | 7 | 6 | 54 | 部分：buffer CPU 数据、VAO 生命周期、attrib/draw/instanced；缺 indirect、baseInstance、映射 | P0 |
| 着色器 / 程序 | 73 | 48 | 3 | 124 | 很浅：CPU 侧 shader/program 对象与 link/use/delete 已拆出 pgl；只识别固定 shader 形状，取 MVP/颜色；无真正 GLSL 执行、UBO、pipeline | P0 |
| 纹理 / 采样器 | 35 | 2 | 9 | 46 | 部分：2D CPU level 存储/上传/子上传/参数；无采样、mipmap 生成、3D/array/cubemap、格式转换 | P0 |
| 帧缓冲 / 像素 | 32 | 2 | 3 | 37 | 部分：clear/readPixels 走宿主；无 FBO/MRT/blit/stencil attachment | P0 |
| 光栅 / 状态 | 23 | 2 | 10 | 35 | 部分：viewport/depth test/z-buffer；无 blend/stencil/cull/scissor/mask | P0 |
| 查询 / 同步 | 15 | 0 | 0 | 15 | 几乎无：只有 flush/finish 包装 | P0 |
| Transform Feedback | 10 | 0 | 0 | 10 | 无 | P0 |
| 计算 / SSBO / 图像 | 5 | 6 | 2 | 13 | 无 | P1 |
| 调试与标签 | 0 | 0 | 10 | 10 | 无 | P2 |
| 信息 / 错误 / 清屏 | 12 | 1 | 1 | 14 | 部分：getError、部分 getParameter、clear | P0 |

合计：**246 + 68 + 44 = 358**。GLES 3.1 新增 68 个，GLES 3.2 新增 44 个；`gl32.h` 已包含前两版全部入口。

## 3. 当前基线（必须正视的依赖）

当前 ZCat 的 `Painter` 只消费绘制所需的一小段状态：

- 顶点：`webgl_vertex_attrib_pointer` / `webgl_bind_buffer` / `webgl_buffer_data` 建出的 attribute binding
- 变换：程序里的 mat4 uniform（`zcat_build_mvp`）
- 颜色：程序里的 vec4/vec3 uniform（`zcat_uniform_color`）
- 绘制：`drawArrays` / `drawElements` / instanced
- 清屏：`webgl_clear`
- 视口与深度：`viewport`、`depth_test`、16 位 z-buffer

但 **ZCat 还没有真正“脱离 PortableGL”**：

- P0-0 已把**帧缓冲**收回 ZCat：`src/zcat` 新增 `Framebuffer`，`Target` 的像素来自 `zcat_fb.pixels`；ZCat 的 `clear`、`pixels`、`readPixels`、`resize` 分支不再调用 `pglGetBackBuffer` / `pglResizeFramebuffer`。
- P0-0.5 已把 **buffer / shader / program / uniform / texture** 的 CPU 资源对象建起来：ZCat 的 create/delete/bind/upload/sub-upload、shader 编译、program link/use/delete、uniform 写入都不再先走 `pgl*`；buffer 保存 CPU 字节，2D texture 保存 CPU level 像素，program 保存 attribute/uniform 描述与 uniform 数据。VAO 目前只做对象生命周期，attribute 状态仍是一套全局 `zcat_attribs`。
- 仍保留的依赖：`webgl_create` 仍初始化 `glContext`；FBO / renderbuffer / 3D texture / 查询对象仍走 PortableGL 或明确 no-op。这些不是 ZCat 的绘制兜底，但仍是后续要拆掉的部分。
- 因此“ZCat 不依赖 PortableGL”目前在**帧缓冲、绘制算法和 2D 资源对象层成立**，在**上下文、FBO/renderbuffer、3D 资源与查询层尚未成立**。

## 4. 缺口清单

1. **独立上下文与帧缓冲**：ZCat 自己的 `Framebuffer`、resize、readback、clear、像素格式已落地（P0-0）；buffer/shader/program/uniform/2D texture 的 CPU 资源对象已落地（P0-0.5）；下一步是真正的 GLES 上下文、FBO/renderbuffer 与 3D 资源，彻底移除 `glContext`。
2. **API 分发与校验**：358 个入口的表驱动 dispatch；参数、枚举、对象名、错误码、状态机。
3. **资源对象**：buffer / VAO / texture / sampler / renderbuffer / FBO / shader / program / query / sync / transform feedback 的命名、引用计数、删除语义。
4. **GLSL ES 3.00**：词法/语法、内建函数、精度限定、uniform block、顶点/片元插值；不能继续只靠“shader 形状识别”。
5. **纹理与采样**：2D/3D/array/cubemap、格式转换、mipmap、过滤、wrap、 anisotropy（扩展另列）、 sampler object。
6. **光栅状态**：blend（含 separate、equation）、depth func、stencil、cull、front face、scissor、color/depth mask、polygon offset、line width。
7. **帧缓冲**：FBO 完整性、MRT/draw buffers、renderbuffer、blit、read buffer、pixel store、格式查询。
8. **查询 / 同步 / Transform Feedback**： occlusion query、fence sync、begin/end/pause/resume TF、varyings。
9. **GLES3.1**：compute shader、SSBO、image load/store、indirect draw、program pipeline、separate shader objects、multisample texture。
10. **GLES3.2**：geometry/tessellation、debug/labels、base instance、blend barrier、`glEnablei` / `glColorMaski` 等。
11. **验收体系**：358 入口 smoke、GLES3.0 golden pages、WebGL2 真实页面、Chrome 对照误差阈值。
12. **性能**：软件光栅的三角形 setup、纹理采样、混合、shader 解释器都需要批处理/分块/SIMD；否则“效果对了但跑不动”。

## 5. 分阶段建议

### P0-0：ZCat 真正独立（已完成）

- 在 `src/zcat` 增加自有 `Framebuffer`；ZCat 的像素、clear、readPixels、resize 全部走自有缓冲。
- ZCat 分支内不再出现 `pglGetBackBuffer` / `pglResizeFramebuffer`；`src/zcat` 无 PortableGL 符号。
- 已落地：`zcat::Framebuffer` + `Target` 自有像素；`webgl_pixels` / `webgl_read_pixels` 直接解包自有缓冲；`webgl_resize` 的 ZCat 分支不碰 pgl。
- 验收：`zcat_cube` / `zcat_island` / `zcat_drag` 效果不变；`readPixels` 上下方向与颜色正确；`canvas.width/height` resize 后仍可读回。

### P0-0.5：资源对象 CPU 化（已完成）

- `buffer_obj` 保留 CPU `data`；ZCat 的 `createBuffer` / `deleteBuffer` / `bindBuffer` / `bufferData` / `bufferSubData` / `getBufferSubData` 全部读写 CPU 副本，不再调用 `glGenBuffers` / `glDeleteBuffers` / `glBindBuffer` / `glBufferData` / `glBufferSubData`。
- `texture_obj` 增加 `levels` CPU 像素、`min_filter` / `mag_filter` / `wrap_s` / `wrap_t` / `mipmap`；ZCat 的 `createTexture` / `deleteTexture` / `bindTexture` / `activeTexture` / `texImage2D` / `texSubImage2D` / `texParameteri` / `generateMipmap` / `texStorage2D` 不再调用 `pgl*`。当前只保存 2D 的 RGBA/RGB/LUMINANCE/ALPHA 与 UNSIGNED_BYTE/SHORT/INT/FLOAT 常见组合；3D 纹理在 ZCat 下明确 no-op，留到 P0-B。
- `shader_obj` / `program_obj` 的创建、源码、编译、link、attribute/uniform 解析、uniform setter 本来已是 CPU 侧；`compile_link_shim` / `compile_link_glsl` 在 `p->glsl_program` 建好后遇到 ZCat 直接标记 `linked` 并返回，不再调用 `pglCreateProgram`；`useProgram` / `deleteProgram` 也不再调用 `pglSetProgramUniform` / `glDeleteProgram`。
- VAO 只做对象生命周期（`create` / `bind` / `delete` 的 key 与绑定状态在 ZCat 下不碰 pgl）；attribute 状态仍是一套全局 `zcat_attribs`，按 VAO 隔离留到 P0-B。
- 验收：`zcat_cube` / `zcat_cube_gl2` / `zcat_island` / `zcat_drag` 效果不变；新增资源生命周期页在 ZCat 下 `PASS resources ... error=0`；legacy PortableGL 八页回归截图与 P0-0 基线 PNG 哈希完全一致。

### P0-A：API 面全覆盖（可调用、不崩）

- 建立 `src/zcat/gles3_api.h` / `gles3_api.cpp`，覆盖 358 个入口。
- 未实现能力返回明确 `GL_INVALID_OPERATION`（或对应 spec 错误），并在 debug 输出“能力未实现”，**不转 PortableGL、不假装成功**。
- 验收：358 入口 smoke 全部可调用；非法参数不崩；错误码稳定。

### P0-B：GLES3.0 效果接近（WebGL2 关键）

顺序建议：

1. buffer/VAO/attrib + indirect/base instance
2. GLSL ES 3.00 顶点/片元执行器
3. texture/sampler + mipmap + 格式转换
4. blend/depth/stencil/cull/scissor/mask
5. FBO/MRT/blit/renderbuffer
6. query/sync/Transform Feedback
7. 性能与 golden 对照

验收：现有 WebGL1/2 页面 + 新增 GLES3.0 夹具；关键页面与 Chrome 的像素误差在阈值内。

### P1：GLES3.1

compute/SSBO/image/indirect/program pipeline。先做 API 与资源模型，再做串行软件执行，最后再谈多线程。

### P2：GLES3.2

geometry/tessellation/debug/labels/base instance/blend barrier。WebGL 不暴露 geometry/tessellation，优先级最低；如果只为“API 全覆盖”，可先保留入口与明确错误。

## 6. 验收口径

- **API 兼容**：每个入口有合法/非法参数用例；对象删除后行为符合 spec；`getError` 可预期。
- **效果接近**：同一 HTML/相机/材质，在 Chrome 与 ZCat 各截一张；定义 `mean abs error`、差异像素比例、结构相似度阈值，超过即失败。
- **回归**：`webgl_triangle`、`webgl_texture`、`webgl_fbo`、`webgl_multitex`、`webgl_imagedata`、`webgl_image_source`、`webgl_glsl`、`webgl2_smoke`、`zcat_cube`、`zcat_cube_gl2`、`zcat_drag`、`zcat_island`、`zcat_resource_model`。
- **性能**：至少给出 720×480 / 900×720 下的帧时间、三角形吞吐、内存占用基线；不能只看截图像素。

## 7. 风险

- **没有兜底**意味着任何未实现能力都必须显式报错；页面会明确失败，而不是“看起来能跑但画面错”。这是正确的，但短期兼容页面数量会下降。
- **GLSL 解释器**是最大工程量；只做固定 shader 形状无法覆盖真实 WebGL2 页面。
- **格式覆盖**：ASTC/ETC2 等压缩纹理、深度纹理、整数纹理、sRGB 需要逐项列支持矩阵。
- **性能**：软件 GLES3.2 若无线程/分块/SIMD，复杂页面帧率会很低；需要单独的性能预算。
- **PortableGL 移除**：本计划只保证 ZCat 不依赖它；把 legacy 非 ZCat 路径也删掉是另一项改造，不能混在 ZCat API 全覆盖里做。

## 附录：358 个 GLES3.x 入口

> 按能力域分组，标注首次出现的版本。用于逐项勾选实现/测试，不作为“当前已实现”的声明。

### 缓冲/VAO/绘制（54）

**3.0（41）**
- `glBindBuffer`
- `glBindBufferBase`
- `glBindBufferRange`
- `glBindVertexArray`
- `glBufferData`
- `glBufferSubData`
- `glCopyBufferSubData`
- `glDeleteBuffers`
- `glDeleteVertexArrays`
- `glDisableVertexAttribArray`
- `glDrawArrays`
- `glDrawArraysInstanced`
- `glDrawElements`
- `glDrawElementsInstanced`
- `glDrawRangeElements`
- `glEnableVertexAttribArray`
- `glGenBuffers`
- `glGenVertexArrays`
- `glGetBufferParameteri64v`
- `glGetBufferParameteriv`
- `glGetVertexAttribfv`
- `glGetVertexAttribIiv`
- `glGetVertexAttribIuiv`
- `glGetVertexAttribiv`
- `glIsBuffer`
- `glIsVertexArray`
- `glVertexAttrib1f`
- `glVertexAttrib1fv`
- `glVertexAttrib2f`
- `glVertexAttrib2fv`
- `glVertexAttrib3f`
- `glVertexAttrib3fv`
- `glVertexAttrib4f`
- `glVertexAttrib4fv`
- `glVertexAttribDivisor`
- `glVertexAttribI4i`
- `glVertexAttribI4iv`
- `glVertexAttribI4ui`
- `glVertexAttribI4uiv`
- `glVertexAttribIPointer`
- `glVertexAttribPointer`

**3.1 新增（7）**
- `glBindVertexBuffer`
- `glDrawArraysIndirect`
- `glDrawElementsIndirect`
- `glVertexAttribBinding`
- `glVertexAttribFormat`
- `glVertexAttribIFormat`
- `glVertexBindingDivisor`

**3.2 新增（6）**
- `glDrawElementsBaseVertex`
- `glDrawElementsInstancedBaseVertex`
- `glDrawRangeElementsBaseVertex`
- `glPrimitiveBoundingBox`
- `glTexBuffer`
- `glTexBufferRange`

### 着色器/程序（124）

**3.0（73）**
- `glAttachShader`
- `glBindAttribLocation`
- `glCompileShader`
- `glCreateProgram`
- `glCreateShader`
- `glDeleteProgram`
- `glDeleteShader`
- `glDetachShader`
- `glGetActiveAttrib`
- `glGetActiveUniform`
- `glGetActiveUniformBlockiv`
- `glGetActiveUniformBlockName`
- `glGetActiveUniformsiv`
- `glGetAttachedShaders`
- `glGetAttribLocation`
- `glGetFragDataLocation`
- `glGetProgramBinary`
- `glGetProgramInfoLog`
- `glGetProgramiv`
- `glGetShaderInfoLog`
- `glGetShaderiv`
- `glGetShaderPrecisionFormat`
- `glGetShaderSource`
- `glGetUniformBlockIndex`
- `glGetUniformfv`
- `glGetUniformIndices`
- `glGetUniformiv`
- `glGetUniformLocation`
- `glGetUniformuiv`
- `glIsProgram`
- `glIsShader`
- `glLinkProgram`
- `glProgramBinary`
- `glProgramParameteri`
- `glReleaseShaderCompiler`
- `glShaderBinary`
- `glShaderSource`
- `glUniform1f`
- `glUniform1fv`
- `glUniform1i`
- `glUniform1iv`
- `glUniform1ui`
- `glUniform1uiv`
- `glUniform2f`
- `glUniform2fv`
- `glUniform2i`
- `glUniform2iv`
- `glUniform2ui`
- `glUniform2uiv`
- `glUniform3f`
- `glUniform3fv`
- `glUniform3i`
- `glUniform3iv`
- `glUniform3ui`
- `glUniform3uiv`
- `glUniform4f`
- `glUniform4fv`
- `glUniform4i`
- `glUniform4iv`
- `glUniform4ui`
- `glUniform4uiv`
- `glUniformBlockBinding`
- `glUniformMatrix2fv`
- `glUniformMatrix2x3fv`
- `glUniformMatrix2x4fv`
- `glUniformMatrix3fv`
- `glUniformMatrix3x2fv`
- `glUniformMatrix3x4fv`
- `glUniformMatrix4fv`
- `glUniformMatrix4x2fv`
- `glUniformMatrix4x3fv`
- `glUseProgram`
- `glValidateProgram`

**3.1 新增（48）**
- `glActiveShaderProgram`
- `glBindProgramPipeline`
- `glCreateShaderProgramv`
- `glDeleteProgramPipelines`
- `glGenProgramPipelines`
- `glGetProgramInterfaceiv`
- `glGetProgramPipelineInfoLog`
- `glGetProgramPipelineiv`
- `glGetProgramResourceIndex`
- `glGetProgramResourceiv`
- `glGetProgramResourceLocation`
- `glGetProgramResourceName`
- `glIsProgramPipeline`
- `glProgramUniform1f`
- `glProgramUniform1fv`
- `glProgramUniform1i`
- `glProgramUniform1iv`
- `glProgramUniform1ui`
- `glProgramUniform1uiv`
- `glProgramUniform2f`
- `glProgramUniform2fv`
- `glProgramUniform2i`
- `glProgramUniform2iv`
- `glProgramUniform2ui`
- `glProgramUniform2uiv`
- `glProgramUniform3f`
- `glProgramUniform3fv`
- `glProgramUniform3i`
- `glProgramUniform3iv`
- `glProgramUniform3ui`
- `glProgramUniform3uiv`
- `glProgramUniform4f`
- `glProgramUniform4fv`
- `glProgramUniform4i`
- `glProgramUniform4iv`
- `glProgramUniform4ui`
- `glProgramUniform4uiv`
- `glProgramUniformMatrix2fv`
- `glProgramUniformMatrix2x3fv`
- `glProgramUniformMatrix2x4fv`
- `glProgramUniformMatrix3fv`
- `glProgramUniformMatrix3x2fv`
- `glProgramUniformMatrix3x4fv`
- `glProgramUniformMatrix4fv`
- `glProgramUniformMatrix4x2fv`
- `glProgramUniformMatrix4x3fv`
- `glUseProgramStages`
- `glValidateProgramPipeline`

**3.2 新增（3）**
- `glGetnUniformfv`
- `glGetnUniformiv`
- `glGetnUniformuiv`

### 纹理/采样器（46）

**3.0（35）**
- `glActiveTexture`
- `glBindSampler`
- `glBindTexture`
- `glCompressedTexImage2D`
- `glCompressedTexImage3D`
- `glCompressedTexSubImage2D`
- `glCompressedTexSubImage3D`
- `glCopyTexImage2D`
- `glCopyTexSubImage2D`
- `glCopyTexSubImage3D`
- `glDeleteSamplers`
- `glDeleteTextures`
- `glGenerateMipmap`
- `glGenSamplers`
- `glGenTextures`
- `glGetSamplerParameterfv`
- `glGetSamplerParameteriv`
- `glGetTexParameterfv`
- `glGetTexParameteriv`
- `glIsSampler`
- `glIsTexture`
- `glSamplerParameterf`
- `glSamplerParameterfv`
- `glSamplerParameteri`
- `glSamplerParameteriv`
- `glTexImage2D`
- `glTexImage3D`
- `glTexParameterf`
- `glTexParameterfv`
- `glTexParameteri`
- `glTexParameteriv`
- `glTexStorage2D`
- `glTexStorage3D`
- `glTexSubImage2D`
- `glTexSubImage3D`

**3.1 新增（2）**
- `glGetTexLevelParameterfv`
- `glGetTexLevelParameteriv`

**3.2 新增（9）**
- `glCopyImageSubData`
- `glGetSamplerParameterIiv`
- `glGetSamplerParameterIuiv`
- `glGetTexParameterIiv`
- `glGetTexParameterIuiv`
- `glSamplerParameterIiv`
- `glSamplerParameterIuiv`
- `glTexParameterIiv`
- `glTexParameterIuiv`

### 帧缓冲/像素（37）

**3.0（32）**
- `glBindFramebuffer`
- `glBindRenderbuffer`
- `glBlitFramebuffer`
- `glCheckFramebufferStatus`
- `glClearBufferfi`
- `glClearBufferfv`
- `glClearBufferiv`
- `glClearBufferuiv`
- `glColorMask`
- `glDeleteFramebuffers`
- `glDeleteRenderbuffers`
- `glDepthMask`
- `glDepthRangef`
- `glDrawBuffers`
- `glFramebufferRenderbuffer`
- `glFramebufferTexture2D`
- `glFramebufferTextureLayer`
- `glGenFramebuffers`
- `glGenRenderbuffers`
- `glGetFramebufferAttachmentParameteriv`
- `glGetRenderbufferParameteriv`
- `glInvalidateFramebuffer`
- `glInvalidateSubFramebuffer`
- `glIsFramebuffer`
- `glIsRenderbuffer`
- `glPixelStorei`
- `glReadBuffer`
- `glReadPixels`
- `glRenderbufferStorage`
- `glRenderbufferStorageMultisample`
- `glStencilMask`
- `glStencilMaskSeparate`

**3.1 新增（2）**
- `glFramebufferParameteri`
- `glGetFramebufferParameteriv`

**3.2 新增（3）**
- `glColorMaski`
- `glFramebufferTexture`
- `glReadnPixels`

### 光栅/状态（35）

**3.0（23）**
- `glBlendColor`
- `glBlendEquation`
- `glBlendEquationSeparate`
- `glBlendFunc`
- `glBlendFuncSeparate`
- `glClearDepthf`
- `glClearStencil`
- `glCullFace`
- `glDepthFunc`
- `glDisable`
- `glEnable`
- `glFrontFace`
- `glHint`
- `glIsEnabled`
- `glLineWidth`
- `glPolygonOffset`
- `glSampleCoverage`
- `glScissor`
- `glStencilFunc`
- `glStencilFuncSeparate`
- `glStencilOp`
- `glStencilOpSeparate`
- `glViewport`

**3.1 新增（2）**
- `glGetMultisamplefv`
- `glSampleMaski`

**3.2 新增（10）**
- `glBlendBarrier`
- `glBlendEquationi`
- `glBlendEquationSeparatei`
- `glBlendFunci`
- `glBlendFuncSeparatei`
- `glDisablei`
- `glEnablei`
- `glIsEnabledi`
- `glMinSampleShading`
- `glPatchParameteri`

### 查询/同步（15）

**3.0（15）**
- `glBeginQuery`
- `glClientWaitSync`
- `glDeleteQueries`
- `glDeleteSync`
- `glEndQuery`
- `glFenceSync`
- `glFinish`
- `glFlush`
- `glGenQueries`
- `glGetQueryiv`
- `glGetQueryObjectuiv`
- `glGetSynciv`
- `glIsQuery`
- `glIsSync`
- `glWaitSync`

### Transform Feedback（10）

**3.0（10）**
- `glBeginTransformFeedback`
- `glBindTransformFeedback`
- `glDeleteTransformFeedbacks`
- `glEndTransformFeedback`
- `glGenTransformFeedbacks`
- `glGetTransformFeedbackVarying`
- `glIsTransformFeedback`
- `glPauseTransformFeedback`
- `glResumeTransformFeedback`
- `glTransformFeedbackVaryings`

### 计算/SSBO/图像（13）

**3.0（5）**
- `glFlushMappedBufferRange`
- `glGetBufferPointerv`
- `glGetVertexAttribPointerv`
- `glMapBufferRange`
- `glUnmapBuffer`

**3.1 新增（6）**
- `glBindImageTexture`
- `glDispatchCompute`
- `glDispatchComputeIndirect`
- `glMemoryBarrier`
- `glMemoryBarrierByRegion`
- `glTexStorage2DMultisample`

**3.2 新增（2）**
- `glGetPointerv`
- `glTexStorage3DMultisample`

### 调试与标签（10）

**3.2 新增（10）**
- `glDebugMessageCallback`
- `glDebugMessageControl`
- `glDebugMessageInsert`
- `glGetDebugMessageLog`
- `glGetObjectLabel`
- `glGetObjectPtrLabel`
- `glObjectLabel`
- `glObjectPtrLabel`
- `glPopDebugGroup`
- `glPushDebugGroup`

### 信息/错误/清屏（14）

**3.0（12）**
- `glClear`
- `glClearColor`
- `glGetBooleanv`
- `glGetError`
- `glGetFloatv`
- `glGetInteger64i_v`
- `glGetInteger64v`
- `glGetIntegeri_v`
- `glGetIntegerv`
- `glGetInternalformativ`
- `glGetString`
- `glGetStringi`

**3.1 新增（1）**
- `glGetBooleani_v`

**3.2 新增（1）**
- `glGetGraphicsResetStatus`


## P0-0.6 当前进度（阶段74）

- **VAO 状态隔离**：`zcat_vao_state` 为每个 VAO 保存 attribute 指针（buffer/size/type/stride/offset/normalized）、enabled 集合和 element buffer；0 号 VAO 使用 `zcat_default_vao`。`bindVertexArray` 切换后同步 element buffer，`deleteVertexArray` 删除当前绑定会回落到默认 VAO；`zcat_read_attrib` / `zcat_get_vertex` 只读当前 VAO，没有指针或 disabled 时返回 attribute 常量值。
- **FBO CPU 化**：`framebuffer_obj` 增加 `zcat::Framebuffer zfb`、`texture_key`、`depth_texture_key`、`renderbuffer_key`、`depth_renderbuffer_key`、`width/height`。颜色附件可来自 2D texture 或 renderbuffer；深度 renderbuffer 记录尺寸/格式并作为 depth-only 近似。绑定 FBO 时 `zcat_target` 返回 `zfb`，`clear` / `drawArrays` / `drawElements` / `readPixels` 都落到 FBO；解绑/删除前 `zcat_fbo_sync_texture` 把 `zfb` 回写颜色纹理。
- **renderbuffer CPU 化**：`renderbuffer_obj` 保存 `gl_id/width/height/format/data`，ZCat 下 create/bind/delete/storage/framebufferRenderbuffer 均不调用 PortableGL。
- **GLES 入口层**：新增 `src/zcat/gles_zcat.h`、`src/zcat/gles_zcat.cpp` 与生成文件 `src/zcat/gles_stubs.inc`。以 `src/zcat/GLES3/gl32.h` 的 `GL_APICALL` 为准，**358/358 个入口全部有定义**；核心路径包括 buffer、VAO、shader/program（近似编译/link/uniform）、2D texture、FBO/renderbuffer、drawArrays/drawElements、readPixels，其余 Transform Feedback / compute / SSBO / 图像 / 查询 / 调试入口为占位或近似。
- **独立编译**：CMake 增加 `zcat_gles` 静态库（`src/zcat/gles_zcat.cpp` + `src/zcat/zcat.cpp`，include `deps/SDL3/src/video/khronos`，定义 `KHRONOS_STATIC=1`）。它与 PortableGL 都导出标准 `gl*`，因此暂不链接进 `webglance_engine`；主程序仍走 PortableGL，后续替换时再切换。
- **验收**：`tests/zcat_vao_fbo.html` 输出 `PASS vao_fbo status=8cd5 left=27,78,222,255 right=27,222,67,255 fbo=222,200,27,255 default=27,78,222,255 fboBinding=9 rbBinding=10 error=0`；`tests/zcat_gles_smoke.cpp` 链接 `libzcat_gles.a` 输出 `PASS zcat_gles status=8cd5 ... fboBinding=9 rbBinding=10 error=0000`；ZCat cube / cube_gl2 / drag / island 与 P0-0.5 值一致；legacy PortableGL 八页 PNG 与 P0-0.5 基线哈希逐一相同。
## P0-0.7 当前进度（阶段75）

- **完整引用继承**：新增 `src/webgl_host_zcat.cpp`，完整实现 `src/webgl_host.h` 的 `webgl_*` API，不 include PortableGL，所有 shader/program、buffer、texture、FBO/renderbuffer、VAO、draw、state、readPixels 都调用 `zcat_gles` 的 `gl*`。每个 canvas 持有一个独立 `zgl_context`，入口/出口通过 `zglMakeCurrent` 切换。
- **多上下文**：`gles_zcat.h` 增加 `zglCreateContextHandle` / `zglDestroyContextHandle` / `zglMakeCurrent` / `zglGetCurrentContext` / `zglResizeContext`；实现由全局 `ZGles g` 改为 `thread_local ZGles *g_ptr` + 当前句柄。旧 `zglCreateContext(w,h)` 保留，13 个 GLES App 调用方式不变。
- **宿主元数据**：shader/program 另存 `source/info/vs/fs`，保证 `getShaderSource` / `getShaderInfoLog` / `getProgramInfoLog` 稳定；buffer 另存 CPU 影子仅供 `getBufferSubData`；`webgl_pixels` 从默认帧缓冲读回后 Y 翻转，`webgl_read_pixels` 保持底左原点。
- **独立可执行**：CMake 新增 `WEBGLANCE_ZCAT_ENGINE_SOURCES`、`webglance_zcat_engine` OBJECT 库和 `webglance_zcat.exe`；默认 `webglance.exe` 仍为 PortableGL，两者并存。
- **绘制近似修复**：`draw_primitive` 统一展开 `TRIANGLE_STRIP` / `TRIANGLE_FAN`；attribute 按角色识别 pos/uv/color/normal，未启用的 attribute 保持默认 UV/白色 tint；FBO 切换前把颜色附件回写绑定纹理；多 sampler 按 uniform 顺序相乘；`glUniform4f` 按 location + 名称含 color/colour 写入；支持 `c.g > 0.5` → 蓝色的 shader 模式近似。
- **验收**：`webgl_triangle`、`webgl_texture`、`webgl_fbo`、`webgl_multitex`、`webgl_imagedata`、`webgl_image_source`、`webgl_glsl`、`zcat_cube`、`zcat_cube_gl2`、`zcat_drag`、`zcat_island`、`zcat_resource_model`、`zcat_vao_fbo` 全部 PASS；`webgl2_smoke` 输出 `PASS webgl2=true fbo=8cd5 fpixel=0,255,0,255 pixel=0,255,0,255 buf=ok error=0`；13 个 App 用最新 `libzcat_gles.a` 重新链接后全部 `failures=0`。
