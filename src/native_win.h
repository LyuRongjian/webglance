#ifndef WEBGLANCE_NATIVE_WIN_H
#define WEBGLANCE_NATIVE_WIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* 原生桥的系统能力。全部是阻塞调用，返回 0 失败 / 1 成功；路径/URL 一律 UTF-8。 */
int mini_ele_open_file_dialog(int save, const char *default_name, char *out_path, int out_cap);
/* 第四十四片：按 <input accept> 过滤对话框；accept 为空等同旧入口。 */
int mini_ele_open_file_dialog_accept(int save, const char *accept, const char *default_name,
                                     char *out_path, int out_cap);
/* 测试用：把 accept 生成的过滤器转成 "可选|*.png;*.jpg|所有文件|*.*"。 */
int mini_ele_accept_filter_preview(const char *accept, char *out, int cap);
/* 多选：输出用 '\n' 分隔的绝对路径。只用于 <input type=file multiple>。 */
int mini_ele_open_file_dialog_multi_accept(const char *accept, char *out_paths, int out_cap);
int mini_ele_open_file_dialog_multi(char *out_paths, int out_cap);
long long mini_ele_file_size(const char *path);
/* 原生桥的文件读写：路径 UTF-8；write 的 data 是字节缓冲。 */
int mini_ele_write_file(const char *path, const void *data, int len);

/* 剪贴板（纯文本）：set 覆盖当前文本；get 拷贝到 out，返回 1 表示有文本。 */
int mini_ele_clipboard_set(const char *utf8);
int mini_ele_clipboard_get(char *out, int cap);
int mini_ele_notify(const char *title, const char *body);
int mini_ele_open_external(const char *url);
const char *mini_ele_platform(void);
const char *mini_ele_version(void);

/* 阶段17 第四十八片：窗口控制的宿主回调。main.c 持有 SDL_Window，native_win.c
 * 只转发；--dump 没有窗口时回调为空，所有操作返回 0。 */
typedef int (*mini_ele_window_op_fn)(const char *op, int a, int b, const char *text);
void mini_ele_set_window_op(mini_ele_window_op_fn fn);
int  mini_ele_window_op(const char *op, int a, int b, const char *text);

/* 多窗口：每个子窗口是独立进程（见 ARCHITECTURE §8.73）。返回 1 表示进程已拉起。 */
int mini_ele_spawn_window(const char *url, int width, int height);
int mini_ele_spawn_window_tracked(const char *url, int width, int height);
int mini_ele_popup_alive(int id);
int mini_ele_popup_close(int id);
int mini_ele_popup_focus(int id);
int mini_ele_spawn_command_preview(const char *url, int width, int height, char *out, int cap);

#ifdef __cplusplus
}
#endif

#endif /* WEBGLANCE_NATIVE_WIN_H */
