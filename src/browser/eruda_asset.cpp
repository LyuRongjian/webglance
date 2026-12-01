// Stage 24: Eruda's official package (assets/eruda.js, 499,928 bytes, SHA256 332 F95B1 …) is embedded into the exe.
// Why embed it instead of including a separate file in the package? The product format is **single-file distribution** (one webglance.exe can run anywhere it's copied).
// The bypass file will turn"F12 cannot open the panel"into a deployment issue rather than a program issue. Size cost + approximately 490,000 bytes,
// The release is still within the 15 MiB hard limit after reconstruction (exe 11,906,062 within Phase 23 package, with 3,822,578 remaining).
// The binary is converted into an object file by CMake using objcopy --input-target binary (see CMakeLists.txt),
// Only three link symbols are declared here, without going through any custom packaging steps.
// 阶段24：Eruda 的正式包（assets/eruda.js，499,928 字节，SHA256 332F95B1…）内嵌进 exe。
// 为什么内嵌而不是随包放一个旁路文件：产品形态是**单文件分发**（一个 webglance.exe 拷到哪都能跑），
// 旁路文件会让"F12 打不开面板"变成部署问题而不是程序问题。体积代价 +约 49 万字节，
// Release 重建后仍在 15 MiB 硬线内（阶段23 包内 exe 11,906,062，余量 3,822,578）。
// 二进制由 CMake 用 objcopy --input-target binary 转成目标文件（见 CMakeLists.txt），
// 这里只声明三个链接符号，不经过任何自定义打包步骤。
#include "eruda_asset.h"

extern "C" {
// Objcopy generates symbols based on the input file name: eruda.js → _ binary_eruda_js_start/_end/_size.
// The C symbols for PE/x86-64 do not have an underscore prefix, so the name consists of these three characters.
// objcopy 按输入文件名生成符号：eruda.js → _binary_eruda_js_start / _end / _size。
// PE/x86-64 的 C 符号没有下划线前缀，所以名字就是这三位。
extern const unsigned char _binary_eruda_js_start[];
extern const unsigned char _binary_eruda_js_end[];
}

namespace mini_ele
{
const unsigned char *eruda_js_bytes(size_t *out_len)
{
    const unsigned char *begin = _binary_eruda_js_start;
    const unsigned char *end   = _binary_eruda_js_end;
    if(out_len) *out_len = (size_t) (end - begin);
    return begin;
}
} // namespace mini_ele
