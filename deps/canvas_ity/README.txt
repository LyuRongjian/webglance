canvas_ity v1.00 —— 阶段14（2026-11-14）引入
=====================================================

来源：deps\litehtml\containers\test\canvas_ity.hpp（litehtml 自带的测试容器用它画即时预览）
说明：**逐字节原样拷过来**，没有改一行（规矩 R1）。SHA256 =
      61D32D06E982805A5727D624811FF7FC8EEA13394D984157A3DE4C55BE8AD27C
许可：ISC（见文件头，Copyright (c) 2022 Andrew Kensler）
用法：只 #include，不改源码；编译进 src\canvas_host.cpp 一个 TU。

为什么单独拷一份而不是直接 include 到 litehtml 的 test 目录：
  1. deps\litehtml\containers\test 是 litehtml 的测试容器目录，升级 litehtml 时可能被换掉；
  2. 依赖关系要写在 CMake 的 include 路径里，别藏在"某个第三方库的测试子目录"里；
  3. 版本记录（deps\VERSIONS.md）需要这条依赖有自己的位置。

与 olive.c 的分工：
  - olive.c 继续负责**画布本身**（页面帧缓冲、矩形/圆角/渐变/文字/图片）——阶段1 起的渲染层不动；
  - canvas_ity 只负责 **<canvas> 元素背后的那块 2D 位图**（高质量抗锯齿、路径、变换、文字、像素读写）。
  - 两者的像素格式在边界上统一成 RGBA8（canvas_ity 的 get_image_data 就是这个顺序），
    所以 render_olive 只多一个"贴 RGBA 块"的函数，不需要认识 canvas_ity。
