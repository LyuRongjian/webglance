/* 阶段27 第一片：崩溃诊断（进程内顶层异常过滤器 + minidump + 下次启动提示）。
 *
 * 定位：进程里**任何**线程的未处理异常（0xC0000005 / 0xC00000FD / 0xC0000409 …）
 * 都会走 SetUnhandledExceptionFilter 装的这一个过滤器——它把"崩溃现场"写成两份
 * 文件（可读的文本报告 + MiniDumpWriteDump 的 .dmp），然后让进程安静地退出，
 * 不弹 Windows 的错误对话框，也不留给用户一个"什么都没留下"的黑屏。
 *
 * 存在这个模块的唯一理由：Eruda 能看页面，看不到进程死因；崩溃是唯一
 * "页面还活着、进程没了"的场景，必须落盘到下次启动还能读到。
 */
#ifndef WEBGLANCE_CRASH_H
#define WEBGLANCE_CRASH_H

#ifdef __cplusplus
extern "C" {
#endif

/* 装过滤器。必须在 main 最前面调（越早越好，晚了就漏掉启动期崩溃）。 */
void crash_install(void);

/* 记一句"现在在做什么"，会原样写进崩溃报告的 `阶段` 一行；传 NULL 清空。
 * 只在主线程调（内部就是一次固定长度 memcpy，不加锁）。 */
void crash_set_phase(const char *text);

/* 上一次崩溃是否留有未读的 pending 标记：1 = 有。
 * out 非空时写入报告文件名（不含目录、UTF-8）。不消费标记。
 * 对外是个"读"，消费由 crash_ack() 单独做——免得主循环漏掉一次提示。 */
int crash_pending(char *out, int cap);

/* 把 pending 标记改名成 seen.txt（同目录），此后 crash_pending() 返回 0。
 * 报告本体不删，--crash-last 仍能读。 */
void crash_ack(void);

/* 读最近一份崩溃报告的正文（UTF-8，最多 cap-1 字节）。返回写入长度，0 = 没有。 */
int crash_read_last(char *out, int cap);

/* 崩溃报告目录（绝对路径，UTF-8，不含结尾反斜杠）。目录不存在时返回空串。 */
const char *crash_dir(void);

/* 窗口态提示：弹一个原生对话框说"上次异常退出、报告在哪"，可一键打开目录。
 * 离屏/`--dump` 场景不要调——那种场景 stderr 就够看，对话框会卡住脚本。 */
void crash_notice_gui(const char *name);

/* 自检用：主动制造一次访问违例。永不返回。 */
void crash_test_null(void) __attribute__((noreturn));

#ifdef __cplusplus
}
#endif

#endif /* WEBGLANCE_CRASH_H */
