#ifndef TRAY_ICON_H
#define TRAY_ICON_H

/*
 * 阶段15 第四片：自绘托盘图标
 *
 * 纯计算模块：**不碰 Win32、不分配堆、不认识 SDL**，只做两件事——
 *   1) tray_icon_rgba()：把图标栅格化成 RGBA8（4× 超采样抗锯齿）；
 *   2) tray_icon_ico()   ：把若干尺寸拼成真正的 ICO 容器（ICONDIR + 32bpp DIB + AND mask）。
 * 这样它可以脱离窗口自检（--selftest-tray 会验结构并落盘一份 .ico 取证），
 * 而 Win32 那边的 CreateIconIndirect / DIB section 全留在 tray.c（R2 分层）。
 */

#ifdef __cplusplus
extern "C" {
#endif

/* 画一张 size x size 的 RGBA8（自顶向下、直通 alpha，非预乘）。返回 1 成功；size 越界返回 0。
 * 画面：深色圆角块 + 白色页面 + 蓝色页眉 + 三条灰色文本线（16px 下也认得出"一页文档"）。 */
int tray_icon_rgba(int size, unsigned char *out);

/* 把 sizes[0..count) 拼成一个 ICO 容器写进 out（容量 cap 字节）。
 * 每个尺寸（8..64）都写成 32bpp BI_RGB DIB（BGRA 自下而上）+ 1bpp AND mask。
 * 返回写入字节数；装不下或参数非法返回 0。 */
int tray_icon_ico(const int *sizes, int count, unsigned char *out, int cap);

/* 默认四种尺寸（16 / 24 / 32 / 48）的 ICO，容量参考用 tray_icon_default_ico_cap()。 */
int tray_icon_default_ico(unsigned char *out, int cap);
int tray_icon_default_ico_cap(void);

#ifdef __cplusplus
}
#endif

#endif /* TRAY_ICON_H */
