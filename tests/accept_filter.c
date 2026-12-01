// Film 44: Accept-> lpstrFilter's Pure Function Acceptance. Do not play the dialogue box.
// 第四十四片：accept -> lpstrFilter 的纯函数验收。不弹对话框。
#include "../src/native_win.h"
#include <stdio.h>
#include <string.h>

static int pass = 0, fail = 0;

// Native_win.c There is a tray notification forwarded, unconnected tray.c, for an empty stake.
// native_win.c 里有一个托盘通知转发，单测不链 tray.c，给个空桩。
int tray_notify(const char *title, const char *body) { (void) title; (void) body; return 0; }

static void ok(const char *name, int cond, const char *detail)
{
    if(cond) { pass++; printf("[OK] %s\n", name); }
    else     { fail++; printf("[FAIL] %s :: %s\n", name, detail ? detail : ""); }
}

static void check(const char *accept, const char *need1, const char *need2, const char *need3)
{
    char out[1024] = {0};
    mini_ele_accept_filter_preview(accept, out, (int) sizeof out);
    printf("  accept=\"%s\" -> %s\n", accept ? accept : "", out);
    if(need1) ok(need1, strstr(out, need1) != NULL, out);
    if(need2) ok(need2, strstr(out, need2) != NULL, out);
    if(need3) ok(need3, strstr(out, need3) != NULL, out);
}

int main(void)
{
    check("image/*,.pdf,application/pdf,text/plain,image/png",
          "*.png", "*.pdf", "*.txt");
    check("", "*.*", "所有文件", NULL);
    check(".svg, image/webp", "*.svg", "*.webp", NULL);

    char out[1024] = {0};
    mini_ele_accept_filter_preview("audio/*", out, (int) sizeof out);
    ok("audio/* 展开 mp3", strstr(out, "*.mp3") != NULL, out);

    printf("\n[accept-filter] 汇总：通过 %d 项，失败 %d 项\n", pass, fail);
    return fail == 0 ? 0 : 1;
}
