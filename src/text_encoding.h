/*
 * text_encoding.h —— 字符集解码适配层（阶段48）
 *
 * 目标：把“HTTP 文档 / <meta> 声明的字符集 → UTF-8”集中到一处，不再在
 * main.c 与 host_api.cpp 各写一遍 WideCharToMultiByte。Windows/Android 共用
 * 同一套 libiconv 实现，行为一致。
 *
 * 约定：
 * - 返回的 buffer 由 malloc 分配，调用方用 free（或 mini_ele_bytes_free）释放。
 * - charset 为空 / UTF-8 时直接复制原始字节（不校验）。
 * - 非法字节用 U+FFFD 替换，不因为一个坏字节丢掉整份文档。
 * - 未知字符集返回 NULL，调用方保留原始字节。
 */

#ifndef WEBGLANCE_TEXT_ENCODING_H
#define WEBGLANCE_TEXT_ENCODING_H

#ifdef __cplusplus
extern "C" {
#endif

char *webglance_text_to_utf8(const char *src, int len, const char *charset, int *out_len, char *err, int errcap);

/* 这个字符集是否能交给 libiconv 解码（UTF-8 永远支持）。 */
int webglance_text_encoding_supported(const char *charset);

#ifdef __cplusplus
}
#endif

#endif
