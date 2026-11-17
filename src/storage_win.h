#ifndef WEBGLANCE_STORAGE_WIN_H
#define WEBGLANCE_STORAGE_WIN_H

/*
 * 阶段13 第一片：localStorage 的"整份文件读写"最小接口（纯 C，规矩 R2）。
 *
 * 为什么单独一个 TU：windows.h 会带来 `mouse_event`（Win32 鼠标注入 API）这类与 litehtml
 * 同名/同宏的符号，混进 page_litehtml.cpp 就编译不过。这里把所有 Win32 依赖关在一个文件里，
 * 页面层只看见三个函数——它甚至不知道文件在哪、路径里有没有中文。
 *
 * 路径一律 UTF-8；写入是"临时文件 + 改名替换"，崩在写一半时旧文件还在。
 */

#ifdef __cplusplus
extern "C" {
#endif

/* 按 base_dir 算出库文件路径（UTF-8），写进 out；返回 1 成功。
 * 位置：%LOCALAPPDATA%\webglance\storage\<16 位散列>.dat；目录不存在会顺手建。 */
int mini_ele_storage_path(const char *base_dir, char *out, int cap);

/* 读整份文件；返回读到的字节数（没有文件/读失败返回 0，不区分——空库也是 0）。 */
int mini_ele_storage_load(const char *utf8_path, char *out, int cap);

/* 整份覆盖写；返回 1 成功。 */
int mini_ele_storage_save(const char *utf8_path, const char *text, int len);

/* 阶段13 第三片：库文件的"代"。变了说明**别人**写过（另一个窗口/进程）。
 * 返回 0 = 没有文件或读不到；否则返回一个能区分先后的大整数（文件时间戳）。 */
long long mini_ele_storage_stamp(const char *utf8_path);

#ifdef __cplusplus
}
#endif

#endif /* WEBGLANCE_STORAGE_WIN_H */
