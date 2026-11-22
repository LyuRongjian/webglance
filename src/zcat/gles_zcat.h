/*
 * gles_zcat.h —— 以 ZCat 为底的简化 GLES 2.0 / 3.x 软件实现。
 *
 * 这不是 Khronos 的一致性实现：覆盖入口，核心路径用 ZCat 近似出图，
 * 高级特性（TF / compute / SSBO / 图像 / 查询）只保证符号存在。
 *
 * 用法：
 *   zglCreateContext(w, h);
 *   ... gl* 调用 ...
 *   const unsigned char *rgba = zglGetPixels(&w, &h);
 *
 * 注意：本库与 PortableGL 都会导出标准 gl* 符号，二者不能链接进同一个
 * 可执行文件。当前主程序仍走 PortableGL；本库作为独立静态库编译与验收。
 */
#ifndef WEBGLANCE_ZCAT_GLES_H
#define WEBGLANCE_ZCAT_GLES_H

#include "GLES3/gl32.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 创建/销毁一个默认 32 位 RGBA 帧缓冲。返回 1 成功。 */
int  zglCreateContext(int width, int height);
void zglDestroyContext(void);
int  zglContextReady(void);

/* 多上下文句柄：WebGL 宿主每个 canvas 持有一个，不共享全局 GL 状态。
 * 句柄创建后不会自动成为 current，调用 zglMakeCurrent 切换。 */
typedef struct zgl_context zgl_context;
zgl_context *zglCreateContextHandle(int width, int height);
void         zglDestroyContextHandle(zgl_context *ctx);
void         zglMakeCurrent(zgl_context *ctx);
zgl_context *zglGetCurrentContext(void);
int          zglResizeContext(zgl_context *ctx, int width, int height);

int  zglGetWidth(void);
int  zglGetHeight(void);
/* 返回默认帧缓冲的 RGBA8 像素（自上而下），由库内持有。 */
const unsigned char *zglGetPixels(int *width, int *height);

#ifdef __cplusplus
}
#endif

#endif
