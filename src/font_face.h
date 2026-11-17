#ifndef WEBGLANCE_FONT_FACE_H
#define WEBGLANCE_FONT_FACE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 阶段25：@font-face 的最小实现。
 * 只认 `src: url(data:...;base64,...)`（页面内联字体），支持 ttf/otf 与 woff。
 * 外部 url、woff2（要 Brotli）都不在范围内，遇到会打一条 stderr 并跳过。
 *
 * 用法：CSS 文本一到手就调 font_face_scan_css()；渲染层按 family 查
 * font_face_lookup()。登记会推进 generation，页面缓存靠它失效。 */

/* 扫描一段 CSS（可以是 <style> 的全文，也可以是整份 .css）。
 * 返回本次新登记的字体条数（重复登记同一 family 会覆盖）。 */
int font_face_scan_css(const char *css, size_t len);

/* 按 family 名取字节。命中返回 1，并把 bytes/len 写出（字节归本模块所有，
 * 页面存活期间一直有效）；未命中返回 0。family 大小写与引号不敏感。 */
int font_face_lookup(const char *family, const unsigned char **bytes, int *len);

/* 每次有新登记就 +1；页面把它并进字体缓存的键。 */
int font_face_generation(void);

/* 全部清掉（页面销毁时调；清了之后 handle 全部失效）。 */
void font_face_clear(void);

/* 诊断计数：登记了几个、跳过几个（外部 url / woff2 / 解码失败）。 */
void font_face_stats(int *registered, int *skipped);

#ifdef __cplusplus
}
#endif

#endif /* WEBGLANCE_FONT_FACE_H */
