#ifndef WEBGLANCE_STORAGE_WIN_H
#define WEBGLANCE_STORAGE_WIN_H

// Phase 13: Minimum interface for"read and write the entire file"(pure C, rule R2) for the first phase: localStorage.
// Why a single TU : windows.h will bring `mouse_event` (Win32 Mouse Injection API) such with litehtml
// The symbol of the same name/same macro, mixed page_litehtml.cpp cannot be compiled. Here's all the Win32 dependencies in a document.
// The page layer sees only three functions - it does not even know where the file is and whether it has Chinese on its path.
// The path is always UTF -8; writing is"Temporary File + Change of Name"and the old file is still in the middle of writing.
// 阶段13 第一片：localStorage 的"整份文件读写"最小接口（纯 C，规矩 R2）。
// 为什么单独一个 TU：windows.h 会带来 `mouse_event`（Win32 鼠标注入 API）这类与 litehtml
// 同名/同宏的符号，混进 page_litehtml.cpp 就编译不过。这里把所有 Win32 依赖关在一个文件里，
// 页面层只看见三个函数——它甚至不知道文件在哪、路径里有没有中文。
// 路径一律 UTF-8；写入是"临时文件 + 改名替换"，崩在写一半时旧文件还在。

#ifdef __cplusplus
extern "C" {
#endif

// Press base_dir to calculate the library file path (UTF -8), write out; returns 1 successfully.
// Organisation
// 按 base_dir 算出库文件路径（UTF-8），写进 out；返回 1 成功。
// 位置：%LOCALAPPDATA%\webglance\storage\<16 位散列>.dat；目录不存在会顺手建。
int mini_ele_storage_path(const char *base_dir, char *out, int cap);

// Read the whole file; returns the number of bytes read (no file/read failed returns 0, no distinction - empty library is also 0).
// 读整份文件；返回读到的字节数（没有文件/读失败返回 0，不区分——空库也是 0）。
int mini_ele_storage_load(const char *utf8_path, char *out, int cap);

// Whole overwrite;return 1 successfully.
// 整份覆盖写；返回 1 成功。
int mini_ele_storage_save(const char *utf8_path, const char *text, int len);

// Stage 13, three:"Representation"of the library. Changed notes** written (other window/process)**
// Returns 0 = no file or cannot be read; otherwise returns a large integer (file timestamp).
// 阶段13 第三片：库文件的"代"。变了说明**别人**写过（另一个窗口/进程）。
// 返回 0 = 没有文件或读不到；否则返回一个能区分先后的大整数（文件时间戳）。
long long mini_ele_storage_stamp(const char *utf8_path);

#ifdef __cplusplus
}
#endif

#endif /* WEBGLANCE_STORAGE_WIN_H */
