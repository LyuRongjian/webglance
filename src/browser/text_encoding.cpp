// Text_encoding.cpp — libiconv Compatible Layer (Phase 48)
// Just do one thing: turn any byte of the char set of statements into UTF -8. Windows and Android go.
// The same libiconv (deps/libiconv) avoids reliance on WideCharToMultiByte code pages.
// text_encoding.cpp —— libiconv 适配层（阶段48）
// 只做一件事：把任意声明字符集的字节流转成 UTF-8。Windows 与 Android 都走
// 同一份 libiconv（deps/libiconv），避免再依赖 WideCharToMultiByte 的代码页表。

#include "text_encoding.h"

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <iconv.h>

namespace {

const size_t kMaxUtf8Bytes = 64u * 1024u * 1024u;

void set_error(char *err, int errcap, const char *text)
{
    if(!err || errcap <= 0) return;
    std::snprintf(err, (size_t) errcap, "%s", text ? text : "");
}

std::string trim_label(const char *label)
{
    if(!label) return std::string();
    const char *b = label;
    while(*b == ' ' || *b == '\t' || *b == '\r' || *b == '\n' || *b == '"' || *b == '\'') b++;
    const char *e = b + std::strlen(b);
    while(e > b && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n' || e[-1] == '"' || e[-1] == '\''))
        e--;
    std::string out(b, (size_t) (e - b));
    for(char &c : out)
        if(c >= 'A' && c <= 'Z') c = (char) (c - 'A' + 'a');
    return out;
}

// Common web-page aliases are assigned to code names known in libiconv.
// Note iso-8859-1/latin1 to be considered Windows-1252 by WHATWG calibre.
// 常见网页别名归一到 libiconv 认识的编码名。
// 注意 iso-8859-1/latin1 按 WHATWG 口径视为 windows-1252。
std::string canonical_name(const std::string &label)
{
    if(label.empty() || label == "utf-8" || label == "utf8" || label == "unicode-1-1-utf-8") return "UTF-8";
    if(label == "gbk" || label == "gb2312" || label == "gb_2312-80" || label == "x-gbk") return "GBK";
    if(label == "gb18030") return "GB18030";
    if(label == "big5" || label == "big5-hkscs" || label == "big5hkscs" || label == "cn-big5") return "BIG5-HKSCS";
    if(label == "shift_jis" || label == "shift-jis" || label == "sjis" || label == "windows-31j" || label == "x-sjis" ||
       label == "ms_kanji" || label == "csshiftjis")
        return "CP932";
    if(label == "euc-kr" || label == "ks_c_5601-1987" || label == "ks_c_5601-1989" || label == "windows-949")
        return "CP949";
    if(label == "windows-1252" || label == "cp1252" || label == "iso-8859-1" || label == "iso8859-1" ||
       label == "latin1" || label == "latin-1" || label == "us-ascii" || label == "ascii")
        return "CP1252";
    if(label == "utf-16" || label == "utf-16le" || label == "utf-16be") return label == "utf-16" ? "UTF-16" : (label == "utf-16le" ? "UTF-16LE" : "UTF-16BE");
    return label;
}

bool utf8_label(const std::string &canonical)
{
    return canonical == "UTF-8";
}

} // namespace

extern "C" int webglance_text_encoding_supported(const char *charset)
{
    if(!charset || !charset[0]) return 1;
    std::string canonical = canonical_name(trim_label(charset));
    if(utf8_label(canonical)) return 1;
    iconv_t cd = iconv_open("UTF-8", canonical.c_str());
    if(cd == (iconv_t) -1) return 0;
    iconv_close(cd);
    return 1;
}

extern "C" char *webglance_text_to_utf8(const char *src, int len, const char *charset, int *out_len, char *err, int errcap)
{
    if(out_len) *out_len = 0;
    if(err && errcap > 0) err[0] = '\0';
    if(!src || len < 0)
    {
        set_error(err, errcap, "字符集解码：输入无效");
        return nullptr;
    }

    if(len == 0)
    {
        char *empty = (char *) std::malloc(1);
        if(empty) empty[0] = '\0';
        return empty;
    }

    std::string label = trim_label(charset);
    std::string canonical = canonical_name(label);

    if(utf8_label(canonical))
    {
        char *copy = (char *) std::malloc((size_t) len + 1);
        if(!copy)
        {
            set_error(err, errcap, "字符集解码：内存不足");
            return nullptr;
        }
        std::memcpy(copy, src, (size_t) len);
        copy[len] = '\0';
        if(out_len) *out_len = len;
        return copy;
    }

    iconv_t cd = iconv_open("UTF-8", canonical.c_str());
    if(cd == (iconv_t) -1)
    {
        std::fprintf(stderr, "[text-encoding] 不认识的字符集：%s（归一为 %s）\n", label.c_str(), canonical.c_str());
        set_error(err, errcap, "字符集解码：不认识的字符集");
        return nullptr;
    }

    size_t cap = (size_t) len * 4u + 16u;
    if(cap > kMaxUtf8Bytes) cap = kMaxUtf8Bytes;
    char *out = (char *) std::malloc(cap);
    if(!out)
    {
        iconv_close(cd);
        set_error(err, errcap, "字符集解码：内存不足");
        return nullptr;
    }

    char  *ip     = const_cast<char *>(src);
    size_t left   = (size_t) len;
    char  *op     = out;
    size_t oleft  = cap;
    bool   failed = false;

    while(left > 0)
    {
        size_t rc = iconv(cd, &ip, &left, &op, &oleft);
        if(rc != (size_t) -1) continue;

        int saved_errno = errno;
        if(saved_errno == E2BIG)
        {
            if(cap >= kMaxUtf8Bytes)
            {
                set_error(err, errcap, "字符集解码：输出超过 64 MB");
                failed = true;
                break;
            }
            size_t used = (size_t) (op - out);
            size_t next = cap * 2u;
            if(next > kMaxUtf8Bytes) next = kMaxUtf8Bytes;
            char *grown = (char *) std::realloc(out, next);
            if(!grown)
            {
                set_error(err, errcap, "字符集解码：内存不足");
                failed = true;
                break;
            }
            out  = grown;
            op   = out + used;
            oleft = next - used;
            cap  = next;
            continue;
        }

        if(saved_errno == EILSEQ || saved_errno == EINVAL)
        {
            if(oleft < 3u)
            {
                if(cap >= kMaxUtf8Bytes)
                {
                    set_error(err, errcap, "字符集解码：输出超过 64 MB");
                    failed = true;
                    break;
                }
                size_t used = (size_t) (op - out);
                size_t next = cap * 2u;
                if(next > kMaxUtf8Bytes) next = kMaxUtf8Bytes;
                char *grown = (char *) std::realloc(out, next);
                if(!grown)
                {
                    set_error(err, errcap, "字符集解码：内存不足");
                    failed = true;
                    break;
                }
                out  = grown;
                op   = out + used;
                oleft = next - used;
                cap  = next;
            }
            // Illegal/interrupted bytes replaced by U+ FFFD; EILSEQ Skipping one byte to continue.
            // 非法/截断字节替换成 U+FFFD；EILSEQ 跳过一个字节继续。
            std::memcpy(op, "\xEF\xBF\xBD", 3);
            op += 3;
            oleft -= 3;
            if(saved_errno == EILSEQ && left > 0)
            {
                ip++;
                left--;
            } else
            {
                break;
            }
            continue;
        }

        std::fprintf(stderr, "[text-encoding] iconv(%s) 失败：errno=%d\n", canonical.c_str(), errno);
        set_error(err, errcap, "字符集解码：iconv 失败");
        failed = true;
        break;
    }

    // Smuggles the tail shift sequence with the state code; failure does not affect the text that has been solved.
    // 冲掉有状态编码的尾部 shift 序列；失败也不影响已解出的正文。
    if(!failed) iconv(cd, nullptr, nullptr, &op, &oleft);
    iconv_close(cd);

    if(failed)
    {
        std::free(out);
        return nullptr;
    }

    size_t used = (size_t) (op - out);
    if(used >= cap)
    {
        char *grown = (char *) std::realloc(out, used + 1);
        if(!grown)
        {
            std::free(out);
            set_error(err, errcap, "字符集解码：内存不足");
            return nullptr;
        }
        out = grown;
        op  = out + used;
    }
    *op = '\0';
    if(out_len) *out_len = (int) (op - out);
    return out;
}
