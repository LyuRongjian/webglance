/* 阶段28：运行期日志落盘
 *
 * 阶段23 起 console.* 与未捕获异常都进宿主环形缓冲（600 行封顶），但它只在内存：
 * 进程一退（正常关窗、任务管理器结束、崩溃）就全丢，用户回头只剩 stderr 里那几行。
 * 阶段27 补了"崩溃时"的现场，常规日志仍是黑的——这一层把它接到磁盘。
 *
 * 形态刻意做小：
 *   - 目录 %LOCALAPPDATA%\webglance\logs，文件 webglance.log；
 *   - 每条一行 "YYYY-MM-DD HH:MM:SS.mmm [console:N] 文本"；
 *   - 超过 1 MiB 滚动：webglance.log → webglance.1.log → webglance.2.log（只留两份旧的）；
 *   - 立即 flush（日志量是几十行级别，不值得攒批，崩溃时也保证最后一行在盘上）。
 *
 * 不做的事：不按天切分、不压缩、不做远程上报。
 */
#ifndef WEBGLANCE_LOGSINK_H
#define WEBGLANCE_LOGSINK_H

#ifdef __cplusplus
extern "C" {
#endif

/* 幂等；LOCALAPPDATA 取不到时退到 exe 同目录，仍失败则整体静默关闭（不影响页面）。 */
void log_sink_init(void);
void log_sink_close(void);

/* level 与 console 缓冲同一口径：0 普通 / 1 警告 / 2 错误。任意线程可调。 */
void log_sink_line(int level, const char *text);

/* UTF-8 的日志文件绝对路径；init 失败返回空串。 */
const char *log_sink_path(void);

/* 目录（不含文件名），供 --log-path 与崩溃报告用。 */
const char *log_sink_dir(void);

#ifdef __cplusplus
}
#endif

#endif
