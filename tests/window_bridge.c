// Window controls the transfer 's pure function measurement: does not create the SDL window, nor does it rely on JS.
// 窗口控制转发的纯函数单测：不创建 SDL 窗口，也不依赖 JS。
#include "../src/native_win.h"
#include <stdio.h>
#include <string.h>

// Native_win.c; notify to tray; this unit is not linked tray.c.
// native_win.c 里 notify 转发到托盘；本单测不链接 tray.c。
int tray_notify(const char *title, const char *body) { (void) title; (void) body; return 0; }

static int calls = 0;
static char last_op[32];
static char last_text[64];
static int last_a = 0, last_b = 0;

static int fake_op(const char *op, int a, int b, const char *text)
{
    calls++;
    snprintf(last_op, sizeof last_op, "%s", op ? op : "");
    snprintf(last_text, sizeof last_text, "%s", text ? text : "");
    last_a = a;
    last_b = b;
    return 7;
}

static int pass = 0, fail = 0;
static void ok(const char *name, int cond)
{
    if(cond) { pass++; printf("[OK] %s\n", name); }
    else { fail++; printf("[FAIL] %s\n", name); }
}

int main(void)
{
    ok("未装回调返回 0", mini_ele_window_op("minimize", 0, 0, "") == 0);

    mini_ele_set_window_op(fake_op);
    ok("minimize 转发", mini_ele_window_op("minimize", 0, 0, "") == 7 && strcmp(last_op, "minimize") == 0);
    ok("setSize 带两个整数", mini_ele_window_op("setSize", 800, 600, "") == 7 && last_a == 800 && last_b == 600);
    ok("setTitle 带文本", mini_ele_window_op("setTitle", 0, 0, "WebGlance") == 7 && strcmp(last_text, "WebGlance") == 0);
    ok("null 文本变空串", mini_ele_window_op("close", 0, 0, NULL) == 7 && last_text[0] == 0);
    ok("回调次数", calls == 4);

    mini_ele_set_window_op(NULL);
    ok("卸载回调后返回 0", mini_ele_window_op("maximize", 0, 0, "") == 0);

    char cmd[512] = {0};
    ok("多窗口命令预览", mini_ele_spawn_command_preview("tests/window_child.html", 520, 360, cmd, 512) != 0);
    ok("命令含 --html 和尺寸", strstr(cmd, "--html") != NULL && strstr(cmd, "--width 520") != NULL &&
                                strstr(cmd, "--height 360") != NULL);
    ok("URL 里的引号被拒绝", mini_ele_spawn_command_preview("a\"b", 800, 600, cmd, 512) == 0);

    printf("\n[window-bridge] 汇总：通过 %d 项，失败 %d 项\n", pass, fail);
    return fail == 0 ? 0 : 1;
}
