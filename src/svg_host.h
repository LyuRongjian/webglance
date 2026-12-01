#pragma once

#include <string>
#include <vector>

namespace mini_ele
{
// Form an inner link SVG into RGBA8. Only make a subset of icons: path fill, viewbox, transform,
// Monochrome currentColor; Gradient unification is treated in pure colour, `<use>` started by the caller.
// 把一段内联 SVG 光栅化成 RGBA8。只做图标子集：path 填充、viewBox、transform、
// 单色 currentColor；渐变统一按纯色处理，`<use>` 由调用方先展开。
bool svg_rasterize(const std::string& svg, int out_w, int out_h, std::vector<unsigned char>& rgba);
}
