#ifndef WEBGLANCE_SRI_H
#define WEBGLANCE_SRI_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Subresource Integrity (SRI)：校验一段资源字节是否匹配 integrity 属性。
 * integrity 为空时返回 1（无需校验）。支持 sha256-/sha384-/sha512- 的
 * base64 摘要，按最强算法选择；多个同算法 token 任一匹配即可。
 * 失败返回 0 并写 err。 */
int mini_ele_sri_verify(const char *data, int len, const char *integrity, char *err, int errcap);

#ifdef __cplusplus
}
#endif

#endif
