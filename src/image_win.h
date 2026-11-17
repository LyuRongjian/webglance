#ifndef WEBGLANCE_IMAGE_WIN_H
#define WEBGLANCE_IMAGE_WIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* 用 Windows Imaging Component 解码内存里的图片（JPEG/PNG/WebP/GIF/BMP...，取决于系统
 * 已装的 WIC 编解码器）。成功返回 0，rgba 为 RGBA8、由 free() 释放；失败返回 -1。 */
int mini_ele_wic_decode(const unsigned char *bytes, int len, unsigned char **rgba, int *w, int *h);

#ifdef __cplusplus
}
#endif

#endif /* WEBGLANCE_IMAGE_WIN_H */
