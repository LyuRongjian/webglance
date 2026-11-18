/*
 * localcharset_stub.c —— libiconv 的 locale_charset() 最小实现。
 *
 * iconv.c 只在源/目标编码写成 "CHAR" 或空串时才会调用 locale_charset()；
 * webglance 永远显式传 "UTF-8" 和目标编码，因此不需要探测系统 locale，
 * 也不引入 libcharset 的整条平台探测链。这里固定返回 UTF-8。
 */

const char *locale_charset(void)
{
    return "UTF-8";
}
