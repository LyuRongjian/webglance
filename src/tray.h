#ifndef TRAY_H
#define TRAY_H

// Stage 5 Tray Icon (C, Win32 Shell_NotifyIcon)
// Why not use SDL : SDL3 without tray API, which must go Shell_NotifyIcon;
// And the tray message needs to be collected in** of its own window process** (the icon click, menu selection is sent to the HWND).
// And SDL of their own news pumps are irrelevant. So here's a single thread plus a window that doesn't show,
// The main cycle reads only three markers,** and does not share any pointers** (R20 hierarchy discipline).
// Thread safety: There is only one threading sign, the main thread reading sign, all using the 32-bit atom mass of Interlocked.
// 阶段5 托盘图标（纯 C，Win32 Shell_NotifyIcon）
// 为什么不用 SDL：SDL3 没有托盘 API，托盘必须走 Shell_NotifyIcon；
// 而托盘消息要在**自己的窗口过程**里收（图标点击、菜单选择都是发给那个 HWND 的），
// 和 SDL 自己的消息泵互不相干。所以这里单独起一个线程 + 一个不显示的窗口，
// 主循环只读三个标志位，**不共享任何指针**（R20 的分层纪律）。
// 线程安全：只有一个线程写标志、主线程读标志，全部用 Interlocked 的 32 位原子量。

#ifdef __cplusplus
extern "C" {
#endif

// Start + with the icon. 1 = success; 0 = failure (the main cycle degrades to"no tray"without affecting other functions)
// 起线程 + 加图标。1 = 成功；0 = 失败（主循环退化成"没有托盘"，不影响其他功能）
int  tray_init(void);
void tray_shutdown(void);

// The main cycle is aligned to each frame: take out the tray event (1 = event and fill out three markers).
// Want_show / want_hide / want_quit Any one is 1 and indicates that the user has indicated a tray icon or menu.
// 主循环每帧调一次：取出托盘事件（1 = 有事件，且把三个标志填好）。
// want_show / want_hide / want_quit 任一为 1 表示用户点了托盘图标或菜单。
int  tray_poll(int *want_show, int *want_hide, int *want_quit);

// Stage 17: Notification of the original bridge. Take the tray bubble; return 0 when the tray does not rise.
// Title/body is UTF -8, with a maximum of 63/255 bytes (overcut).
// 阶段17 第三十三片：原生桥的通知。走托盘气泡；托盘没起来时返回 0。
// title/body 是 UTF-8，最长各取 63/255 字节（超出截断）。
int  tray_notify(const char *title, const char *body);

// Receiving and Inspection (--selftest-tray): Really go Shell_NotifyIcon registration again and again.
// Returns 1 = icon registration success; 0 = failure (no expler session fails, environment limit)
// 验收（--selftest-tray）：真去 Shell_NotifyIcon 注册一次再撤掉。
// 返回 1 = 图标注册成功；0 = 失败（没有 explorer 的会话里会失败，属于环境限制）
int  tray_selftest(void);

#ifdef __cplusplus
}
#endif

#endif /* TRAY_H */
