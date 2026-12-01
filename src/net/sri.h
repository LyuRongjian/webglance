#ifndef WEBGLANCE_SRI_H
#define WEBGLANCE_SRI_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Subresource Information (SRI): Verifys whether a resource byte matches an integrity attribute.
// Integrity returns 1 when it is empty (no validation required). Support for Sha256-/sha384-/sha512-
// Base64 Summary, selected by the strongest algorithm; any match of multiple token algorithms suffices.
// Failed to return 0 and write err.
// Subresource Integrity (SRI)：校验一段资源字节是否匹配 integrity 属性。
// integrity 为空时返回 1（无需校验）。支持 sha256-/sha384-/sha512- 的
// base64 摘要，按最强算法选择；多个同算法 token 任一匹配即可。
// 失败返回 0 并写 err。
int mini_ele_sri_verify(const char *data, int len, const char *integrity, char *err, int errcap);

#ifdef __cplusplus
}
#endif

#endif
