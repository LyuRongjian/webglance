#ifndef WEBGLANCE_FONT_FACE_H
#define WEBGLANCE_FONT_FACE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Phase 25/45: @font-face Minimum realization.
// Intraconnected data: with external URL (http/https, / / / / /)
// Format supports ttf/otf, woff with woff2.
// Usage: CSS Text transposed at hand font_face_scan_css() / font_face_scan_css_with_base();
// Render layer by family check font_face_lookup(). The registration will advance the creation, and the page cache will expire.
// 阶段25/45：@font-face 的最小实现。
// 支持 `src: url(...)` 的内联 data: 与外部 URL（http/https、file:///、相对路径），
// 格式支持 ttf/otf、woff 与 woff2。
// 用法：CSS 文本一到手就调 font_face_scan_css()/font_face_scan_css_with_base()；
// 渲染层按 family 查 font_face_lookup()。登记会推进 generation，页面缓存靠它失效。

// Scan a section of CSS (it can be the full text of<style>or the entire.css).
// Base_url is the document directory or CSS file URL, used to resolve relative url(...); if empty, only process
// Absolute URL and data: . Returns the number of newly registered fonts (duplicate registrations of the same family will be overwritten).
// 扫描一段 CSS（可以是 <style> 的全文，也可以是整份 .css）。
// base_url 是文档目录或 CSS 文件 URL，用来解析相对 url(...)；传空则只处理
// 绝对 URL 与 data:。返回本次新登记的字体条数（重复登记同一 family 会覆盖）。
int font_face_scan_css_with_base(const char *css, size_t len, const char *base_url);

// Compatible with old calls: Equivalent to base_url being empty.
// 兼容旧调用：等价于 base_url 为空。
int font_face_scan_css(const char *css, size_t len);

// Get bytes by family name. A hit returns 1 and writes out bytes/len (the bytes belong to this module,
// It remains valid for the duration of the page's existence); a miss returns 0. The family is not case-sensitive and does not require quotation marks.
// 按 family 名取字节。命中返回 1，并把 bytes/len 写出（字节归本模块所有，
// 页面存活期间一直有效）；未命中返回 0。family 大小写与引号不敏感。
int font_face_lookup(const char *family, const unsigned char **bytes, int *len);

// +1 for each new registration; the page incorporates it into the key of the font cache.
// 每次有新登记就 +1；页面把它并进字体缓存的键。
int font_face_generation(void);

// Clear all (called when the page is destroyed; after clearing, all handles become invalid).
// 全部清掉（页面销毁时调；清了之后 handle 全部失效）。
void font_face_clear(void);

// Diagnostic count: Number of registered, number of skipped (external URL not accessible, decoding failed, etc.).
// 诊断计数：登记了几个、跳过几个（外部 URL 取不到、解码失败等）。
void font_face_stats(int *registered, int *skipped);

#ifdef __cplusplus
}
#endif

#endif /* WEBGLANCE_FONT_FACE_H */
