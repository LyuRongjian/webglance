#ifndef TRAY_ICON_H
#define TRAY_ICON_H

// Stage 15: Self-drawn Tray Icon
// Pure computing module: ** don't touch Win32, don't divide piles, don't know SDL **, just do two things **
// 1) tray_icon_rgba() : grid the icon into RGBA8 (4x supersamples resistant to sawn teeth);
// 2) tray_icon_ico() : Spell a number of dimensions into real ICO packagings (ICONDIR + 32bpp DIB + AND mask.
// This way it can be removed from the window self-inspection (--selftest-tray will test the structure and set down a.ico deposition).
// And the CreateIconIndirect / DIB section on Win32 remains in tray.c (R2 layer).
// 阶段15 第四片：自绘托盘图标
// 纯计算模块：**不碰 Win32、不分配堆、不认识 SDL**，只做两件事——
// 1) tray_icon_rgba()：把图标栅格化成 RGBA8（4× 超采样抗锯齿）；
// 2) tray_icon_ico()   ：把若干尺寸拼成真正的 ICO 容器（ICONDIR + 32bpp DIB + AND mask）。
// 这样它可以脱离窗口自检（--selftest-tray 会验结构并落盘一份 .ico 取证），
// 而 Win32 那边的 CreateIconIndirect / DIB section 全留在 tray.c（R2 分层）。

#ifdef __cplusplus
extern "C" {
#endif

// Draws a size x size of RGBA8 (top-down, straight to alpha, non-pre-multiplier). returns 1 success; size crosses back 0.
// Image: Dark round corner + White Page + Blue Header + Three Grey Text Lines (16px also recognises"one page document".
// 画一张 size x size 的 RGBA8（自顶向下、直通 alpha，非预乘）。返回 1 成功；size 越界返回 0。
// 画面：深色圆角块 + 白色页面 + 蓝色页眉 + 三条灰色文本线（16px 下也认得出"一页文档"）。
int tray_icon_rgba(int size, unsigned char *out);

// Spell sizes [0.count] into a ICO container and write out (capacity cap bytes).
// Each dimension (8.64) is written as 32bpp BI_RGB DIB (BGRA bottom up) + 1bpp AND mark.
// Returns the number of bytes written; cannot be loaded or the parameter returns 0 illegally.
// 把 sizes[0..count) 拼成一个 ICO 容器写进 out（容量 cap 字节）。
// 每个尺寸（8..64）都写成 32bpp BI_RGB DIB（BGRA 自下而上）+ 1bpp AND mask。
// 返回写入字节数；装不下或参数非法返回 0。
int tray_icon_ico(const int *sizes, int count, unsigned char *out, int cap);

// Default of ICO for four dimensions (16/24 / 32 / 48), capacity reference tray_icon_default_ico_cap().
// 默认四种尺寸（16 / 24 / 32 / 48）的 ICO，容量参考用 tray_icon_default_ico_cap()。
int tray_icon_default_ico(unsigned char *out, int cap);
int tray_icon_default_ico_cap(void);

#ifdef __cplusplus
}
#endif

#endif /* TRAY_ICON_H */
