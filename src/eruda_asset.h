#ifndef ERUDA_ASSET_H
#define ERUDA_ASSET_H

#include <stddef.h>

/* 阶段24：内嵌的 Eruda 3.4.3 源码。返回只读字节区首地址，长度写进 out_len。
 * 内容在编译期由 objcopy 生成（CMakeLists.txt 的 ERUDA_OBJ），运行期不做任何解码。 */
namespace mini_ele
{
const unsigned char *eruda_js_bytes(size_t *out_len);
}

#endif
