/*
 * glsl_eval_probe —— 受限 GLSL 解释器的离线探针
 *
 * 用途：拿真实 shader 源码（WebGLSamples 语料）快速验证 glsl_eval 能不能
 * 编译 + 跑通，不依赖 GL 上下文和窗口。用法：
 *
 *   glsl_eval_probe <vs.glsl> <fs.glsl>
 *   glsl_eval_probe <dir>            // 跑目录下所有 p####_vs.glsl / p####_fs.glsl 配对
 *
 * 源码先过 glsl_es3_normalize 再交给解释器，和软件画家后端里的接入方式一致。
 * attribute / uniform 布局由源码声明自动推导（location 按声明顺序，uniform
 * offset 按分量数紧排），只为了验证解析与求值，不代表宿主真实布局。
 */
#include "../src/glsl_eval.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace mini_ele;

namespace
{

struct Decl
{
    std::string qualifier;
    std::string type;
    std::string name;
    int         count = 1;
};

std::string read_file(const std::string &path)
{
    std::ifstream f(path.c_str(), std::ios::binary);
    std::ostringstream oss;
    oss << f.rdbuf();
    return oss.str();
}

int components_of(const std::string &t)
{
    if(t == "float" || t == "int" || t == "bool" || t == "sampler2D" || t == "samplerCube") return 1;
    if(t == "vec2") return 2;
    if(t == "vec3") return 3;
    if(t == "vec4") return 4;
    if(t == "mat2") return 4;
    if(t == "mat3") return 9;
    if(t == "mat4") return 16;
    return 0;
}

// Very simple statement scan: enough to feed bind_stage without authentic grammatical analysis
// 极简声明扫描：够用来喂 bind_stage，不做真实语法分析
std::vector<Decl> scan_decls(const std::string &src, bool vertex)
{
    std::vector<Decl> out;
    std::istringstream in(src);
    std::string line;
    while(std::getline(in, line))
    {
        std::string c;
        for(size_t i = 0; i < line.size(); ++i)
            if(i + 1 < line.size() && line[i] == '/' && line[i + 1] == '/') break;
            else c.push_back(line[i]);
        std::istringstream ls(c);
        std::string q, t, n;
        ls >> q;
        if(q == "attribute" || q == "uniform" || q == "varying" || q == "in" || q == "out")
        {
            ls >> t;
            if(t == "lowp" || t == "mediump" || t == "highp") ls >> t;
            ls >> n;
            if(n.empty()) continue;
            size_t semi = n.find(';');
            if(semi != std::string::npos) n = n.substr(0, semi);
            Decl d;
            size_t brack = n.find('[');
            if(brack != std::string::npos)
            {
                size_t close = n.find(']', brack);
                if(close != std::string::npos)
                {
                    int cnt = std::atoi(n.substr(brack + 1, close - brack - 1).c_str());
                    if(cnt > 0) d.count = cnt;
                }
                n = n.substr(0, brack);
            }
            size_t eq = n.find('=');
            if(eq != std::string::npos) n = n.substr(0, eq);
            if(n.empty()) continue;
            if(vertex && q == "in") q = "attribute";
            if(!vertex && q == "in") q = "varying";
            // Fs out will be standardized into gl_FragColor
            // fs 的 out 会被规范化成 gl_FragColor
            if(!vertex && q == "out") continue;
            d.qualifier = q;
            d.type = t;
            d.name = n;
            out.push_back(d);
        }
    }
    return out;
}

void dummy_sample(void *, int unit, float u, float v, float out[4])
{
    int iu = (int) (u * 8.0f), iv = (int) (v * 8.0f);
    out[0] = ((iu + iv) & 1) ? 255.0f : 0.0f;
    out[1] = 128.0f;
    out[2] = 255.0f;
    out[3] = 255.0f;
}

void dummy_sample_cube(void *, int, const float dir[3], float out[4])
{
    out[0] = dir[0] > 0 ? 200.0f : 40.0f;
    out[1] = dir[1] > 0 ? 200.0f : 40.0f;
    out[2] = dir[2] > 0 ? 200.0f : 40.0f;
    out[3] = 255.0f;
}

int run_pair(const std::string &vs_path, const std::string &fs_path)
{
    std::string vs_raw = read_file(vs_path);
    std::string fs_raw = read_file(fs_path);
    if(vs_raw.empty() || fs_raw.empty())
    {
        std::printf("SKIP  %s (读不到源码)\n", vs_path.c_str());
        return 0;
    }
    std::string vs = glsl_es3_normalize(vs_raw, true);
    std::string fs = glsl_es3_normalize(fs_raw, false);

    std::vector<GlslAttrDesc> attrs;
    std::vector<GlslUniformDesc> unis;
    std::vector<GlslVaryingDesc> vary;
    std::vector<Decl> dv = scan_decls(vs, true);
    std::vector<Decl> df = scan_decls(fs, false);
    int loc = 0, off = 0;
    for(const Decl &d : dv)
        if(d.qualifier == "attribute")
        {
            GlslAttrDesc a; a.name = d.name; a.type = d.type; a.location = loc++;
            attrs.push_back(a);
        }
    for(const Decl &d : dv)
        if(d.qualifier == "uniform")
        {
            GlslUniformDesc u; u.name = d.name; u.type = d.type; u.offset = off; u.size = d.count;
            off += components_of(d.type) * d.count;
            unis.push_back(u);
        }
    for(const Decl &d : df)
        if(d.qualifier == "uniform")
        {
            bool dup = false;
            for(size_t i = 0; i < unis.size(); ++i)
                if(unis[i].name == d.name) dup = true;
            if(!dup)
            {
                GlslUniformDesc u; u.name = d.name; u.type = d.type; u.offset = off; u.size = d.count;
                off += components_of(d.type) * d.count;
                unis.push_back(u);
            }
        }

    std::string info;
    GlslProgram *p = glsl_compile(vs, fs, attrs, unis, &vary, &info);
    if(!p)
    {
        std::printf("FAIL  %s\n      %s\n", vs_path.c_str(), info.c_str());
        return 1;
    }

    std::vector<float> ubuf((size_t) off + 16, 0.3f);
    std::vector<float> atrib((size_t) attrs.size() * 4 + 8, 0.0f);
    for(size_t i = 0; i < attrs.size(); ++i)
    {
        atrib[i * 4 + 0] = (float) (i + 1);
        atrib[i * 4 + 1] = (float) (i + 2);
        atrib[i * 4 + 2] = (float) (i + 3);
        atrib[i * 4 + 3] = 1.0f;
    }
    std::vector<float> vout((size_t) glsl_varying_floats(p) + 8, 0.0f);
    float pos[4] = {0, 0, 0, 1};
    int ok_vs = glsl_run_vertex(p, atrib.data(), ubuf.data(), vout.data(), pos);

    float fc[4] = {100.0f, 100.0f, 0.5f, 1.0f};
    float col[4] = {0, 0, 0, 0};
    int disc = 0;
    int ok_fs = glsl_run_fragment_cube(p, vout.data(), ubuf.data(), fc, 1,
                                      dummy_sample, nullptr,
                                      dummy_sample_cube, nullptr, &disc, col);
    std::printf("%s %-48s vf=%d/%d A=%zu U=%zu pos=(%.2f,%.2f,%.2f,%.2f) col=(%.2f,%.2f,%.2f,%.2f) d=%d\n",
                (ok_vs && ok_fs) ? "PASS " : "RFAIL", fs_path.c_str(),
                (int) vary.size(), glsl_varying_floats(p), attrs.size(), unis.size(),
                pos[0], pos[1], pos[2], pos[3], col[0], col[1], col[2], col[3], disc);
    if(!ok_vs) std::printf("      VS: %s\n", glsl_last_error(p));
    if(!ok_fs) std::printf("      FS: %s\n", glsl_last_error(p));
    glsl_free(p);
    return (ok_vs && ok_fs) ? 0 : 1;
}

} /* namespace */

int main(int argc, char **argv)
{
    if(argc < 2)
    {
        std::printf("usage: glsl_eval_probe <vs.glsl> <fs.glsl> | <dir>\n");
        return 2;
    }
    if(argc >= 3) return run_pair(argv[1], argv[2]) ? 1 : 0;

    std::vector<std::string> stems;
    namespace fs = std::filesystem;
    for(auto &e : fs::directory_iterator(argv[1]))
    {
        std::string name = e.path().filename().string();
        if(name.size() > 8 && name.substr(name.size() - 8) == "_vs.glsl")
            stems.push_back(e.path().string().substr(0, e.path().string().size() - 8));
    }
    std::sort(stems.begin(), stems.end());
    int fail = 0, total = 0;
    for(auto &s : stems)
    {
        std::string fs_path = s + "_fs.glsl";
        if(!fs::exists(fs_path)) continue;
        ++total;
        fail += run_pair(s + "_vs.glsl", fs_path);
    }
    std::printf("\nsummary: total=%d fail=%d\n", total, fail);
    return fail ? 1 : 0;
}
