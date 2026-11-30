/*
 * page_litehtml.cpp 鈥斺€?鍞竴鐨?C++ 缂栬瘧鍗曞厓锛堣鐭?R2锛? *
 * 鑱岃矗锛氬疄鐜?litehtml::document_container锛屾妸甯冨眬缁撴灉缈昏瘧鎴?render_olive 鐨勭粯鍒惰皟鐢ㄣ€? * 瑙勭煩 R3锛氶鑹插瓧鑺傚簭杞崲鍙湪鏈枃浠剁殑 cvt_color() 閲屽仛锛屽叾瀹冨湴鏂逛竴寰嬬敤 0xAABBGGRR銆? */

#include "page.h"
#include "storage_win.h"
#include "net_win.h"
#include "js_dom.h"
#include "canvas_host.h" /* 闃舵14锛?canvas> 浣嶅浘娉ㄥ唽琛紙page 灞備笉 include canvas_ity.hpp锛?*/
#include "svg_host.h"    /* 闃舵17 绗簩鍗佸叚鐗囷細鍐呰仈 SVG 鍥炬爣鍏夋爡鍖?*/
#include "lexbor_bridge.h"
#include "render_olive.h"
#include "eruda_asset.h" /* 闃舵24锛氬唴宓岀殑 Eruda 3.4.3锛圖evTools 闈㈡澘锛?*/
#include "font_face.h"   /* 闃舵25/45锛欯font-face锛堝唴鑱?data URI 涓庡閮?URL 瀛椾綋锛?*/
#include "sri.h"         /* 闃舵47锛氬閾捐祫婧?SRI 鏍￠獙 */
#include "text_encoding.h" /* 闃舵49锛歩frame 瀛愭枃妗ｅ瓧绗﹂泦瑙ｇ爜 */

/* 闃舵17 绗簩鍗佸叚鐗囷細SVG 鍥炬爣瑕佹妸 DOM 瀛愭爲搴忓垪鍖栧洖鐙珛 SVG銆傝繖閲岀洿鎺ヨ Lexbor 鐨? * 鍏紑 C API锛堝彧璇伙紝涓嶇绗笁鏂规簮鐮侊級銆?*/
#include <lexbor/dom/dom.h>
#include <lexbor/html/html.h>

#include <litehtml.h>
#include <litehtml/render_item.h>
#include <SDL3/SDL.h>

#include <cmath>
#include <chrono>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>


using namespace litehtml;

namespace {

/* 鏄庣‘鏀寔瀛愰泦锛欵lement Plus / pure-admin 鐨勯鑹蹭笌闂磋窛澶ч噺璧?CSS 鍙橀噺
 * 锛坄--el-color-primary`銆乣var(--el-menu-bg-color)`锛夛紝涓婃父 litehtml 涓嶈 `var()`锛? * 涓嶅睍寮€灏变細鎶婃暣鏉″０鏄庡綋闈炴硶鍊间涪鎺夛紙閫変腑鎬併€佽彍鍗曞浘鏍囬鑹层€佷富棰樿壊鍏ㄤ涪锛夈€? * 杩欓噷鍦?CSS 杩涘叆 litehtml 涔嬪墠鎶婇粯璁ゆ。锛堢涓€浠藉畾涔夛級鐨勫彉閲忓睍寮€锛沗.dark` 绛夊悗缃鐩? * 涓嶅弬涓庯紝鍥犱负鏈紩鎿庡彧鎵胯娴呰壊妗岄潰妗ｃ€?*/
inline std::string trim_copy(const std::string &s)
{
    size_t b = s.find_first_not_of(" \t\r\n");
    if(b == std::string::npos) return std::string();
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

/* 浠?CSS 鏂囨湰閲屾敹闆?`--name: value`銆傚悓涓€鍙橀噺鍙绗竴娆″嚭鐜帮細榛樿妗ｅ湪鍓嶏紝
 * `.dark` / 缁勪欢灞€閮ㄨ鐩栧湪鍚庯紝閬垮厤鎶婃繁鑹蹭富棰樼殑鍊煎鍒版祬鑹查〉闈笂銆?*/
void collect_css_vars(const std::string &css, std::map<std::string, std::string> &vars)
{
    size_t i = 0;
    while((i = css.find("--", i)) != std::string::npos)
    {
        size_t name_start = i + 2;
        size_t name_end   = name_start;
        while(name_end < css.size() &&
              (std::isalnum((unsigned char) css[name_end]) || css[name_end] == '-' || css[name_end] == '_'))
            name_end++;
        if(name_end == name_start || name_end >= css.size() || css[name_end] != ':')
        {
            i = name_start;
            continue;
        }
        std::string name = css.substr(name_start, name_end - name_start);

        size_t v = name_end + 1;
        int    paren = 0;
        size_t e     = v;
        for(; e < css.size(); e++)
        {
            char c = css[e];
            if(c == '(') paren++;
            else if(c == ')') paren--;
            else if(paren <= 0 && (c == ';' || c == '}')) break;
        }
        if(vars.find(name) == vars.end())
        {
            std::string value = trim_copy(css.substr(v, e - v));
            if(!value.empty()) vars[name] = value;
        }
        i = e;
    }
}

/* 鎶?`var(--x)` / `var(--x, fallback)` 灞曞紑銆傚祵濂楀€奸潬澶氳疆灞曞紑锛堟渶澶?8 杞級銆?*/
bool expand_css_vars_once(std::string &text, const std::map<std::string, std::string> &vars)
{
    bool   changed = false;
    size_t at      = 0;
    while((at = text.find("var(", at)) != std::string::npos)
    {
        size_t open = at + 4;
        int    depth = 1;
        size_t i     = open;
        for(; i < text.size() && depth > 0; i++)
        {
            if(text[i] == '(') depth++;
            else if(text[i] == ')') depth--;
        }
        if(depth != 0) break; /* 鎷彿涓嶉厤锛屼氦缁?litehtml 褰撻潪娉曞€?*/
        std::string inside = text.substr(open, i - 1 - open);
        size_t      comma  = inside.find(',');
        std::string name   = trim_copy(comma == std::string::npos ? inside : inside.substr(0, comma));
        std::string value;
        auto        it = vars.find(name);
        if(it != vars.end()) value = it->second;
        else if(comma != std::string::npos) value = trim_copy(inside.substr(comma + 1));
        if(value.empty())
        {
            at = i;
            continue;
        }
        text.replace(at, i - at, value);
        changed = true;
        at += value.size();
    }
    return changed;
}

void resolve_css_vars(std::string &text, std::map<std::string, std::string> &vars)
{
    collect_css_vars(text, vars);
    for(int pass = 0; pass < 8; pass++)
        if(!expand_css_vars_once(text, vars)) break;
}

/* web_color 鈫?鍐呴儴缁熶竴鏍煎紡锛堣鐭?R3 鐨勫敮涓€杞崲鐐癸級 */
inline uint32_t cvt_color(const web_color &c)
{
    return MKE_RGBA(c.red, c.green, c.blue, c.alpha);
}

/* text-shadow 鐨勭涓€鏉★細x / y / blur / color銆傝繑鍥炲€艰〃绀烘槸鍚﹀彲鐢紱
 * use_current 琛ㄧず棰滆壊鍐欎簡 currentColor锛岀敱璋冪敤鏂瑰～姝ｆ枃棰滆壊銆?*/
inline bool parse_text_shadow(const std::string &shadow, int &dx, int &dy, float &blur,
                              web_color &color, bool &use_current)
{
    dx = dy = 0;
    blur    = 0.0f;
    use_current = false;
    color       = web_color(0, 0, 0, 255);

    std::vector<std::string> tokens;
    std::string              cur;
    int                      depth = 0;
    for(char ch : shadow)
    {
        if(ch == '(') depth++;
        if(ch == ')') depth--;
        if(depth == 0 && ch == ',') break;
        if(depth == 0 && std::isspace((unsigned char) ch))
        {
            if(!cur.empty()) { tokens.push_back(cur); cur.clear(); }
        } else
        {
            cur += ch;
        }
    }
    if(!cur.empty()) tokens.push_back(cur);

    std::vector<float> lens;
    bool               color_ok = false;
    for(const std::string &t : tokens)
    {
        if(!t.empty() && (std::isdigit((unsigned char) t[0]) || t[0] == '-' || t[0] == '+' || t[0] == '.'))
        {
            lens.push_back((float) std::atof(t.c_str()));
            continue;
        }
        std::string low;
        for(char ch : t) low += (char) std::tolower((unsigned char) ch);
        if(low.rfind("rgba(", 0) == 0 || low.rfind("rgb(", 0) == 0)
        {
            float       v[4] = {0, 0, 0, 1};
            int         n    = 0;
            std::string nums;
            for(char ch : t)
            {
                if(ch == '(') { nums.clear(); continue; }
                if(ch == ')' || ch == ',')
                {
                    if(!nums.empty() && n < 4) { v[n++] = (float) std::atof(nums.c_str()); nums.clear(); }
                    continue;
                }
                nums += ch;
            }
            if(!nums.empty() && n < 4) v[n++] = (float) std::atof(nums.c_str());
            float a = (n >= 4) ? v[3] : 1.0f;
            if(a > 1.0f) a /= 255.0f;
            color    = web_color((byte) v[0], (byte) v[1], (byte) v[2], (byte) (a * 255.0f));
            color_ok = true;
            continue;
        }
        if(!t.empty() && t[0] == '#')
        {
            std::string h = t.substr(1);
            if(h.size() == 3)
                h = std::string(1, h[0]) + h[0] + std::string(1, h[1]) + h[1] + std::string(1, h[2]) + h[2];
            if(h.size() >= 6)
            {
                unsigned r = (unsigned) std::strtoul(h.substr(0, 2).c_str(), nullptr, 16);
                unsigned g = (unsigned) std::strtoul(h.substr(2, 2).c_str(), nullptr, 16);
                unsigned b = (unsigned) std::strtoul(h.substr(4, 2).c_str(), nullptr, 16);
                unsigned a = h.size() >= 8 ? (unsigned) std::strtoul(h.substr(6, 2).c_str(), nullptr, 16) : 255;
                color      = web_color((byte) r, (byte) g, (byte) b, (byte) a);
                color_ok   = true;
            }
            continue;
        }
        if(low == "black") { color = web_color(0, 0, 0, 255); color_ok = true; }
        else if(low == "white") { color = web_color(255, 255, 255, 255); color_ok = true; }
        else if(low == "transparent") { color = web_color(0, 0, 0, 0); color_ok = true; }
        else if(low == "currentcolor") { use_current = true; color_ok = true; }
    }
    if(!color_ok || lens.size() < 2) return false;
    dx   = (int) lens[0];
    dy   = (int) lens[1];
    blur = lens.size() > 2 ? std::max(0.0f, lens[2]) : 0.0f;
    return true;
}

/* background_layer 鐨勫洓涓渾瑙?鈫?鍏夋爡灞傞渶瑕佺殑 render_corner[4]锛堥『搴忥細宸︿笂/鍙充笂/鍙充笅/宸︿笅锛?*/
inline void layer_corners(const background_layer &layer, render_corner cs[4])
{
    cs[0].rx = (float) layer.border_radius.top_left_x.value();
    cs[0].ry = (float) layer.border_radius.top_left_y.value();
    cs[1].rx = (float) layer.border_radius.top_right_x.value();
    cs[1].ry = (float) layer.border_radius.top_right_y.value();
    cs[2].rx = (float) layer.border_radius.bottom_right_x.value();
    cs[2].ry = (float) layer.border_radius.bottom_right_y.value();
    cs[3].rx = (float) layer.border_radius.bottom_left_x.value();
    cs[3].ry = (float) layer.border_radius.bottom_left_y.value();
}

std::string read_text_file(const std::string &path)
{
    std::ifstream f(path, std::ios::binary);
    if(!f.is_open()) return std::string();
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

bool file_exists(const std::string &path)
{
    std::ifstream f(path, std::ios::binary);
    return f.is_open();
}

/* 闃舵49锛歩frame 鐨勫竷灞€鏇胯韩銆? * litehtml 涓婃父鍙湁鏍囩璇嗗埆锛屾病鏈?iframe 鍏冪礌锛涜繖閲岃ˉ涓€涓?鏇挎崲鍏冪礌"锛? * - 榛樿 300x150锛寃idth/height 灞炴€ц兘鏄犲皠鎴?CSS 灏哄锛? * - 鏈韩涓嶇敾瀛愬唴瀹癸紝鐪熸鐨勫瓙鏂囨。鐢?page 灞傛覆鏌撳埌杩欎釜鍐呭鐩掗噷銆? * 涓嶆敼 deps/litehtml锛氶€氳繃 document_container::create_element 杩斿洖鎴戜滑鑷繁鐨勭被銆?*/
class el_iframe : public html_tag
{
  public:
    explicit el_iframe(const document::ptr &doc) : html_tag(doc)
    {
        m_css.set_display(display_inline_block);
    }

    bool is_replaced() const override { return true; }

    void parse_attributes() override
    {
        const char *str = get_attr("width");
        if(str && str[0]) map_to_dimension_property(_width_, str);
        str = get_attr("height");
        if(str && str[0]) map_to_dimension_property(_height_, str);
    }

    void get_content_size(size &sz, pixel_t /*max_width*/) override
    {
        sz.width  = 300;
        sz.height = 150;
        const char *str = get_attr("width");
        if(str && str[0] && str[std::strlen(str) - 1] != '%')
        {
            int v = std::atoi(str);
            if(v > 0) sz.width = v;
        }
        str = get_attr("height");
        if(str && str[0] && str[std::strlen(str) - 1] != '%')
        {
            int v = std::atoi(str);
            if(v > 0) sz.height = v;
        }
    }
};

class olive_container : public document_container
{
  public:
    bool is_dark_mode() const override
    {
        return SDL_GetSystemTheme() == SDL_SYSTEM_THEME_DARK;
    }

    render_ctx_t *ctx          = nullptr;
    int            viewport_w  = 800;
    int            viewport_h  = 600;
    std::string    base_dir;
    std::string    font_path;
    std::string    font_family = "Microsoft YaHei";
    int            default_font_size = 16;
    /* 闃舵4锛氭枃妗ｇ骇婊氬姩鍋忕Щ銆俵itehtml 鐨?on_scroll 鍙 overflow 婊氬姩瀹瑰櫒锛?     * 鏁撮〉婊氬姩寰楄嚜宸卞仛鈥斺€旀墍浠ョ粯鍒舵椂缁熶竴鎶婃枃妗ｅ潗鏍囨姮涓婂幓锛屽懡涓祴璇曟椂鍐嶅姞鍥炴潵銆?*/
    int            scroll_y = 0;
    /* 闃舵34锛歚<a href>` 鐐瑰嚮杞粰 JS 灞傦紙瑙ｆ瀽鐩稿鍦板潃銆佸垽鍚屾枃妗ｏ級锛涚┖ = 椤甸潰杩樻病寤哄紩鎿?*/
    mini_ele::js_engine *js = nullptr;
    /* litehtml 閫氳繃 set_cursor 鍛婅瘔鎴戜滑褰撳墠 CSS cursor锛屼富寰幆鎹鎹㈤紶鏍囧舰鐘?*/
    std::string    cursor;

    std::map<std::string, render_font_t *>  fonts;
    std::map<std::string, render_image_t *> images;
    /* 鍚屼竴椤甸潰鐨勫浠芥牱寮忚〃鍏辩敤涓€浠藉彉閲忚〃锛氶粯璁ゆ。绗竴娆″畾涔変负鍑嗐€?*/
    std::map<std::string, std::string> css_vars;
    /* 闃舵47锛?link integrity> 鏍￠獙瑕佸洖鍒?Lexbor 鏍戜笂鎵惧搴?link 鑺傜偣锛?     * 鐢?page_create 鍦ㄨВ鏋愬畬鎴愬悗鎸傝繘鏉ワ紝涓嶅湪 container 閲?own銆?*/
    lxb_html_document_t *lex_doc = nullptr;

    ~olive_container() override
    {
        for(auto &kv : fonts)
        {
            render_font_free(kv.second);
        }
        for(auto &kv : images)
        {
            render_image_free(kv.second);
        }
    }

    /* 闃舵25锛氬瓧浣撶紦瀛橀敭浠?瀛楀彿:瀛楅噸"鎵╂垚"family 鍒楄〃:瀛楀彿:瀛楅噸:娉ㄥ唽浠?銆?     * 娉ㄥ唽浠ｏ紙font_face_generation锛変竴鍙橈紝璇存槑椤甸潰鍙堢櫥璁颁簡鏂扮殑 @font-face锛?     * 鑰佺殑閿嚜鐒跺け鏁堬紝涓嶉渶瑕佹尐涓幓娓呫€?*/
    render_font_t *font_for(const char *family, int size_px, int bold)
    {
        std::string fam = family ? family : "";
        char        tail[64];
        std::snprintf(tail, sizeof(tail), ":%d:%d:g%d", size_px, bold, font_face_generation());
        std::string key = fam + tail;
        auto it = fonts.find(key);
        if(it != fonts.end()) return it->second;

        render_font_t *f = nullptr;

        /* family 鍒楄〃浠庡墠鍒板悗璇曪細鍛戒腑 @font-face 灏辩敤鍐呭瓨瀛椾綋锛屾病鏈夊氨璧扮郴缁熷瓧浣?*/
        size_t start = 0;
        while(start <= fam.size() && !f)
        {
            size_t comma = fam.find(',', start);
            std::string cand = fam.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
            const unsigned char *bytes = nullptr;
            int                  len   = 0;
            if(font_face_lookup(cand.c_str(), &bytes, &len) && bytes && len > 0)
            {
                std::string mem_key = "face:" + std::string(cand);
                f = render_font_load_memory(mem_key.c_str(), bytes, (size_t) len, size_px, bold);
            }
            if(comma == std::string::npos) break;
            start = comma + 1;
        }
        if(!f)
        {
            f = render_font_load(font_path.empty() ? nullptr : font_path.c_str(), size_px, bold);
            if(!f) std::fprintf(stderr, "[page] 瀛楀彿 %d 鐨勫瓧浣撳垱寤哄け璐n", size_px);
        }
        fonts[key] = f;
        return f;
    }

    std::string resolve_url(const char *src, const char *baseurl) const
    {
        if(!src) return std::string();
        std::string s(src);
        /* 闃舵17 绗笁鍗佸叚鐗囷細URL.createObjectURL 缁欐湰鍦?File 鐨?object URL銆?         * 涓嶅疄鐜?blob 娉ㄥ唽琛紝鐩存帴鎶?mini-file:///C:/... 杩樺師鎴愭湰鍦拌矾寰勩€?*/
        if(s.rfind("mini-file:///", 0) == 0)
        {
            std::string path = s.substr(13);
            for(size_t i = 0; i < path.size(); i++)
                if(path[i] == '/') path[i] = '\\';
            return path;
        }
        if(s.rfind("http://", 0) == 0 || s.rfind("https://", 0) == 0 || s.rfind("data:", 0) == 0)
        {
            return s; /* 缁濆缃戠粶璧勬簮鐩存帴浜ょ粰涓嬫父锛堝浘鐗?HTTP 鍙栧瓧鑺傚凡鏀寔锛?*/
        }
        std::string dir = base_dir;
        if(baseurl && baseurl[0])
        {
            std::string b(baseurl);
            size_t      slash = b.find_last_of("/\\");
            if(slash != std::string::npos) dir = b.substr(0, slash);
        }
        if(dir.empty()) return s;
        /* 闃舵37锛欻TTP 鏂囨。閲岀殑鏍硅矾寰勮鎷煎洖 origin锛岃€屼笉鏄嫾鍒板綋鍓嶇洰褰曞悗銆?         * 渚嬶細椤甸潰 http://host/a/b.html + "/x.png" 鈫?http://host/x.png銆?*/
        const bool http_dir = dir.compare(0, 7, "http://") == 0 || dir.compare(0, 8, "https://") == 0;
        if(http_dir)
        {
            if(s.size() > 1 && s[0] == '/' && s[1] == '/')
            {
                size_t scheme = dir.find("://");
                return (scheme == std::string::npos ? std::string("http:") : dir.substr(0, scheme + 1)) + s;
            }
            if(!s.empty() && s[0] == '/')
            {
                size_t scheme = dir.find("://");
                size_t slash  = (scheme == std::string::npos) ? std::string::npos : dir.find('/', scheme + 3);
                std::string   origin = (slash == std::string::npos) ? dir : dir.substr(0, slash);
                return origin + s;
            }
            return dir + "/" + s;
        }
        if(s.size() > 1 && (s[0] == '/' || s[0] == '\\')) return dir + s;
        return dir + "/" + s;
    }

    /* ---------------- 瀛椾綋 ---------------- */

    uint_ptr create_font(const font_description &descr, const document *, litehtml::font_metrics *fm) override
    {
        int size = (int) std::round(descr.size.value());
        if(size <= 0) size = default_font_size;
        int bold = descr.weight >= 600 ? 1 : 0;

        render_font_t *f = font_for(descr.family.c_str(), size, bold);
        if(!f) return 0;

        if(fm)
        {
            render_font_metrics m{};
            render_font_get_metrics(f, &m);
            fm->font_size   = size;
            fm->ascent      = m.ascent;
            fm->descent     = m.descent;
            fm->height      = m.height;
            fm->x_height    = m.x_height;
            fm->ch_width    = m.ch_width;
            fm->draw_spaces = m.draw_spaces != 0;
        }
        return (uint_ptr) f;
    }

    void delete_font(uint_ptr) override
    {
        /* 瀛椾綋鐢?container 缂撳瓨骞跺湪鏋愭瀯鏃剁粺涓€閲婃斁锛堣鐭?R11锛?*/
    }

    pixel_t text_width(const char *text, uint_ptr hFont) override
    {
        render_font_t *f = (render_font_t *) hFont;
        if(!f || !text) return 0;
        return (pixel_t) render_text_width(f, text);
    }

    pixel_t text_width_with_letter_spacing(const char *text, uint_ptr hFont, pixel_t spacing) override
    {
        render_font_t *f = (render_font_t *) hFont;
        if(!f || !text) return 0;
        return (pixel_t) render_text_width_spacing(f, text, (float) spacing);
    }

    void draw_text(uint_ptr hdc, const char *text, uint_ptr hFont, web_color color, const position &pos) override
    {
        render_ctx_t  *c = (render_ctx_t *) hdc;
        render_font_t *f = (render_font_t *) hFont;
        if(!c || !f || !text) return;

        render_font_metrics m{};
        render_font_get_metrics(f, &m);

        /* 瑙勭煩 R4锛歭itehtml 缁欑殑鏄鐩掗《杈癸紝鍩虹嚎 = 椤惰竟 + ascent */
        int baseline = (int) pos.y - scroll_y + m.ascent;
        int x        = (int) pos.x;
        render_draw_text(c, f, text, x, baseline, cvt_color(color));
    }

    void draw_text_with_style(uint_ptr hdc, const char *text, uint_ptr hFont, web_color color,
                              const position &pos, pixel_t spacing, const std::string &shadow) override
    {
        render_ctx_t  *c = (render_ctx_t *) hdc;
        render_font_t *f = (render_font_t *) hFont;
        if(!c || !f || !text) return;

        render_font_metrics m{};
        render_font_get_metrics(f, &m);
        int baseline = (int) pos.y - scroll_y + m.ascent;
        int x        = (int) pos.x;

        int       dx = 0, dy = 0;
        float     blur = 0.0f;
        web_color sc;
        bool      use_current = false;
        if(!shadow.empty() && parse_text_shadow(shadow, dx, dy, blur, sc, use_current))
        {
            if(use_current) sc = color;
            if(sc.alpha > 0)
            {
                int sx = x + dx;
                int sy = baseline + dy;
                if(blur <= 0.0f)
                {
                    render_draw_text_spaced(c, f, text, sx, sy, cvt_color(sc), (float) spacing);
                } else
                {
                    int   r = (int) (blur * 0.5f);
                    if(r < 1) r = 1;
                    uint32_t base = cvt_color(sc);
                    /* 9 鐐硅繎浼艰蒋闃村奖锛氫腑蹇冮噸銆佸鍦堣交锛岄伩鍏嶆暣鍧楃‖杈?*/
                    for(int j = -1; j <= 1; j++)
                        for(int i = -1; i <= 1; i++)
                        {
                            uint32_t cc = base;
                            int      a  = (int) ((base >> 24) & 0xFFu);
                            int      w  = (i == 0 && j == 0) ? 110 : 35;
                            int      na = (a * w) / 255;
                            cc          = (cc & 0x00FFFFFFu) | ((uint32_t) na << 24);
                            render_draw_text_spaced(c, f, text, sx + i * r, sy + j * r, cc,
                                                    (float) spacing);
                        }
                }
            }
        }
        render_draw_text_spaced(c, f, text, x, baseline, cvt_color(color), (float) spacing);
    }

    /* ---------------- 鑳屾櫙 / 杈规 ---------------- */

    void draw_solid_fill(uint_ptr hdc, const background_layer &layer, const web_color &color) override
    {
        render_ctx_t *c = (render_ctx_t *) hdc;
        if(!c) return;
        if(color.alpha == 0) return;

        int x = (int) layer.border_box.x;
        int y = (int) layer.border_box.y - scroll_y;
        int w = (int) layer.border_box.width;
        int h = (int) layer.border_box.height;
        if(w <= 0 || h <= 0) return;

        /* 鎺掓煡鐢細璁?WEBGLANCE_TRACE_FILL=1 鎵撳嵃姣忔瀹炲績濉厖鐨勭洅瀛愪笌棰滆壊 */
        if(std::getenv("WEBGLANCE_TRACE_FILL"))
        {
            std::fprintf(stderr, "[fill] box=(%d,%d %dx%d) clip=(%d,%d %dx%d) color=%02X%02X%02X%02X\n", x, y, w, h,
                         (int) layer.clip_box.x, (int) layer.clip_box.y - scroll_y, (int) layer.clip_box.width,
                         (int) layer.clip_box.height, color.red, color.green, color.blue, color.alpha);
        }

        render_corner cs[4];
        layer_corners(layer, cs);

        render_push_clip(c, (int) layer.clip_box.x, (int) layer.clip_box.y - scroll_y, (int) layer.clip_box.width,
                         (int) layer.clip_box.height);
        render_fill_rounded_rect(c, x, y, w, h, cs, cvt_color(color));
        render_pop_clip(c);
    }

    void draw_box_shadow(uint_ptr hdc, const background_layer &layer, const std::string &shadow) override
    {
        render_ctx_t *c = (render_ctx_t *) hdc;
        if(!c || shadow.empty() || layer.opacity <= 0.0f) return;

        if(std::getenv("WEBGLANCE_TRACE_SHADOW"))
            std::fprintf(stderr, "[shadow] '%s' box=(%d,%d %dx%d)\n", shadow.c_str(),
                         (int) layer.border_box.x, (int) layer.border_box.y - scroll_y,
                         (int) layer.border_box.width, (int) layer.border_box.height);

        /* 鍙仛澶栭槾褰辩殑绗竴鏉★細x / y / blur / spread + 棰滆壊銆傞€楀彿澶氶槾褰便€乮nset 璺宠繃銆?         * blur 鐢?8 灞傚悓蹇冨渾瑙掔煩褰㈣繎浼硷細涓績鍙犳弧 8 灞傦紝杈圭紭閫愬眰鍑忓皯銆?*/
        std::vector<std::string> tokens;
        std::string              cur;
        int                      depth = 0;
        for(char ch : shadow)
        {
            if(ch == '(') depth++;
            if(ch == ')') depth--;
            if(depth == 0 && ch == ',') break;
            if(depth == 0 && std::isspace((unsigned char) ch))
            {
                if(!cur.empty()) { tokens.push_back(cur); cur.clear(); }
            } else
            {
                cur += ch;
            }
        }
        if(!cur.empty()) tokens.push_back(cur);

        std::vector<float> lens;
        web_color          color(0, 0, 0, 0);
        bool               color_ok = false;
        bool               inset = false;
        for(const std::string &t : tokens)
        {
            if(t == "inset") { inset = true; continue; }
            if(!t.empty() && (std::isdigit((unsigned char) t[0]) || t[0] == '-' || t[0] == '+' || t[0] == '.'))
            {
                lens.push_back((float) std::atof(t.c_str()));
                continue;
            }
            std::string low;
            for(char ch : t) low += (char) std::tolower((unsigned char) ch);
            if(low.rfind("rgba(", 0) == 0 || low.rfind("rgb(", 0) == 0)
            {
                float v[4] = {0, 0, 0, 1};
                int   n    = 0;
                std::string nums;
                for(char ch : t)
                {
                    if(ch == '(') { nums.clear(); continue; }
                    if(ch == ')' || ch == ',')
                    {
                        if(!nums.empty() && n < 4) { v[n++] = (float) std::atof(nums.c_str()); nums.clear(); }
                        continue;
                    }
                    nums += ch;
                }
                if(!nums.empty() && n < 4) v[n++] = (float) std::atof(nums.c_str());
                float a = (n >= 4) ? v[3] : 1.0f;
                if(a > 1.0f) a /= 255.0f;
                color = web_color((byte) v[0], (byte) v[1], (byte) v[2], (byte) (a * 255.0f));
                color_ok = true;
                continue;
            }
            if(!t.empty() && t[0] == '#')
            {
                std::string h = t.substr(1);
                if(h.size() == 3) h = std::string(1, h[0]) + h[0] + std::string(1, h[1]) + h[1] + std::string(1, h[2]) + h[2];
                if(h.size() >= 6)
                {
                    unsigned r = (unsigned) std::strtoul(h.substr(0, 2).c_str(), nullptr, 16);
                    unsigned g = (unsigned) std::strtoul(h.substr(2, 2).c_str(), nullptr, 16);
                    unsigned b = (unsigned) std::strtoul(h.substr(4, 2).c_str(), nullptr, 16);
                    unsigned a = h.size() >= 8 ? (unsigned) std::strtoul(h.substr(6, 2).c_str(), nullptr, 16) : 255;
                    color = web_color((byte) r, (byte) g, (byte) b, (byte) a);
                    color_ok = true;
                }
                continue;
            }
            if(low == "black") { color = web_color(0, 0, 0, 255); color_ok = true; }
            else if(low == "white") { color = web_color(255, 255, 255, 255); color_ok = true; }
            else if(low == "transparent") { color = web_color(0, 0, 0, 0); color_ok = true; }
        }
        if(inset || !color_ok || lens.size() < 2 || color.alpha == 0) return;

        float dx = lens[0], dy = lens[1];
        float blur   = lens.size() > 2 ? std::max(0.0f, lens[2]) : 0.0f;
        float spread = lens.size() > 3 ? lens[3] : 0.0f;

        int x = (int) layer.border_box.x + (int) dx;
        int y = (int) layer.border_box.y - scroll_y + (int) dy;
        int w = (int) layer.border_box.width;
        int h = (int) layer.border_box.height;
        if(w <= 0 || h <= 0) return;

        uint32_t rgb = ((unsigned) color.blue << 16) | ((unsigned) color.green << 8) | (unsigned) color.red;
        float    base_alpha = color.alpha * layer.opacity;

        /* 鍙敾鐩掑瓙澶栦晶鐨勭幆甯︼細鐪熷疄 box-shadow 鐨勬暣鍧楅槾褰变細琚厓绱犺儗鏅洊浣忥紝
         * 鑰屾垜浠病鏈夌灞忓眰锛岀敾鏁村潡浼氬湪閫忔槑鍏冪礌锛堝 tab锛変笂鐣欎笅鐏板潡銆?*/
        int rings = blur > 0.0f ? 8 : 1;
        for(int i = rings - 1; i >= 0; i--)
        {
            float g_outer = spread + (blur > 0.0f ? blur * ((float) (i + 1) / (float) rings) : 0.0f);
            float g_inner = (rings == 1) ? 0.0f
                                         : spread + (blur > 0.0f ? blur * ((float) i / (float) rings) : 0.0f);
            int   o0 = (int) (g_outer + 0.5f);
            int   o1 = (int) (g_inner + 0.5f);
            if(o0 <= o1) continue;

            int thick = o0 - o1;
            int sx    = x - o0;
            int sy    = y - o0;
            int sw    = w + o0 * 2;
            int sh    = h + o0 * 2;
            uint32_t alpha = (uint32_t) (base_alpha * ((float) (rings - i) / (float) rings));
            if(rings == 1) alpha = (uint32_t) base_alpha;
            uint32_t col = (alpha << 24) | rgb;

            render_fill_rect(c, sx, sy, sw, thick, col);                      /* 涓?*/
            render_fill_rect(c, sx, y + h + o1, sw, thick, col);              /* 涓?*/
            render_fill_rect(c, sx, sy, thick, sh, col);                      /* 宸?*/
            render_fill_rect(c, x + w + o1, sy, thick, sh, col);              /* 鍙?*/
        }
    }

    void draw_outline(uint_ptr hdc, const background_layer &layer, const std::string &outline,
                      const std::string &offset_text) override
    {
        render_ctx_t *c = (render_ctx_t *) hdc;
        if(!c || outline.empty() || layer.opacity <= 0.0f) return;

        std::vector<std::string> tokens;
        std::string              cur;
        int                      depth = 0;
        for(char ch : outline)
        {
            if(ch == '(') depth++;
            if(ch == ')') depth--;
            if(depth == 0 && std::isspace((unsigned char) ch))
            {
                if(!cur.empty()) { tokens.push_back(cur); cur.clear(); }
            } else
            {
                cur += ch;
            }
        }
        if(!cur.empty()) tokens.push_back(cur);

        float    width = 0.0f;
        web_color color(0, 0, 0, 0);
        bool     color_ok = false;
        bool     solid    = false;
        bool     none     = false;
        for(const std::string &t : tokens)
        {
            if(!t.empty() && (std::isdigit((unsigned char) t[0]) || t[0] == '-' || t[0] == '+' || t[0] == '.'))
            {
                width = (float) std::atof(t.c_str());
                continue;
            }
            std::string low;
            for(char ch : t) low += (char) std::tolower((unsigned char) ch);
            if(low == "none" || low == "hidden") { none = true; continue; }
            if(low == "solid") { solid = true; continue; }
            if(low == "dashed" || low == "dotted") { solid = true; continue; }
            if(low.rfind("rgba(", 0) == 0 || low.rfind("rgb(", 0) == 0)
            {
                float v[4] = {0, 0, 0, 1};
                int   n    = 0;
                std::string nums;
                for(char ch : t)
                {
                    if(ch == '(') { nums.clear(); continue; }
                    if(ch == ')' || ch == ',')
                    {
                        if(!nums.empty() && n < 4) { v[n++] = (float) std::atof(nums.c_str()); nums.clear(); }
                        continue;
                    }
                    nums += ch;
                }
                if(!nums.empty() && n < 4) v[n++] = (float) std::atof(nums.c_str());
                float a = (n >= 4) ? v[3] : 1.0f;
                if(a > 1.0f) a /= 255.0f;
                color = web_color((byte) v[0], (byte) v[1], (byte) v[2], (byte) (a * 255.0f));
                color_ok = true;
                continue;
            }
            if(!t.empty() && t[0] == '#')
            {
                std::string h = t.substr(1);
                if(h.size() == 3) h = std::string(1, h[0]) + h[0] + std::string(1, h[1]) + h[1] + std::string(1, h[2]) + h[2];
                if(h.size() >= 6)
                {
                    unsigned r = (unsigned) std::strtoul(h.substr(0, 2).c_str(), nullptr, 16);
                    unsigned g = (unsigned) std::strtoul(h.substr(2, 2).c_str(), nullptr, 16);
                    unsigned b = (unsigned) std::strtoul(h.substr(4, 2).c_str(), nullptr, 16);
                    unsigned a = h.size() >= 8 ? (unsigned) std::strtoul(h.substr(6, 2).c_str(), nullptr, 16) : 255;
                    color = web_color((byte) r, (byte) g, (byte) b, (byte) a);
                    color_ok = true;
                }
                continue;
            }
            if(low == "black") { color = web_color(0, 0, 0, 255); color_ok = true; }
            else if(low == "white") { color = web_color(255, 255, 255, 255); color_ok = true; }
            else if(low == "transparent") { color = web_color(0, 0, 0, 0); color_ok = true; }
        }
        if(none || !solid || !color_ok || width <= 0.0f || color.alpha == 0) return;

        float offset = 0.0f;
        std::string off = offset_text;
        while(!off.empty() && std::isspace((unsigned char) off.back())) off.pop_back();
        if(!off.empty() && off.size() > 2 && off.substr(off.size() - 2) == "px")
            offset = (float) std::atof(off.substr(0, off.size() - 2).c_str());
        int t = std::max(1, (int) (width + 0.5f));
        int x = (int) layer.border_box.x;
        int y = (int) layer.border_box.y - scroll_y;
        int w = (int) layer.border_box.width;
        int h = (int) layer.border_box.height;
        int o = (int) offset;
        int ox = x - o - t;
        int oy = y - o - t;
        int ow = w + 2 * (t + o);
        int oh = h + 2 * (t + o);
        if(ow <= 0 || oh <= 0) return;

        uint32_t rgb = ((unsigned) color.blue << 16) | ((unsigned) color.green << 8) | (unsigned) color.red;
        uint32_t alpha = (uint32_t) (color.alpha * layer.opacity);
        uint32_t col = (alpha << 24) | rgb;
        render_fill_rect(c, ox, oy, ow, t, col);               /* 涓?*/
        render_fill_rect(c, ox, y + h + o, ow, t, col);        /* 涓?*/
        render_fill_rect(c, ox, oy, t, oh, col);               /* 宸?*/
        render_fill_rect(c, x + w + o, oy, t, oh, col);        /* 鍙?*/
    }

    void draw_borders(uint_ptr hdc, const borders &borders, const position &draw_pos, bool /*root*/) override
    {
        render_ctx_t *c = (render_ctx_t *) hdc;
        if(!c) return;

        int lw = (int) borders.left.width;
        int tw = (int) borders.top.width;
        int rw = (int) borders.right.width;
        int bw = (int) borders.bottom.width;
        if(lw <= 0 && tw <= 0 && rw <= 0 && bw <= 0) return;

        int x = (int) draw_pos.x;
        int y = (int) draw_pos.y - scroll_y;
        int w = (int) draw_pos.width;
        int h = (int) draw_pos.height;

        /* litehtml 鍦ㄨ皟鐢ㄦ湰鍥炶皟鍓嶅凡缁忔妸鍥涜鍦嗚绠楀ソ锛堣 html_tag.cpp 閲?bdr.radius 鐨勮祴鍊硷級 */
        render_corner cs[4];
        cs[0].rx = (float) borders.radius.top_left_x.value();
        cs[0].ry = (float) borders.radius.top_left_y.value();
        cs[1].rx = (float) borders.radius.top_right_x.value();
        cs[1].ry = (float) borders.radius.top_right_y.value();
        cs[2].rx = (float) borders.radius.bottom_right_x.value();
        cs[2].ry = (float) borders.radius.bottom_right_y.value();
        cs[3].rx = (float) borders.radius.bottom_left_x.value();
        cs[3].ry = (float) borders.radius.bottom_left_y.value();

        bool rounded = cs[0].rx > 0.0f || cs[0].ry > 0.0f || cs[1].rx > 0.0f || cs[1].ry > 0.0f ||
                       cs[2].rx > 0.0f || cs[2].ry > 0.0f || cs[3].rx > 0.0f || cs[3].ry > 0.0f;

        render_push_clip(c, x, y, w, h);
        if(rounded)
        {
            render_stroke_rounded_borders(c, x, y, w, h, lw, tw, rw, bw, cs, cvt_color(borders.left.color),
                                          cvt_color(borders.top.color), cvt_color(borders.right.color),
                                          cvt_color(borders.bottom.color));
        } else
        {
            render_stroke_sides(c, x, y, w, h, lw, tw, rw, bw, cvt_color(borders.left.color),
                                cvt_color(borders.top.color), cvt_color(borders.right.color),
                                cvt_color(borders.bottom.color));
        }
        render_pop_clip(c);
    }

    /* 鎶?litehtml 鐨?color_points 杞垚鍏夋爡灞傜殑 stop 鏁扮粍锛堥鑹茶浆鎹㈠彧鍦ㄨ繖閲屽仛锛岃鐭?R3锛?*/
    static void build_stops(const std::vector<background_layer::color_point> &pts,
                            std::vector<render_gradient_stop>                &out)
    {
        out.clear();
        out.reserve(pts.size());
        for(const auto &cp : pts)
        {
            render_gradient_stop s;
            s.offset = cp.offset;
            s.color  = cvt_color(cp.color);
            out.push_back(s);
        }
    }

    void draw_linear_gradient(uint_ptr hdc, const background_layer &layer,
                              const background_layer::linear_gradient &gradient) override
    {
        render_ctx_t *c = (render_ctx_t *) hdc;
        if(!c || gradient.color_points.empty()) return;

        std::vector<render_gradient_stop> stops;
        build_stops(gradient.color_points, stops);

        int x = (int) layer.border_box.x;
        int y = (int) layer.border_box.y - scroll_y;
        int w = (int) layer.border_box.width;
        int h = (int) layer.border_box.height;
        if(w <= 0 || h <= 0) return;

        render_corner cs[4];
        layer_corners(layer, cs);

        render_push_clip(c, (int) layer.clip_box.x, (int) layer.clip_box.y - scroll_y, (int) layer.clip_box.width,
                         (int) layer.clip_box.height);
        render_fill_linear_gradient(c, x, y, w, h, cs, gradient.start.x, gradient.start.y - scroll_y, gradient.end.x,
                                    gradient.end.y - scroll_y, stops.data(), (int) stops.size());
        render_pop_clip(c);
    }

    void draw_radial_gradient(uint_ptr hdc, const background_layer &layer,
                              const background_layer::radial_gradient &gradient) override
    {
        render_ctx_t *c = (render_ctx_t *) hdc;
        if(!c || gradient.color_points.empty()) return;

        std::vector<render_gradient_stop> stops;
        build_stops(gradient.color_points, stops);

        int x = (int) layer.border_box.x;
        int y = (int) layer.border_box.y - scroll_y;
        int w = (int) layer.border_box.width;
        int h = (int) layer.border_box.height;
        if(w <= 0 || h <= 0) return;

        render_corner cs[4];
        layer_corners(layer, cs);

        render_push_clip(c, (int) layer.clip_box.x, (int) layer.clip_box.y - scroll_y, (int) layer.clip_box.width,
                         (int) layer.clip_box.height);
        render_fill_radial_gradient(c, x, y, w, h, cs, gradient.position.x, gradient.position.y - scroll_y,
                                    gradient.radius.x, gradient.radius.y, stops.data(), (int) stops.size());
        render_pop_clip(c);
    }

    void draw_conic_gradient(uint_ptr hdc, const background_layer &layer,
                             const background_layer::conic_gradient &gradient) override
    {
        render_ctx_t *c = (render_ctx_t *) hdc;
        if(!c || gradient.color_points.empty()) return;

        std::vector<render_gradient_stop> stops;
        build_stops(gradient.color_points, stops);

        int x = (int) layer.border_box.x;
        int y = (int) layer.border_box.y - scroll_y;
        int w = (int) layer.border_box.width;
        int h = (int) layer.border_box.height;
        if(w <= 0 || h <= 0) return;

        render_corner cs[4];
        layer_corners(layer, cs);

        render_push_clip(c, (int) layer.clip_box.x, (int) layer.clip_box.y - scroll_y, (int) layer.clip_box.width,
                         (int) layer.clip_box.height);
        render_fill_conic_gradient(c, x, y, w, h, cs, gradient.position.x, gradient.position.y - scroll_y, gradient.angle,
                                   gradient.radius, stops.data(), (int) stops.size());
        render_pop_clip(c);
    }

    void draw_list_marker(uint_ptr hdc, const list_marker &marker) override
    {
        render_ctx_t *c = (render_ctx_t *) hdc;
        if(!c) return;

        int x = (int) marker.pos.x;
        int y = (int) marker.pos.y - scroll_y;
        int w = (int) marker.pos.width;
        int h = (int) marker.pos.height;
        uint32_t color = cvt_color(marker.color);

        switch(marker.marker_type)
        {
        case list_style_type_disc:
            render_fill_circle(c, x + w / 2, y + h / 2, (w < h ? w : h) / 2, color);
            break;
        case list_style_type_circle:
            render_fill_circle(c, x + w / 2, y + h / 2, (w < h ? w : h) / 2, color);
            break;
        case list_style_type_square:
            render_fill_rect(c, x, y, w, h, color);
            break;
        default:
            break;
        }
    }

    /* ---------------- 鍥剧墖 ---------------- */

    /* 闃舵17 绗笁鍗佷竴鐗囷細data:image/...;base64,... 鐨勫唴鑱斿浘鐗囥€?     * 鍙仛瑙ｇ爜锛屼笉鍋氭牸寮忔帹鏂紱瑙ｅ嚭鏉ョ殑瀛楄妭浜ょ粰 render_image_load_memory銆?*/
    static int b64_value(char c)
    {
        if(c >= 'A' && c <= 'Z') return c - 'A';
        if(c >= 'a' && c <= 'z') return c - 'a' + 26;
        if(c >= '0' && c <= '9') return c - '0' + 52;
        if(c == '+') return 62;
        if(c == '/') return 63;
        return -1;
    }

    static bool decode_data_url(const std::string &url, std::vector<unsigned char> &out, std::string &hint)
    {
        if(url.rfind("data:", 0) != 0) return false;
        size_t comma = url.find(',');
        if(comma == std::string::npos) return false;
        std::string header = url.substr(5, comma - 5);
        bool        base64 = header.find(";base64") != std::string::npos;
        size_t      semi   = header.find(';');
        hint = semi == std::string::npos ? header : header.substr(0, semi);
        std::string payload = url.substr(comma + 1);
        out.clear();
        if(base64)
        {
            uint32_t acc  = 0;
            int      bits = 0;
            for(char ch : payload)
            {
                if(std::isspace((unsigned char) ch)) continue;
                int v = b64_value(ch);
                if(v < 0) continue;
                acc = (acc << 6) | (uint32_t) v;
                bits += 6;
                while(bits >= 8)
                {
                    bits -= 8;
                    out.push_back((unsigned char) ((acc >> bits) & 0xFF));
                }
            }
            return !out.empty();
        }
        for(size_t i = 0; i < payload.size(); i++)
        {
            if(payload[i] == '%' && i + 2 < payload.size())
            {
                auto hex = [](char c) -> int {
                    if(c >= '0' && c <= '9') return c - '0';
                    if(c >= 'a' && c <= 'f') return c - 'a' + 10;
                    if(c >= 'A' && c <= 'F') return c - 'A' + 10;
                    return -1;
                };
                int hi = hex(payload[i + 1]), lo = hex(payload[i + 2]);
                if(hi >= 0 && lo >= 0)
                {
                    out.push_back((unsigned char) ((hi << 4) | lo));
                    i += 2;
                    continue;
                }
            }
            out.push_back((unsigned char) payload[i]);
        }
        return !out.empty();
    }

    static render_image_t *image_from_url(const std::string &url)
    {
        if(url.rfind("data:", 0) == 0)
        {
            std::vector<unsigned char> bytes;
            std::string                hint;
            if(!decode_data_url(url, bytes, hint)) return nullptr;
            return render_image_load_memory(bytes.data(), (int) bytes.size(), hint.c_str());
        }
        if(url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0)
        {
            /* 闃舵17 绗笁鍗佷簩鐗囷細杩滅▼鍥剧墖璧?WinHTTP 鍙栧瓧鑺傦紝鍐嶈蛋鍐呭瓨瑙ｇ爜銆?             * 鍗曞紶 5 绉掕秴鏃讹紱澶辫触灏辫繑鍥?nullptr锛屼笉褰卞搷鏁撮〉甯冨眬銆?*/
            char *body = nullptr;
            char *headers = nullptr;
            int   len = 0, status = 0;
            char  err[256] = {0};
            int rc = mini_ele_http_request(url.c_str(), "GET", nullptr, nullptr, 0, 5000,
                                           &body, &len, &status, &headers, nullptr, err, (int) sizeof(err));
            render_image_t *img = nullptr;
            if(rc == 0 && status >= 200 && status < 300 && body && len > 0)
            {
                img = render_image_load_memory((const unsigned char *) body, len, url.c_str());
            }
            if(body) mini_ele_bytes_free(body);
            if(headers) mini_ele_bytes_free(headers);
            return img;
        }
        return render_image_load(url.c_str());
    }

    /* 闃舵17 绗洓鍗佺墖锛氱粰 JS 鐨?naturalWidth/naturalHeight 鏌ュ師濮嬪昂瀵搞€?     * 鏈湴鏂囦欢鍜?data URI 鍙互褰撳満瑙ｇ爜锛沨ttp(s) 鍙煡宸茬粡鍔犺浇杩囩殑缂撳瓨锛岄伩鍏?     * 鍦ㄥ睘鎬ц鍙栭噷鍚屾绛夌綉缁溿€?*/
    int intrinsic_size(const char *src, int *out_w, int *out_h)
    {
        if(!src || !src[0]) return 0;
        std::string url = resolve_url(src, nullptr);
        auto        it  = images.find(url);
        render_image_t *img = it == images.end() ? nullptr : it->second;
        if(!img)
        {
            if(url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0) return 0;
            img = image_from_url(url);
            if(!img) return 0;
            images[url] = img;
        }
        if(out_w) *out_w = render_image_width(img);
        if(out_h) *out_h = render_image_height(img);
        return 1;
    }

    /* 闃舵64锛氱粰 WebGL 鐨?HTMLImageElement 绾圭悊婧愬€熷儚绱犮€傚拰 intrinsic_size 鍏辩敤涓€浠借В鐮佺紦瀛橈紝
     * 杩斿洖鐨勬寚閽堝綊缂撳瓨鎵€鏈夈€俬ttp(s) 鏈紦瀛樻椂璧板悓姝ュ姞杞斤紝涓嶈拷姹傛祻瑙堝櫒鐨勫紓姝?CORS 璇箟銆?*/
    int image_pixels(const char *src, int *out_w, int *out_h, const unsigned char **out_rgba)
    {
        if(out_w) *out_w = 0;
        if(out_h) *out_h = 0;
        if(out_rgba) *out_rgba = nullptr;
        if(!src || !src[0]) return 0;
        std::string url = resolve_url(src, nullptr);
        auto        it  = images.find(url);
        render_image_t *img = it == images.end() ? nullptr : it->second;
        if(!img)
        {
            img = image_from_url(url);
            if(!img) return 0;
            images[url] = img;
        }
        if(out_w) *out_w = render_image_width(img);
        if(out_h) *out_h = render_image_height(img);
        if(out_rgba) *out_rgba = render_image_rgba(img);
        return *out_rgba ? 1 : 0;
    }

    void load_image(const char *src, const char *baseurl, bool) override
    {
        std::string url = resolve_url(src, baseurl);
        if(url.empty() || images.count(url)) return;
        render_image_t *img = image_from_url(url);
        images[url]         = img ? img : nullptr;
        if(!img)
        {
            std::fprintf(stderr, "[page] 鍥剧墖鍔犺浇澶辫触锛?s\n", url.c_str());
        }
    }

    void get_image_size(const char *src, const char *baseurl, size &sz) override
    {
        std::string     url = resolve_url(src, baseurl);
        render_image_t *img = nullptr;
        auto            it  = images.find(url);
        if(it != images.end())
        {
            img = it->second;
        } else
        {
            img = image_from_url(url);
            images[url] = img;
        }
        if(img)
        {
            sz = size((pixel_t) render_image_width(img), (pixel_t) render_image_height(img));
        } else
        {
            sz = size((pixel_t) 0, (pixel_t) 0);
        }
    }

    void draw_image(uint_ptr hdc, const background_layer &layer, const std::string &url,
                    const std::string &baseurl) override
    {
        render_ctx_t *c = (render_ctx_t *) hdc;
        if(!c) return;

        /* litehtml 鎶?src 鍜?baseurl 鍒嗗紑浼狅紱images 琛ㄦ槸鎸?resolve_url 鍚庣殑瀹屾暣璺緞瀛樼殑锛?         * 杩欓噷蹇呴』鐢ㄥ悓涓€鍙ｅ緞鎷间竴娆★紝鍚﹀垯 `<img>` 姘歌繙鏌ヤ笉鍒板凡缁忓姞杞藉ソ鐨勫浘鍍忋€?*/
        std::string key = resolve_url(url.c_str(), baseurl.c_str());
        auto        it  = images.find(key);
        if(it == images.end() || !it->second) return;

        int x = (int) layer.origin_box.x;
        int y = (int) layer.origin_box.y - scroll_y;
        int w = (int) layer.origin_box.width;
        int h = (int) layer.origin_box.height;
        if(w <= 0 || h <= 0) return;

        int dw = w, dh = h, dx = x, dy = y;
        std::string fit = layer.object_fit;
        for(char &ch : fit) ch = (char) std::tolower((unsigned char) ch);
        int iw = render_image_width(it->second);
        int ih = render_image_height(it->second);
        if(iw > 0 && ih > 0 && (fit == "cover" || fit == "contain" || fit == "none" || fit == "scale-down"))
        {
            float box_ratio = (float) w / (float) h;
            float img_ratio = (float) iw / (float) ih;
            if(fit == "none")
            {
                dw = iw;
                dh = ih;
            } else if(fit == "contain" || (fit == "scale-down" && (iw > w || ih > h)))
            {
                if(img_ratio > box_ratio) { dw = w; dh = (int) ((float) w / img_ratio); }
                else                       { dh = h; dw = (int) ((float) h * img_ratio); }
            } else if(fit == "scale-down")
            {
                dw = iw;
                dh = ih;
            } else
            {
                if(img_ratio > box_ratio) { dh = h; dw = (int) ((float) h * img_ratio); }
                else                       { dw = w; dh = (int) ((float) w / img_ratio); }
            }
            dx = x + (w - dw) / 2;
            dy = y + (h - dh) / 2;

            std::string op = layer.object_position;
            for(char &ch : op) ch = (char) std::tolower((unsigned char) ch);
            std::vector<std::string> pt;
            std::string              pw;
            for(char ch : op)
            {
                if(std::isspace((unsigned char) ch))
                {
                    if(!pw.empty()) { pt.push_back(pw); pw.clear(); }
                } else
                {
                    pw += ch;
                }
            }
            if(!pw.empty()) pt.push_back(pw);

            auto place = [](const std::string &tok, int free, float &out) -> bool {
                if(tok == "left" || tok == "top") { out = 0.0f; return true; }
                if(tok == "right" || tok == "bottom") { out = (float) free; return true; }
                if(tok == "center") { out = (float) free / 2.0f; return true; }
                if(!tok.empty() && tok.back() == '%')
                {
                    out = (float) free * (float) std::atof(tok.substr(0, tok.size() - 1).c_str()) / 100.0f;
                    return true;
                }
                if(tok.size() > 2 && tok.substr(tok.size() - 2) == "px")
                {
                    out = (float) std::atof(tok.substr(0, tok.size() - 2).c_str());
                    return true;
                }
                return false;
            };

            float px = (float) (w - dw) / 2.0f;
            float py = (float) (h - dh) / 2.0f;
            auto  is_x_kw = [](const std::string &s) { return s == "left" || s == "right"; };
            auto  is_y_kw = [](const std::string &s) { return s == "top" || s == "bottom"; };
            if(pt.size() >= 2)
            {
                std::string a = pt[0], b = pt[1];
                if(is_y_kw(a) && is_x_kw(b)) std::swap(a, b);
                if(place(a, w - dw, px) && place(b, h - dh, py))
                {
                    dx = x + (int) px;
                    dy = y + (int) py;
                }
            } else if(pt.size() == 1)
            {
                if(is_y_kw(pt[0]))
                {
                    if(place(pt[0], h - dh, py)) dy = y + (int) py;
                } else if(place(pt[0], w - dw, px))
                {
                    dx = x + (int) px;
                }
            }
        }

        render_push_clip(c, (int) layer.clip_box.x, (int) layer.clip_box.y - scroll_y, (int) layer.clip_box.width,
                         (int) layer.clip_box.height);
        render_corner cs[4];
        layer_corners(layer, cs);
        if(std::getenv("WEBGLANCE_TRACE_IMAGE"))
            std::fprintf(stderr,
                         "[img] url=%s origin=(%d,%d %dx%d) border=(%d,%d %dx%d) r=(%.1f,%.1f)/(%.1f,%.1f)\n",
                         key.c_str(), (int) layer.origin_box.x, (int) layer.origin_box.y - scroll_y,
                         (int) layer.origin_box.width, (int) layer.origin_box.height, (int) layer.border_box.x,
                         (int) layer.border_box.y - scroll_y, (int) layer.border_box.width,
                         (int) layer.border_box.height, cs[0].rx, cs[0].ry, cs[1].rx, cs[1].ry);
        bool rounded = false;
        for(int i = 0; i < 4; i++)
            if(cs[i].rx > 0.0f || cs[i].ry > 0.0f) rounded = true;
        if(rounded)
            render_draw_image_rounded(c, it->second, dx, dy, dw, dh, layer.opacity,
                                      (int) layer.border_box.x, (int) layer.border_box.y - scroll_y,
                                      (int) layer.border_box.width, (int) layer.border_box.height, cs);
        else
            render_draw_image(c, it->second, dx, dy, dw, dh, layer.opacity);
        render_pop_clip(c);
    }

    /* ---------------- 瑁佸壀 ---------------- */

    void set_clip(const position &pos, const border_radiuses &radius) override
    {
        if(!ctx) return;
        render_corner cs[4];
        cs[0].rx = (float) radius.top_left_x;
        cs[0].ry = (float) radius.top_left_y;
        cs[1].rx = (float) radius.top_right_x;
        cs[1].ry = (float) radius.top_right_y;
        cs[2].rx = (float) radius.bottom_right_x;
        cs[2].ry = (float) radius.bottom_right_y;
        cs[3].rx = (float) radius.bottom_left_x;
        cs[3].ry = (float) radius.bottom_left_y;
        render_push_clip_rounded(ctx, (int) pos.x, (int) pos.y - scroll_y, (int) pos.width,
                                 (int) pos.height, cs);
    }

    void del_clip() override
    {
        if(!ctx) return;
        render_pop_clip(ctx);
    }

    /* ---------------- 鐜 ---------------- */

    pixel_t pt_to_px(float pt) const override
    {
        return pt * 96.0f / 72.0f;
    }

    pixel_t get_default_font_size() const override
    {
        return (pixel_t) default_font_size;
    }

    const char *get_default_font_name() const override
    {
        return font_family.c_str();
    }

    void get_viewport(position &viewport) const override
    {
        viewport = position((pixel_t) 0, (pixel_t) 0, (pixel_t) viewport_w, (pixel_t) viewport_h);
    }

    void get_media_features(media_features &media) const override
    {
        position client;
        get_viewport(client);
        media.type        = media_type_screen;
        media.width       = client.width;
        media.height      = client.height;
        media.device_width  = client.width;
        media.device_height = client.height;
        media.color       = 8;
        media.monochrome  = 0;
        media.color_index = 0;
        media.resolution  = 96;
    }

    void get_language(std::string &language, std::string &culture) const override
    {
        language = "zh-CN";
        culture  = "zh-CN";
    }

    void set_caption(const char *) override
    {
    }

    void set_base_url(const char *base_url) override
    {
        if(base_url && base_url[0])
        {
            std::string b(base_url);
            size_t      slash = b.find_last_of("/\\");
            if(slash != std::string::npos) base_dir = b.substr(0, slash);
        }
    }

    void link(const std::shared_ptr<document> &, const element::ptr &) override
    {
    }

    void on_anchor_click(const char *url, const element::ptr &el) override
    {
        if(!js || !url || !url[0]) return;
        /* 闃舵36锛歚target=_blank` 寮€鍚屼竴涓繘绋嬮噷鐨勬柊鏍囩锛涙爣绛捐嚜宸辩殑鏂囨。鍘嗗彶
         * 鐢变富寰幆鐨?tab_slot 鎺ョ銆傚叾瀹?target锛坃self/_top/鍛藉悕绐楀彛锛変粛鎸?         * 褰撳墠鏍囩澶勭悊锛屼笉鍋囪鏈?WindowProxy銆?*/
        const char *target = el ? el->get_attr("target") : nullptr;
        if(target && target[0] && _stricmp(target, "_blank") == 0 &&
           mini_ele::js_engine_request_new_tab(js, url))
            return;
        /* 闃舵34锛氫氦缁?JS 鐨?location 璇箟銆傚悓鏂囨。锛?鐗囨锛夎蛋鐪熸爤锛涜法鏂囨。鐢?         * js_host.request_navigation 璁颁竴绗旓紝涓诲惊鐜笅涓€甯ч噸寤洪〉闈€?*/
        mini_ele::js_engine_request_navigation(js, url, 0);
    }

    void on_mouse_event(const element::ptr &, mouse_event event) override
    {
        /* 闃舵4锛氶紶鏍囪繘鍑哄厓绱犮€俵itehtml 鍙粰 enter/leave锛孞S 渚х殑 mouseover/mouseout
         * 鐢?page_mouse_move 缁熶竴娲惧彂锛堥偅閲岃兘鎷垮埌鍧愭爣锛屼笖涓€娆＄Щ鍔ㄥ彧澶勭悊涓€涓洰鏍囷級銆?*/
        if(std::getenv("WEBGLANCE_TRACE_EVENT"))
        {
            std::fprintf(stderr, "[event] %s\n", event == mouse_event_enter ? "enter" : "leave");
        }
    }

    void set_cursor(const char *cursor_name) override
    {
        cursor = cursor_name ? cursor_name : "";
    }

    void transform_text(std::string &, text_transform) override
    {
        /* 闃舵4 鍐嶅仛 text-transform */
    }

    /* 闃舵47锛?link rel=stylesheet integrity="..."> 鐨勬憳瑕併€俵itehtml 鐨?     * import_css 鍙粰 URL锛屼笉缁欏厓绱犲睘鎬э紱杩欓噷鎸夎В鏋愬悗鐨?Lexbor 鏍戝弽鏌ャ€?     * 鍚屼竴 URL 鏈夊鏉?link 鏃讹紝浠讳竴鏉″甫 integrity 灏辫繑鍥炲畠銆?*/
    std::string link_integrity_for(const std::string &resolved, const std::string &baseurl) const
    {
        if(!lex_doc || resolved.empty()) return std::string();
        struct walker
        {
            const olive_container *self;
            const std::string &resolved;
            const std::string &baseurl;
            std::string found;

            void visit(lxb_dom_node_t *n)
            {
                if(!n || !found.empty()) return;
                if(n->type == LXB_DOM_NODE_TYPE_ELEMENT)
                {
                    lxb_dom_element_t *el = lxb_dom_interface_element(n);
                    size_t             nl = 0;
                    const unsigned char *tag = lxb_dom_element_local_name(el, &nl);
                    if(tag && nl == 4 && std::strncmp((const char *) tag, "link", 4) == 0)
                    {
                        size_t rel_len = 0, href_len = 0, sri_len = 0;
                        const unsigned char *rel = lxb_dom_element_get_attribute(
                            el, (const unsigned char *) "rel", 3, &rel_len);
                        const unsigned char *href = lxb_dom_element_get_attribute(
                            el, (const unsigned char *) "href", 4, &href_len);
                        const unsigned char *sri = lxb_dom_element_get_attribute(
                            el, (const unsigned char *) "integrity", 9, &sri_len);
                        if(rel && href && sri && sri[0])
                        {
                            std::string rel_text((const char *) rel);
                            if(rel_text.find("stylesheet") != std::string::npos)
                            {
                                std::string abs = self->resolve_url((const char *) href, baseurl.c_str());
                                if(abs == resolved)
                                {
                                    found.assign((const char *) sri);
                                    return;
                                }
                            }
                        }
                    }
                }
                for(lxb_dom_node_t *c = n->first_child; c; c = c->next) visit(c);
            }
        } w{this, resolved, baseurl, std::string()};
        w.visit(mini_ele::lexbor_document_node(lex_doc));
        return w.found;
    }

    void import_css(std::string &text, const std::string &url, std::string &baseurl) override
    {
        std::string path = resolve_url(url.c_str(), baseurl.c_str());
        if(!path.empty() && (path.compare(0, 7, "http://") == 0 || path.compare(0, 8, "https://") == 0))
        {
            /* 闃舵37锛?link rel=stylesheet> 涓?CSS @import 鐨勭綉缁滃垎鏀€?             * 鍙帴 2xx锛涙牱寮忚〃澶辫触鏃舵竻绌?text锛屼笉璁?404 鐨?HTML 姹℃煋鏍峰紡銆?*/
            char *body    = nullptr;
            int   len     = 0;
            int   status  = 0;
            char *headers = nullptr;
            char  err[256] = {0};
            /* 闃舵47锛氭牱寮忚〃鏄瓙璧勬簮璇锋眰锛孲ameSite 涓婁笅鏂囩敤鏂囨。 URL銆?*/
            mini_ele_cookie_set_context(baseurl.c_str(), "GET", 0);
            int rc = mini_ele_http_request(path.c_str(), "GET", nullptr, nullptr, 0, 15000, &body, &len,
                                           &status, &headers, nullptr, err, (int) sizeof err);
            if(headers) mini_ele_bytes_free(headers);
            if(rc == 0 && status >= 200 && status < 300 && body && len > 0)
            {
                std::string integrity = link_integrity_for(path, baseurl);
                if(!integrity.empty())
                {
                    char sri_err[256] = {0};
                    if(!mini_ele_sri_verify(body, len, integrity.c_str(), sri_err, (int) sizeof sri_err))
                    {
                        std::fprintf(stderr, "[sri] 澶栭摼鏍峰紡琛ㄨ鎷掔粷锛?s锛?s锛塡n", path.c_str(),
                                     sri_err[0] ? sri_err : "SRI 鏍￠獙澶辫触");
                        text.clear();
                        if(body) mini_ele_bytes_free(body);
                        return;
                    }
                }
                text.assign(body, (size_t) len);
                baseurl = path;
                resolve_css_vars(text, css_vars);
                font_face_scan_css_with_base(text.c_str(), text.size(), path.c_str());
            }
            else
            {
                std::fprintf(stderr, "[page] 缃戠粶 @import 澶辫触锛?s锛?s锛孒TTP %d锛塡n", path.c_str(),
                             err[0] ? err : "鏈煡鍘熷洜", status);
                text.clear();
            }
            if(body) mini_ele_bytes_free(body);
        }
        else if(!path.empty() && file_exists(path))
        {
            std::string css = read_text_file(path);
            std::string integrity = link_integrity_for(path, baseurl);
            if(!integrity.empty())
            {
                char sri_err[256] = {0};
                if(!mini_ele_sri_verify(css.data(), (int) css.size(), integrity.c_str(), sri_err,
                                        (int) sizeof sri_err))
                {
                    std::fprintf(stderr, "[sri] 澶栭摼鏍峰紡琛ㄨ鎷掔粷锛?s锛?s锛塡n", path.c_str(),
                                 sri_err[0] ? sri_err : "SRI 鏍￠獙澶辫触");
                    text.clear();
                    return;
                }
            }
            baseurl = path;
            text    = css;
            /* 鏍峰紡琛ㄤ竴杩涙潵灏卞睍寮€ var()锛歭itehtml 涓嶈鍙橀噺锛屾櫄涓€姝ュ氨鏁存潯澹版槑澶辨晥銆?*/
            resolve_css_vars(text, css_vars);
            font_face_scan_css_with_base(text.c_str(), text.size(), path.c_str());
        } else
        {
            std::fprintf(stderr, "[page] @import 澶辫触锛?s\n", path.c_str());
            text.clear();
        }
    }

    element::ptr create_element(const char *tag_name, const string_map &, const std::shared_ptr<document> &doc) override
    {
        /* 闃舵49锛歩frame 浜ょ粰鑷畾涔夋浛鎹㈠厓绱狅紱鍏朵綑鏍囩浠嶈繑鍥?nullptr锛?         * 璁?litehtml 璧板畠鑷繁鐨?el_para / el_image / el_style 绛夌壒鍖栫被銆?*/
        if(tag_name && std::strcmp(tag_name, "iframe") == 0)
            return std::make_shared<el_iframe>(doc);
        return nullptr;
    }
};

} /* namespace */

struct page;
/* 闃舵50锛歩frame sandbox 浣嶃€傜己鐪侊紙鏈?sandbox 灞炴€т絾涓嶅甫浠讳綍 allow-*锛夊叏閮ㄥ叧闂紱
 * 娌″啓 sandbox 灞炴€ф椂杩欎簺浣嶄笉鍙備笌鍒ゆ柇銆?*/
enum
{
    kSandboxScripts    = 1u << 0,
    kSandboxSameOrigin = 1u << 1,
    kSandboxForms      = 1u << 2,
    kSandboxTopNav     = 1u << 3,
    kSandboxPopups     = 1u << 4,
    kSandboxModals     = 1u << 5,
    kSandboxPointer    = 1u << 6,
};

/* 闃舵49锛氫竴涓?iframe 鐨勫涓昏褰曘€俵itehtml 鍙粰鐭╁舰锛岃繖閲屾寔鏈夊瓙 page 涓庢秷鎭韩浠姐€?*/
struct embedded_frame
{
    lxb_dom_node_t *node = nullptr;
    page           *child = nullptr; /* 瀛?page 鐢辩埗 page own */
    std::string     id;
    std::string     src;        /* 宸茶В鏋愮殑缁濆 URL锛涘姩鎬?src 鐢ㄥ畠姣斿 */
    std::string     srcdoc;     /* srcdoc 鍘熷€硷紱鍔ㄦ€佹敼瀹冧篃瑕侀噸杞?*/
    std::string     origin;
    unsigned        sandbox_flags = 0; /* 闃舵50锛歛llow-* 浣嶏紱0 涓?present=1 琛ㄧず鍏ㄧ */
    int             sandbox_present = 0;
    int             opaque_origin   = 0; /* sandbox 鏈?allow-same-origin锛歰rigin 鎸?"null" */
    int             failed = 0;
};

/* 闃舵49锛氳法 iframe 鐨勬秷鎭槦鍒椼€俿ource_id 涓虹┖ = 鏉ヨ嚜鐖剁獥鍙ｏ紱
 * 闈炵┖ = 鏉ヨ嚜鏌愪釜瀛?frame锛堢埗椤垫敹鍒版椂鐢ㄥ畠閲嶅缓 MessageEvent.source锛夈€?*/
struct frame_message
{
    std::string json;
    std::string origin;
    std::string source_id;
};

/* 闃舵8锛氫竴涓厓绱犵殑甯冨眬蹇収鏉＄洰锛堟枃妗ｅ潗鏍?+ 鍐呭鎸囩汗锛岃 lexbor_node_signature锛?*/
struct page_snap
{
    lxb_dom_node_t *node = nullptr;
    int             x = 0, y = 0, w = 0, h = 0;
    /* 瀛愭爲瀹為檯缁樺埗鑼冨洿锛堝惈婧㈠嚭鐨勫瓧褰級锛岀敤浜?鏃у唴瀹硅鎿︽帀澶氬皯" */
    int             sx0 = 0, sy0 = 0, sx1 = 0, sy1 = 0;
    uint32_t        sig = 0;
};

/* 闃舵10锛氫竴涓鍣ㄧ殑婊氬姩浣嶇疆锛堥噸寤哄墠鎷嶃€侀噸寤哄悗鎸夎妭鐐规惉鍥炲幓锛岃 scroll_state_save锛?*/
struct page_scroll_state
{
    lxb_dom_node_t *node = nullptr;
    int             top = 0;
    int             left = 0;
};

struct page {
    document::ptr   doc;    olive_container *cont = nullptr;
    int              width = 0;
    int              height = 0;
    uint32_t         background = 0xFFFFFFFFu;    /* 闃舵3锛氬彲鍙?DOM 褰?Lexbor 鎸佹湁銆侸S 鏀瑰畬瀹冿紝灏辨寜瀹冮噸寤?doc锛坙itehtml 鐨?     * rebuild_render_tree 鏄鏈夌殑锛屽彧鑳芥暣妫甸噸寤猴級銆傛病鏈夎剼鏈椂杩欓噷鏄?raw 瑙ｆ瀽缁撴灉銆?*/
    lxb_html_document_t *lex = nullptr;
    /* 闃舵4锛欽S 杩愯鏃堕殢椤甸潰甯搁┗锛坅ddEventListener 鐨勫洖璋冭娲诲埌椤甸潰缁撴潫锛?*/
    mini_ele::js_engine *js = nullptr;
    /* 闃舵7锛氫氦缁?JS 鐨勬粴鍔ㄤ綅缃挬瀛愶紙JS 灞傚彧璁よ繖涓変釜鍑芥暟鎸囬拡锛屼笉璁よ瘑 litehtml锛?*/
    mini_ele::js_host    js_host{};
    /* litehtml 鍏冪礌 鈫?Lexbor 鑺傜偣锛涙瘡娆￠噸寤烘枃妗ｆ椂閲嶅～锛屽懡涓祴璇曢潬瀹冨弽鏌?*/
    mini_ele::element_node_map map;
    int             scroll_y  = 0;
    lxb_dom_node_t *down_node = nullptr; /* lbutton_down 鏃剁殑鐩爣锛岀敤浜庡垽瀹?click */
    lxb_dom_node_t *over_node = nullptr; /* 褰撳墠鎮仠鐩爣锛岀敤浜?mouseover/mouseout */
    /* 闃舵12锛氶敭鐩樹簨浠剁殑鎺ユ敹鐩爣锛堢劍鐐瑰厓绱狅級銆備笅涓€鐗囨帴鐒︾偣閾句笌 <input> 缂栬緫鏃跺～杩欓噷锛?     * 涓虹┖鏃堕敭鐩樹簨浠舵姇缁?document 鏍光€斺€攄ocument 鐩戝惉鍣ㄤ竴瀹氭敹鍒帮紝鍏冪礌闈犲啋娉℃敹鍒般€?*/
    lxb_dom_node_t *focus_node = nullptr;
    /* 濂戠害锛圧18锛夛細Lexbor 瑙ｆ瀽澶辫触浼氬洖閫€ gumbo锛岄偅鏉¤矾寰勬病鏈夊彲鍙?DOM銆佽剼鏈笌浜嬩欢閮戒笉鍙敤銆?     * 杩欑闄嶇骇涓嶈兘鍙暀鍦ㄦ帶鍒跺彴鈥斺€旂敾闈㈤《閮ㄨ鐢绘彁绀烘潯锛屽惁鍒欏鏄撹璇垽鎴?鑳芥樉绀恒€佺偣涓嶅姩"鐨?bug銆?*/
    int             degraded  = 0;
    /* 闃舵4.5 鑴忕煩褰紙**瑙嗗彛鍧愭爣**锛屼笉鏄枃妗ｅ潗鏍囷級锛?     * dirty = 0 琛ㄧず缂撳啿鍖哄唴瀹逛粛鐒舵湁鏁堬紱dirty_full = 1 琛ㄧず鏁村睆瑕侀噸鐢汇€?     * 榧犳爣鍏ュ彛浠?litehtml 鐨?redraw_box锛堟枃妗ｅ潗鏍囷級鎹㈢畻杩囨潵锛屾粴鍔?resize/閲嶅缓涓€寰嬫暣灞忋€?     * 闃舵15 绗簩鐗囷細浠?鎵€鏈夊彉鍖栧苟鎴愪竴涓?union"鏀规垚**鏈€澶?8 涓煩褰?*鈥斺€?     * 瀹瑰櫒閲屽乏鍙充袱鍧楀悇鍙樹竴娆℃椂锛岃€佸啓娉曚細鎶婁腑闂撮偅涓€澶х墖涔熷苟杩涘幓閲嶇敾銆?*/
    struct dirty_rect
    {
        int x0, y0, x1, y1;
    };
    int             dirty      = 1;
    int             dirty_full = 1;
    dirty_rect      dirty_rects[8];
    int             dirty_rect_count = 0;
    /* 闃舵15 绗簩鐗?blit-scroll 鐨勮处鏈細
     * 涓婃娓叉煋鐢ㄧ殑缂撳啿灏哄 + 閭ｆ鐨?scroll_y銆傛惉鍍忕礌鐨勫墠鎻愭槸"鍚屼竴鍧楃紦鍐层€佸悓涓€涓鍙?锛?     * 浠讳綍涓€椤逛笌鏈涓嶇灏变笉瑕佹惉锛堟惉閿欐瘮涓嶆惉闅炬煡寰楀锛夈€?     * top_inset 鐢?main 鍛婄煡锛堟湁 Clay 椤舵爮鏃?= bar_height锛夛紝鎼殑鏃跺€欎笉纰拌繖浜涜銆?*/
    int             top_inset        = 0;
    int             last_scroll_y    = -1; /* -1 = 杩樻病鐢昏繃锛屾病璐﹀彲瀵?*/
    int             last_w = 0, last_h = 0;
    int             blit_count       = 0;  /* 鎼繃澶氬皯娆★紙鑷/鏃ュ織鐢級 */
    int             dirty_scroll     = 0;  /* 1 = 鏈鑴忓尯绾补鐢?鏁撮〉婊氬姩"浜х敓锛屽彲鎼?*/
    const char     *dirty_why = NULL; /* 鏁村睆閲嶇粯鐨勫師鍥狅紝鍙敤浜庢棩蹇楋紙R16锛?*/
    /* 闃舵6锛氭枃妗ｆ爣棰橈紙绐楀彛鏍囬鐢級銆傞樁娈?5 璧蜂笉鍐嶅彧璁よ浇鍏ラ偅涓€鍒伙細
     * `JS 鏀?document.title` 鈫?js_host.set_title 鈫?杩欓噷鏇存柊锛涗富寰幆姣忓抚姣斿锛屽彉浜嗗氨 SDL_SetWindowTitle銆?*/
    char            title[256] = {0};
    /* 闃舵7锛歴croll 浜嬩欢鐨勬淳鍙戞繁搴︺€侸S 鍦?scroll 鍥炶皟閲屽啀鏀?scrollTop 鏃跺厛鎸′竴灞傦紝
     * 鍏嶅緱涓や釜澶勭悊鍑芥暟浜掔浉瑙﹀彂鐩村埌鐖嗘爤 */
    int             scroll_depth = 0;
    /* 闃舵7锛氭渶鍚庝竴娆￠紶鏍囦綅缃紙瑙嗗彛鍧愭爣锛夈€侱OM 閲嶅缓浼氭妸 litehtml 鐨勬偓鍋滅姸鎬佹竻绌猴紝
     * 鑰岄〉闈㈤噷鍙鏈夊畾鏃跺櫒/rAF 鍦ㄦ敼 DOM锛岄噸寤哄氨鏄父鎬佲€斺€旈噸寤哄悗蹇呴』鐢ㄨ繖涓綅缃妸
     * 鎮仠閲嶆柊鍒ゅ畾涓€娆★紝鍚﹀垯鎸囬拡涓嶅姩鏃?:hover 浼氫竴鐩存槸姝荤殑锛堢獥鍙ｆ€佸疄娴嬭俯鍒帮級 */
    int             last_mx = 0, last_my = 0;
    int             has_mouse = 0;
    /* 闃舵8锛氬眬閮ㄩ噸缁樼敤鐨勫竷灞€蹇収銆傛瘡娆￠噸寤哄墠鎷嶄竴娆℃棫鐨勶紙Lexbor 鑺傜偣 鈫?鏂囨。鍧愭爣鐩掑瓙 +
     * 鎸囩汗锛夛紝閲嶅缓 render 瀹屽啀鎷嶄竴娆℃柊鐨勶紝涓よ竟鐨勫樊灏辨槸"鐪熸鍙樹簡鐨勫湴鏂?銆?*/
    std::vector<page_snap> snap;
    /* 闃舵8锛氶噸寤烘鏁扮殑绱锛屽彧鐢ㄤ簬鎶婃棩蹇楁敹鏁涙垚"姣?64 娆′竴琛?锛堝師鏉ユ瘡娆′竴琛屼細鍒峰睆锛?*/
    int             rebuild_count = 0;
    /* 闃舵8锛氬眬閮ㄩ噸缁樻鏁帮紝鍚屾牱鍙敤浜庢棩蹇楁敹鏁?*/
    int             repaint_count = 0;
    /* 闃舵9锛氳 overflow 瀹瑰櫒鍚冩帀婊氳疆鐨勬鏁帮紝鍙敤浜庢棩蹇楁敹鏁?*/
    int             scroll_count = 0;
    /* 闃舵10锛欽S 鍐?scrollTop 鍐欎笉鍔ㄧ殑鎻愮ず娆℃暟锛堝彧鎻愮ず鍓嶅嚑娆★紝鍏嶅緱鍒峰睆锛?*/
    int             elem_scroll_warn = 0;
    /* 闃舵10锛氶噸寤哄墠鐨勫鍣ㄦ粴鍔ㄤ綅缃紙鎸?Lexbor 鑺傜偣璁帮紝閲嶅缓鍚庡師鏍锋惉鍥烇級 */
    std::vector<page_scroll_state> scroll_state;
    /* 闃舵12 绗笁鐗囷細杈撳叆妗嗙紪杈戞€併€倂alue 鐨勫敮涓€鐪熸簮鏄?DOM 閲岀殑閭ｄ釜鏂囨湰鑺傜偣锛?     * 杩欓噷鍙槸"鐒︾偣杩涙潵鏃剁殑鍓湰 + 鍏夋爣涓嬫爣 + 鏈夋病鏈夎鏀硅繃"锛岀敤浜庣畻 change 浜嬩欢鍜岀敾鍏夋爣銆?*/
    lxb_dom_node_t *edit_node    = nullptr;
    std::string     edit_value;      /* 鐒︾偣杩涙潵閭ｄ竴鍒荤殑鍊硷紙鍒?change锛?*/
    int             edit_caret   = 0; /* **瀛楄妭涓嬫爣**锛圲TF-8锛夛細鎻掑叆/鍒犻櫎鎸夌爜鐐硅蛋锛屼絾钀界偣蹇呴』鏄瓧鑺?*/
    int             edit_changed = 0;
    /* 闃舵16 绗竴鐗囷細IME 缁勫悎鎬併€俻reedit 鍙敤浜?*鏄剧ず**锛堢敾鍦ㄥ厜鏍囧銆佸甫涓嬪垝绾匡級锛屼笉鍐欒繘 DOM鈥斺€?     * 鍐欒繘鍘诲氨寰楀鐞?鎻愪氦鏃舵浛鎹㈠摢涓€娈?锛岃繕浼氳 JS 鍦?input 閲岃鍒版嫾闊炽€傚€欓€夌獥鐢?SDL/绯荤粺鐢汇€?*/
    std::string     edit_preedit;
    int             preedit_sel_start = -1; /* 缁勫悎涓查噷鐨勯€夊尯璧风偣锛堝瓧鑺傦級锛?1 = 娌＄粰 */
    int             preedit_sel_len   = -1;
    /* 闃舵16 绗竴鐗囷細鍒氱敱**鎸夐敭**鎻掕繘鍘荤殑閭ｄ釜鍙墦鍗?ASCII锛? = 娌℃湁锛夈€?     * 鍚屼竴娆℃寜閿?SDL 浼氬悓鏃剁粰 keydown 鍜?TEXT_INPUT锛孴EXT_INPUT 鍒拌揪鏃堕潬瀹冨幓閲嶃€?*/
    int             edit_key_char     = 0;
    /* 闃舵16 绗簩鐗囷細閫夊尯銆傞敋鐐?= "涓嶅姩鐨勯偅涓€澶?锛堝瓧鑺備笅鏍囷級锛屾椿鍔ㄧ灏辨槸 edit_caret銆?     * -1 鎴栦笌 edit_caret 鐩哥瓑閮借〃绀?*娌℃湁閫夊尯**鈥斺€旇繖鏍?Shift 鎵╅€夊悗缂╁洖鍘熷"鑳借嚜鐒堕€€鍖栨垚鍏夋爣銆?*/
    int             edit_sel_anchor   = -1;
    /* 闃舵13 绗竴鐗囷細localStorage 鐨勮惤鐩樻枃浠讹紙%LOCALAPPDATA%\webglance\storage\<hash>.dat锛夈€?     * 椤甸潰灞傚彧鍋?鏁翠唤璇诲啓瀛楄妭"锛屽簭鍒楀寲鏍煎紡褰?JS 灞傦紙js_dom.cpp 鐨?storage_*锛夈€?*/
    std::string     storage_path;
    std::string     page_url;
    std::string     document_url;
    std::string     request_base;
    std::string     initial_hash;
    /* 闃舵34锛欽S 鍙戞潵鐨勫鑸剰鍥俱€傚彧璁板瓧绗︿覆/鏍囧織锛岄噸寤洪〉闈㈠湪涓诲惊鐜仛銆?*/
    std::string     pending_nav;
    std::string     pending_nav_url;
    int             pending_nav_replace = 0;
    int             pending_reload      = 0;
    std::string     pending_reload_url;   /* 閲嶈浇鐢ㄥ綋鍓?location.href锛屼繚浣??query#hash */
    /* 闃舵35锛氳法鏂囨。鍚庨€€/鍓嶈繘鎰忓浘锛坉elta 鐩稿褰撳墠鏂囨。锛?*/
    int             pending_history     = 0;
    int             pending_history_delta = 0;
    int             doc_history_len     = 0;
    /* 闃舵36锛歚<a target="_blank">` 鏂版爣绛炬剰鍥撅紙缁濆 file:/// URL锛?*/
    int             pending_new_tab     = 0;
    std::string     pending_new_tab_url;
    /* 闃舵14锛歝anvas 鏈夊儚绱犳洿鏂般€傚拰 dirty 鍒嗗紑璁帮細dirty 鏄?DOM 鍙樹簡瑕佹暣妫甸噸寤?锛?     * canvas_pending 鍙〃绀?鏈夌敾甯冭閲嶈创涓€娆?锛岄噸寤哄弽鑰屼笉璇ュ彂鐢燂紙瑙?canvas_changed 鐨勬敞閲婏級銆?     * 璐村浘璧扮殑鏄拰 tile 涓€鏍风殑璺緞锛氭寜鐢诲竷鐩掑瓙鍙栬剰鍖猴紝涓嬩竴甯у彧閲嶇敾閭ｅ嚑涓洅瀛愩€?*/
    int             canvas_pending = 0;
    /* 闃舵24锛欵ruda DevTools銆俰njected = eruda.js 宸茬粡杩涗簡椤甸潰鍏ㄥ眬骞?init 杩囷紱
     * visible 鏄垜浠嚜宸辫鐨勯潰鏉挎樉绀虹姸鎬侊紙鐪熷€煎湪 eruda 閭ｈ竟锛屼絾姣忔鍒囨崲閮芥槸鎴戜滑鍙戣捣鐨勶紝
     * 璁颁竴浠借兘鐪佹帀"鍥炶 JS 鍐嶅垽鏂?鐨勫線杩旓紝涔熼伩鍏?JS 杩樻病寤哄ソ闈㈡澘"鏃剁姸鎬侀敊浣嶏級銆?*/
    int             devtools_injected = 0;
    int             devtools_visible  = 0;
    /* 闃舵49锛歩frame 鏍戙€傜埗 page 鎸佹湁瀛?page锛涘瓙 page 鍙寔 parent_page 瑁告寚閽?     * 锛堥攢姣侀『搴忓浐瀹氫负"鍏堝瓙鍚庣埗"锛岃 page_destroy锛夈€?*/
    page *parent_page = nullptr;
    int   frame_depth = 0;
    std::string frame_id;      /* 鏈〉鍦ㄧ埗椤甸噷鐨?frame id锛涢《灞備负绌?*/
    std::string origin;        /* 鏂囨。 origin锛坔ttp(s) 鐢?scheme://host:port锛宖ile 鐢?file://锛?*/
    std::vector<std::unique_ptr<embedded_frame>> frames;
    embedded_frame *hover_frame = nullptr; /* 褰撳墠鎸囬拡涓嬬殑 iframe */
    embedded_frame *active_frame = nullptr; /* 褰撳墠閿洏/杈撳叆/Caret 褰掑睘鐨?iframe */
    embedded_frame *down_frame = nullptr;   /* 鎸変笅鍙戠敓鍦ㄥ摢涓?iframe锛堟姮璧?鐐瑰嚮鎸夊畠闂幆锛?*/
    embedded_frame *scroll_frame = nullptr; /* 闃舵50锛氭鍦ㄦ嫋鍝釜瀛愬抚鐨勬粴鍔ㄦ潯 */
    int             scroll_grab  = 0;       /* 鎷栨粴鍔ㄦ潯鏃讹紝鎷囨寚鍐呯殑鎶撳彇鍋忕Щ */
    std::vector<frame_message> inbox;       /* 寰呮淳鍙戠殑 postMessage */
    /* 闃舵50锛氭湰椤佃嚜韬綔涓?iframe 鏃剁殑 sandbox 鐘舵€併€傚彧褰卞搷鏈〉鑳藉彂璧风殑鍔ㄤ綔
     * 锛坧opups / modals / top navigation锛夛紝娓叉煋涓庤緭鍏ヤ笉鍙楀奖鍝嶃€?*/
    int             sandbox_present = 0;
    unsigned        sandbox_flags   = 0;
    int             opaque_origin   = 0;
};

/* 闃舵17 绗洓鍗佺墖锛氬綋鍓嶆椿鍔ㄩ〉銆俲s_dom 鐨?img naturalWidth 灞炴€ц鐢ㄩ〉闈㈠鍣ㄩ噷鐨? * 鍥剧墖缂撳瓨锛屼絾 JS 灞傛嬁涓嶅埌 page_t锛涘崟椤甸潰澶栧３涓嬬敤涓€涓寚閽堣冻澶熴€?*/
static struct page *g_active_page = nullptr;

/* 闃舵49锛歱age_create 鐨勫唴閮ㄧ増鏈€俻arent/frame_id 璁╁瓙 page 鍦ㄨ窇鑴氭湰鍓嶅氨鎷垮埌
 * "鎴戝湪鍝釜 iframe 閲?锛寃indow.parent / postMessage 鎵嶆湁钀借剼鐐广€?*/
extern "C" {
static page *page_create_internal(const char *html, int width, int height, const page_options *opts,
                                  page *parent, const char *frame_id, int frame_depth);
static void page_destroy_internal(page *p);
}

/* ------------------------------ 闃舵49锛歩frame 鍩虹宸ュ叿 ------------------------------ */

static std::string frame_attr(lxb_dom_node_t *node, const char *name)
{
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) return std::string();
    size_t             vlen = 0;
    const lxb_char_t *v = lxb_dom_element_get_attribute(lxb_dom_interface_element(node),
                                                        reinterpret_cast<const lxb_char_t *>(name),
                                                        std::strlen(name), &vlen);
    return v ? std::string(reinterpret_cast<const char *>(v), vlen) : std::string();
}

static bool node_is_iframe(lxb_dom_node_t *node)
{
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) return false;
    size_t            len = 0;
    const lxb_char_t *tag = lxb_dom_element_local_name(lxb_dom_interface_element(node), &len);
    return tag && len == 6 && std::memcmp(tag, "iframe", 6) == 0;
}

/* 闃舵50锛歴andbox 鏄?绌烘牸鍒嗛殧鐨?allow-* 鍒楄〃"銆傚啓浜嗗睘鎬т絾娌℃湁 allow-scripts
 * 灏辨剰鍛崇潃鑴氭湰鍏ㄧ锛涜繖涓庢祻瑙堝櫒"绌?sandbox 鏈€涓ユ牸"鐨勮涔変竴鑷淬€?*/
static unsigned parse_sandbox_flags(const std::string &s)
{
    unsigned flags = 0;
    size_t   i     = 0;
    while(i < s.size())
    {
        while(i < s.size() && std::isspace((unsigned char) s[i])) i++;
        size_t j = i;
        while(j < s.size() && !std::isspace((unsigned char) s[j])) j++;
        std::string tok = s.substr(i, j - i);
        for(char &c : tok) c = (char) std::tolower((unsigned char) c);
        if(tok == "allow-scripts") flags |= kSandboxScripts;
        else if(tok == "allow-same-origin") flags |= kSandboxSameOrigin;
        else if(tok == "allow-forms") flags |= kSandboxForms;
        else if(tok == "allow-top-navigation" || tok == "allow-top-navigation-by-user-activation")
            flags |= kSandboxTopNav;
        else if(tok == "allow-popups" || tok == "allow-popups-to-escape-sandbox") flags |= kSandboxPopups;
        else if(tok == "allow-modals") flags |= kSandboxModals;
        else if(tok == "allow-pointer-lock") flags |= kSandboxPointer;
        i = j;
    }
    return flags;
}

/* http(s) 鈫?scheme://host[:port]锛沠ile 鈫?file://锛涘叾瀹冪粰绌轰覆銆? * 鍚屾簮鍒ゆ柇鍙敤瀹冿紝涓嶅皾璇曟妸 file 椤甸潰鍋氭垚鐪熸 opaque origin銆?*/
static std::string url_origin(const std::string &url)
{
    if(url.compare(0, 7, "http://") == 0 || url.compare(0, 8, "https://") == 0)
    {
        size_t scheme = url.find("://");
        size_t slash  = url.find('/', scheme + 3);
        return slash == std::string::npos ? url : url.substr(0, slash);
    }
    if(url.compare(0, 7, "file://") == 0) return "file://";
    return std::string();
}

static std::string strip_query_hash(const std::string &url)
{
    size_t cut = url.find_first_of("?#");
    return cut == std::string::npos ? url : url.substr(0, cut);
}

static std::string url_dir(const std::string &url)
{
    std::string u = strip_query_hash(url);
    size_t      slash = u.find_last_of('/');
    if(slash == std::string::npos) return u;
    return u.substr(0, slash + 1);
}

static std::string local_path_to_file_url(std::string path)
{
    for(size_t i = 0; i < path.size(); i++)
        if(path[i] == '\\') path[i] = '/';
    if(path.compare(0, 8, "file:///") == 0) return path;
    if(path.size() >= 2 && std::isalpha((unsigned char) path[0]) && path[1] == ':')
        return "file:///" + path;
    if(!path.empty() && path[0] == '/') return "file://" + path;
    return path;
}

static std::string file_url_to_path(const std::string &url)
{
    if(url.compare(0, 8, "file:///") == 0) return url.substr(8);
    if(url.compare(0, 7, "file://") == 0) return url.substr(7);
    return url;
}

/* 浠庡搷搴斿ご/鏂囨。鍓?4KB 鎵?charset锛堜笌 main.c/host_api.cpp 鍚屽彛寰勭殑杞婚噺鐗堬級銆?*/
static bool find_charset(const char *s, int len, std::string &out)
{
    out.clear();
    if(!s || len <= 0) return false;
    for(int i = 0; i + 8 <= len; i++)
    {
        if(!((s[i] == 'c' || s[i] == 'C') && (s[i + 1] == 'h' || s[i + 1] == 'H') &&
             (s[i + 2] == 'a' || s[i + 2] == 'A') && (s[i + 3] == 'r' || s[i + 3] == 'R') &&
             (s[i + 4] == 's' || s[i + 4] == 'S') && (s[i + 5] == 'e' || s[i + 5] == 'E') &&
             (s[i + 6] == 't' || s[i + 6] == 'T')))
            continue;
        int j = i + 7;
        while(j < len && (s[j] == ' ' || s[j] == '\t')) j++;
        if(j >= len || s[j] != '=') continue;
        j++;
        while(j < len && (s[j] == ' ' || s[j] == '\t' || s[j] == '"' || s[j] == '\'')) j++;
        int k = j;
        while(k < len && (std::isalnum((unsigned char) s[k]) || s[k] == '-' || s[k] == '_' || s[k] == '.')) k++;
        if(k > j)
        {
            out.assign(s + j, (size_t) (k - j));
            for(char &c : out) c = (char) std::tolower((unsigned char) c);
            return true;
        }
    }
    return false;
}

static std::string decode_frame_body(const char *body, int len, const char *headers)
{
    if(!body || len <= 0) return std::string();
    std::string charset;
    bool        found = find_charset(headers, headers ? (int) std::strlen(headers) : 0, charset);
    if(!found || !webglance_text_encoding_supported(charset.c_str()))
    {
        int scan = len < 4096 ? len : 4096;
        found    = find_charset(body, scan, charset);
    }
    if(!found || charset.empty() || charset == "utf-8" || charset == "utf8")
        return std::string(body, (size_t) len);

    int  out_len = 0;
    char err[128] = {0};
    char *utf8 = webglance_text_to_utf8(body, len, charset.c_str(), &out_len, err, (int) sizeof err);
    if(!utf8)
    {
        std::fprintf(stderr, "[iframe] 瀛愭枃妗ｅ瓧绗﹂泦瑙ｇ爜澶辫触锛?s锛夛細%s\n", charset.c_str(),
                     err[0] ? err : "鏈煡閿欒");
        return std::string(body, (size_t) len);
    }
    std::string result(utf8, (size_t) out_len);
    std::free(utf8);
    return result;
}

static std::string resolve_frame_url(page *p, const std::string &src)
{
    if(src.empty() || src == "about:blank") return "about:blank";
    if(src.compare(0, 8, "file:///") == 0 || src.compare(0, 7, "http://") == 0 ||
       src.compare(0, 8, "https://") == 0 || src.compare(0, 5, "data:") == 0)
        return src;
    if(!p || !p->cont) return src;
    std::string base = !p->document_url.empty() ? p->document_url : p->page_url;
    return p->cont->resolve_url(src.c_str(), base.c_str());
}

static bool load_frame_document(page *parent, const std::string &src, const std::string &srcdoc,
                                std::string &body_out, std::string &final_url_out)
{
    if(!srcdoc.empty())
    {
        body_out      = srcdoc;
        final_url_out = parent && !parent->document_url.empty() ? parent->document_url : "about:srcdoc";
        return true;
    }
    if(src.empty() || src == "about:blank")
    {
        body_out      = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"></head><body></body></html>";
        final_url_out = "about:blank";
        return true;
    }

    char *body = nullptr;
    int   len = 0, status = 0;
    char *headers = nullptr;
    char *final_url = nullptr;
    char  err[256] = {0};
    int   rc = -1;

    if(src.compare(0, 7, "http://") == 0 || src.compare(0, 8, "https://") == 0)
    {
        /* iframe 鏄瓙甯у鑸細SameSite Lax 涓嶅洜瀹冩斁琛岃法绔?cookie銆?*/
        if(parent) mini_ele_cookie_set_context(parent->document_url.c_str(), "GET", 0);
        rc = mini_ele_http_request(src.c_str(), "GET", nullptr, nullptr, 0, 15000, &body, &len, &status,
                                   &headers, &final_url, err, (int) sizeof err);
    }
    else
    {
        std::string local = src;
        if(local.compare(0, 8, "file:///") == 0) local = file_url_to_path(local);
        rc = mini_ele_file_request(parent && parent->cont ? parent->cont->base_dir.c_str() : nullptr,
                                   local.c_str(), &body, &len, &status, &headers, err, (int) sizeof err);
    }

    if(rc != 0 || status < 200 || status >= 300)
    {
        std::fprintf(stderr, "[iframe] 瀛愭枃妗ｅ姞杞藉け璐ワ細%s锛圚TTP %d锛?s锛塡n", src.c_str(), status,
                     err[0] ? err : "empty response");
        if(body) mini_ele_bytes_free(body);
        if(headers) mini_ele_bytes_free(headers);
        if(final_url) mini_ele_bytes_free(final_url);
        body_out      = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>iframe error</title>"
                        "</head><body style=\"font:13px sans-serif;color:#888;padding:8px\">iframe 鍔犺浇澶辫触</body></html>";
        final_url_out = src;
        return false;
    }
    /* 200 的空正文是合法的空白文档（common/blank.html 就是空文件）。 */
    if(!body || len <= 0)
    {
        std::string final_copy = (final_url && final_url[0]) ? std::string(final_url) : src;
        if(body) mini_ele_bytes_free(body);
        if(headers) mini_ele_bytes_free(headers);
        if(final_url) mini_ele_bytes_free(final_url);
        body_out      = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"></head><body></body></html>";
        final_url_out = final_copy;
        return true;
    }

    std::string charset;
    bool        found = find_charset(headers, headers ? (int) std::strlen(headers) : 0, charset);
    (void) found;
    body_out = decode_frame_body(body, len, headers);
    if(final_url && final_url[0]) final_url_out = final_url;
    else final_url_out = src;

    if(body) mini_ele_bytes_free(body);
    if(headers) mini_ele_bytes_free(headers);
    if(final_url) mini_ele_bytes_free(final_url);
    return true;
}

static void destroy_frames(page *p)
{
    if(!p) return;
    for(auto &f : p->frames)
    {
        if(f && f->child)
        {
            if(getenv("WEBGLANCE_DIAG"))
            {
                std::fprintf(stderr, "[iframe] 閿€姣?%s锛坉epth=%d锛塡n", f->id.c_str(),
                             f->child->frame_depth);
                std::fflush(stderr);
            }
            page_destroy_internal(f->child);
            f->child = nullptr;
        }
    }
    p->frames.clear();
    p->hover_frame = p->active_frame = p->down_frame = nullptr;
    p->scroll_frame = nullptr;
    p->scroll_grab  = 0;
}

/* 闃舵50锛氭妸"涓€涓?iframe 鑺傜偣 鈫?瀛?page"鐨勫垱寤?閲嶈浇鎶藉嚭鏉ャ€傚姩鎬佹柊澧炪€佸姩鎬佹敼
 * src/srcdoc銆乻andbox 鍙樺寲閮借蛋杩欓噷锛涘凡鏈?frame 璁板綍鏃朵繚鐣?id 涓庝唬鐞嗚韩浠斤紝
 * 鍙崲鎺夊瓙 page锛堢瓑浠蜂簬娴忚鍣ㄩ噷鐨勫瓙甯у鑸級銆?*/
static embedded_frame *find_frame_node(page *p, lxb_dom_node_t *node)
{
    if(!p || !node) return nullptr;
    for(auto &f : p->frames)
        if(f && f->node == node) return f.get();
    return nullptr;
}

static void destroy_frame_child(page *p, embedded_frame *f)
{
    if(!f) return;
    if(f->child)
    {
        page_destroy_internal(f->child);
        f->child = nullptr;
    }
    if(p)
    {
        if(p->hover_frame == f) p->hover_frame = nullptr;
        if(p->active_frame == f) p->active_frame = nullptr;
        if(p->down_frame == f) p->down_frame = nullptr;
        if(p->scroll_frame == f) p->scroll_frame = nullptr;
    }
}

static bool create_or_reload_frame(page *p, lxb_dom_node_t *node, embedded_frame *existing)
{
    if(!p || !node) return false;
    std::string src    = frame_attr(node, "src");
    std::string srcdoc = frame_attr(node, "srcdoc");
    std::string sattr  = frame_attr(node, "sandbox");
    bool        s_present = !frame_attr(node, "sandbox").empty() ||
                            lxb_dom_element_has_attribute(lxb_dom_interface_element(node),
                                                          reinterpret_cast<const lxb_char_t *>("sandbox"),
                                                          7);
    unsigned sflags = s_present ? parse_sandbox_flags(sattr) : 0;
    std::string resolved = resolve_frame_url(p, src);
    std::string id;
    if(existing && !existing->id.empty())
        id = existing->id;
    else
    {
        char buf[64];
        std::snprintf(buf, sizeof buf, "frame-%p", (void *) node);
        id = buf;
    }

    std::string body, final_url;
    bool        loaded = load_frame_document(p, resolved, srcdoc, body, final_url);

    std::string base_dir, request_base, document_url;
    if(final_url.compare(0, 7, "http://") == 0 || final_url.compare(0, 8, "https://") == 0)
    {
        base_dir     = url_dir(final_url);
        request_base = base_dir;
        document_url = final_url;
    }
    else if(final_url.compare(0, 7, "file://") == 0)
    {
        std::string path = file_url_to_path(final_url);
        base_dir         = url_dir(local_path_to_file_url(path));
        base_dir         = file_url_to_path(base_dir);
        document_url     = local_path_to_file_url(path);
    }
    else if(!srcdoc.empty() && p->cont)
    {
        base_dir     = p->cont->base_dir;
        document_url = !p->document_url.empty() ? p->document_url : p->page_url;
    }
    else if(p->cont)
    {
        base_dir = p->cont->base_dir;
    }

    int iw = 300, ih = 150;
    std::string ws = frame_attr(node, "width");
    std::string hs = frame_attr(node, "height");
    if(!ws.empty() && ws.back() != '%') iw = std::atoi(ws.c_str());
    if(!hs.empty() && hs.back() != '%') ih = std::atoi(hs.c_str());
    if(iw <= 0) iw = 300;
    if(ih <= 0) ih = 150;

    page_options opts{};
    opts.font_family       = p->cont ? p->cont->font_family.c_str() : nullptr;
    opts.default_font_size = p->cont ? p->cont->default_font_size : 16;
    opts.background        = p->background;
    opts.parser            = 1;
    opts.base_dir          = base_dir.empty() ? nullptr : base_dir.c_str();
    opts.request_base      = request_base.empty() ? nullptr : request_base.c_str();
    opts.document_url      = document_url.empty() ? nullptr : document_url.c_str();
    /* sandbox 娌℃湁 allow-scripts锛氳繛 JS 寮曟搸閮戒笉寤猴紝鑴氭湰涓庝簨浠跺洖璋冮兘涓嶅瓨鍦ㄣ€?*/
    opts.disable_scripts   = (s_present && !(sflags & kSandboxScripts)) ? 1 : 0;
    opts.sandbox_present   = s_present ? 1 : 0;
    opts.sandbox_flags     = sflags;

    page *child = page_create_internal(body.c_str(), iw, ih, &opts, p, id.c_str(), p->frame_depth + 1);
    if(!child)
    {
        std::fprintf(stderr, "[iframe] 瀛?page 鍒涘缓澶辫触锛?s\n", resolved.c_str());
        return false;
    }
    child->parent_page    = p;
    child->frame_id       = id;
    child->sandbox_present = s_present ? 1 : 0;
    child->sandbox_flags   = sflags;
    /* 娌℃湁 allow-same-origin 鐨?sandbox 瀛愬抚鎸?opaque origin 澶勭悊锛氱埗椤典笉鑳借 DOM锛?     * postMessage 鐨?origin 鏄?"null"銆傛湁 allow-same-origin 鎵嶆部鐢ㄧ湡瀹?origin銆?*/
    child->opaque_origin = (s_present && !(sflags & kSandboxSameOrigin)) ? 1 : 0;
    if(child->opaque_origin) child->origin = "null";

    if(existing)
    {
        destroy_frame_child(p, existing);
        existing->child          = child;
        existing->src            = resolved;
        existing->srcdoc         = srcdoc;
        existing->origin         = child->origin;
        existing->sandbox_present = s_present ? 1 : 0;
        existing->sandbox_flags   = sflags;
        existing->opaque_origin   = child->opaque_origin;
        existing->failed          = loaded ? 0 : 1;
        std::fprintf(stderr, "[iframe] 瀛愬抚閲嶈浇 %s锛?s锛?dx%d锛宒epth=%d锛塡n", id.c_str(),
                     resolved.c_str(), iw, ih, child->frame_depth);
    }
    else
    {
        std::unique_ptr<embedded_frame> f(new embedded_frame());
        f->node            = node;
        f->child           = child;
        f->id              = id;
        f->src             = resolved;
        f->srcdoc          = srcdoc;
        f->origin          = child->origin;
        f->sandbox_present = s_present ? 1 : 0;
        f->sandbox_flags   = sflags;
        f->opaque_origin   = child->opaque_origin;
        f->failed          = loaded ? 0 : 1;
        p->frames.push_back(std::move(f));
        std::fprintf(stderr, "[iframe] 瀛愬抚 %s锛?s锛?dx%d锛宒epth=%d锛塡n", id.c_str(),
                     resolved.c_str(), iw, ih, child->frame_depth);
    }
    /* iframe 的 load 事件：WPT 里大量 async_test 靠 iframe.onload 收尾。子帧是同步建出来的，
     * 但 contentWindow 的 JS 代理要等下一次 tick 才稳定；这里排队，js_tick 下一帧派发。 */
    if(p->js)
        mini_ele::js_queue_frame_load(p->js, node);
    return true;
}

static bool frame_descriptor_changed(page *p, lxb_dom_node_t *node, embedded_frame *f)
{
    if(!p || !node || !f) return false;
    std::string src    = frame_attr(node, "src");
    std::string srcdoc = frame_attr(node, "srcdoc");
    std::string sattr  = frame_attr(node, "sandbox");
    bool        s_present = lxb_dom_element_has_attribute(lxb_dom_interface_element(node),
                                                         reinterpret_cast<const lxb_char_t *>("sandbox"), 7);
    unsigned    sflags = s_present ? parse_sandbox_flags(sattr) : 0;
    std::string resolved = resolve_frame_url(p, src);
    return f->src != resolved || f->srcdoc != srcdoc || f->sandbox_present != (s_present ? 1 : 0) ||
           f->sandbox_flags != sflags;
}

/* 闃舵49/50锛氭壂鎻忕埗椤?DOM 閲岀殑 iframe锛屾寜 DOM 鐜扮姸鍚屾瀛愬抚鏍戯細
 *   - DOM 閲岃繕鏈夈€佽褰曟病鏈?鈫?鏂板缓锛? *   - 璁板綍杩樺湪銆丏OM 閲屾病浜?鈫?閿€姣佸苟绉婚櫎锛? *   - src / srcdoc / sandbox 鍙樹簡 鈫?閲嶈浇瀛?page锛屼繚鐣?id銆? * 杩欐牱 createElement/appendChild/removeChild/setAttribute 閮借兘鐢熸晥锛屼笉鍐嶅彧鍦ㄩ娆¤浇鍏ユ椂鎵竴娆°€?*/
static void sync_iframes(page *p)
{
    if(!p || !p->lex) return;

    std::vector<lxb_dom_node_t *> nodes;
    std::vector<lxb_dom_node_t *> stack;
    stack.push_back(lxb_dom_interface_node(&p->lex->dom_document));
    while(!stack.empty())
    {
        lxb_dom_node_t *node = stack.back();
        stack.pop_back();
        if(node_is_iframe(node)) nodes.push_back(node);
        for(lxb_dom_node_t *c = node->first_child; c; c = c->next)
        {
            if(node_is_iframe(node)) continue;
            stack.push_back(c);
        }
    }

    /* 鍏堝垹鎺夊凡缁忚劚绂?DOM 鐨?frame锛堜互鍙婂畠鏁存５瀛?page锛夈€?*/
    for(size_t i = 0; i < p->frames.size();)
    {
        embedded_frame *f = p->frames[i].get();
        bool alive = false;
        for(lxb_dom_node_t *n : nodes)
            if(f && f->node == n) { alive = true; break; }
        if(!alive)
        {
            destroy_frame_child(p, f);
            p->frames.erase(p->frames.begin() + (std::ptrdiff_t) i);
            continue;
        }
        ++i;
    }

    const int kMaxFrames = 16;
    for(lxb_dom_node_t *node : nodes)
    {
        embedded_frame *f = find_frame_node(p, node);
        if(f)
        {
            if(frame_descriptor_changed(p, node, f)) create_or_reload_frame(p, node, f);
            continue;
        }
        if((int) p->frames.size() >= kMaxFrames)
        {
            std::fprintf(stderr, "[iframe] 鍗曢〉瓒呰繃 %d 涓?iframe锛屽拷鐣ュ墿浣橽n", kMaxFrames);
            break;
        }
        create_or_reload_frame(p, node, nullptr);
    }
}

/* 鍏煎鏃ц皟鐢ㄧ偣锛氶娆″缓椤垫椂灏辨槸"鍚屾涓€閬?銆?*/
static void load_iframes(page *p)
{
    sync_iframes(p);
}


/* 浠?HTML 婧愮爜閲屽彇 `<title>鈥?/title>` 鐨勬枃鏈紙鍘婚灏剧┖鐧姐€佸帇鎺夋崲琛屻€佽В鍑犱釜甯歌瀹炰綋锛夈€? * 涓轰粈涔堜笉浠?DOM 鍙栵細lexbor 涓?gumbo 涓ゆ潯璺緞鐨勬爲涓嶄竴鏍凤紝鑰屾爣棰樺彧鍦?<head> 鍑虹幇涓€娆★紝
 * 鎵簮鐮佸涓ゆ潯璺緞閮戒竴鏍峰噯锛屼篃涓嶇敤鎶?DOM 鎸囬拡鍊熷嚭鏉ワ紙R1 涓嶇绗笁鏂规簮鐮侊級銆? * 宸茬煡闄愬埗锛欽S 鍚庢潵鏀?document.title 涓嶄細鍙嶆槧鍒扮獥鍙ｆ爣棰樸€?*/
static void extract_title(const char *html, char *out, size_t cap)
{
    if(!out || cap < 2) return;
    out[0] = '\0';
    if(!html) return;

    const char *p = nullptr;
    for(const char *s = html; *s; ++s)
    {
        if(s[0] == '<' && (s[1] == 't' || s[1] == 'T') && (s[2] == 'i' || s[2] == 'I') &&
           (s[3] == 't' || s[3] == 'T') && (s[4] == 'l' || s[4] == 'L') && (s[5] == 'e' || s[5] == 'E'))
        {
            p = s + 6;
            break;
        }
    }
    if(!p) return;

    const char *gt = std::strchr(p, '>');
    if(!gt) return;
    ++gt;

    size_t n = 0;
    for(const char *s = gt; *s && n + 1 < cap; ++s)
    {
        if(*s == '<') break; /* </title> */
        unsigned char c = (unsigned char) *s;
        if(c == '\r' || c == '\n' || c == '\t') c = ' ';
        if(c == ' ' && (n == 0 || out[n - 1] == ' ')) continue; /* 鍘嬫帀杩炵画绌虹櫧涓庨绌烘牸 */
        if(c == '&')
        {
            /* 鍙浜斾釜鏈€甯歌鐨勫疄浣擄紝璁や笉鍑哄氨鍘熸牱淇濈暀涓€涓?'&' */
            struct
            {
                const char *ent;
                char        ch;
            } ents[] = {{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&#39;", '\''}};
            bool hit = false;
            for(auto &e : ents)
            {
                size_t len = std::strlen(e.ent);
                if(std::strncmp(s, e.ent, len) == 0)
                {
                    out[n++] = e.ch;
                    s += len - 1;
                    hit = true;
                    break;
                }
            }
            if(hit) continue;
        }
        out[n++] = (char) c;
    }
    while(n > 0 && out[n - 1] == ' ') --n;
    out[n] = '\0';
}

/* ------------------------------ 闃舵7锛欽S 璇诲啓鐨勬粴鍔ㄤ綅缃?------------------------------ */

/* JS 灞傜殑 scrollTop 鍙兘閫氳繃杩欎笁涓洖璋冭繘鍑洪〉闈㈠眰锛坖s_dom 涓嶈璇?litehtml锛孯2锛夈€? * 鍐欏叆涓€寰嬭蛋 page_scroll 鐨?澧為噺"鎺ュ彛锛屽す鍙栥€佹爣鑴忋€佸彂 scroll 浜嬩欢閮藉湪閭ｄ竴澶勫畬鎴愩€?*/
static int host_scroll_y(void *user)
{
    page *p = static_cast<page *>(user);
    return p ? p->scroll_y : 0;
}

static int host_scroll_max(void *user)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc) return 0;
    int max_scroll = (int) p->doc->height() - p->height;
    return max_scroll < 0 ? 0 : max_scroll;
}

static void host_set_scroll_y(void *user, int y)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc) return;
    if(y < 0) y = 0;
    int max_scroll = host_scroll_max(user);
    if(y > max_scroll) y = max_scroll;
    page_scroll(p, y - p->scroll_y); /* 鏃犲彉鍖栨椂瀹冭嚜宸辫繑鍥?0锛屼笉浼氱櫧鏍囪剰 */
}

/* ------------------------------ 闃舵4.5锛氳剰鐭╁舰 ------------------------------ */

/* 鏁村睆鑴忥細婊氬姩銆乺esize銆佺獥鍙ｉ噸鏂版毚闇查兘璧拌繖閲岋紱DOM 閲嶅缓鍙湪"鍙樺寲闈㈣繃澶?鏃堕€€鍥炲埌杩欓噷 */
static void dirty_all(page *p, const char *why)
{
    if(!p) return;
    p->dirty           = 1;
    p->dirty_full      = 1;
    p->dirty_rect_count = 0; /* 鏁村睆浜嗭紝鐭╁舰鍒楄〃娌℃湁鎰忎箟 */
    p->dirty_scroll    = 0;
    if(why) p->dirty_why = why;
}

/* 鏁撮〉婊氬姩涓撶敤锛氭暣灞忚剰锛屼絾鏍囪鎴?鍙惉"銆? * 鍗曠嫭寮€涓€涓叆鍙ｈ€屼笉鏄瘮瀛楃涓诧紝鏄洜涓?婊氬姩"杩欎釜鍘熷洜鏂囨鏀逛竴娆″氨浼氳 blit 鎮勬倓澶辨晥锛? * 鑰岃繖绉嶅け鏁堝湪鐢婚潰涓婁竴鏃剁湅涓嶅嚭鏉ワ紙鍙槸鎱竴鐐癸級銆?*/
static void dirty_all_scroll(page *p)
{
    dirty_all(p, "婊氬姩");
    p->dirty_scroll = 1;
}

/* 闃舵15 绗簩鐗囷細澶氱煩褰㈣剰鍖恒€備袱涓煩褰?纰板埌"锛堝惈 2 px 浠ュ唴鐨勭紳锛夊氨鍚堝苟鈥斺€? * 缂?2 px 鏄负浜嗕笉璁?杈撳叆妗嗛噷姣忔暡涓€涓瓧閮藉墠鍚庡悇鑴忎竴鏉?杩欑楂橀灏忓彉鍖栨拺鐖?8 涓Ы銆? * 鍚堝苟鏈韩瀹佸彲澶氱敾涓€鐐癸紝涔熶笉鑳芥紡鐢伙細婕忎竴涓儚绱犲氨鏄拰鏁村睆閲嶇粯瀵逛笉涓娿€?*/
static bool dirty_rect_hit(const page::dirty_rect &a, const page::dirty_rect &b)
{
    const int gap = 2;
    return !(a.x1 + gap < b.x0 || b.x1 + gap < a.x0 || a.y1 + gap < b.y0 || b.y1 + gap < a.y0);
}

static void dirty_rect_join(page::dirty_rect &a, const page::dirty_rect &b)
{
    if(b.x0 < a.x0) a.x0 = b.x0;
    if(b.y0 < a.y0) a.y0 = b.y0;
    if(b.x1 > a.x1) a.x1 = b.x1;
    if(b.y1 > a.y1) a.y1 = b.y1;
}

/* 鎶婂垪琛ㄩ噷浜掔浉纰板埌鐨勭煩褰㈠弽澶嶅苟鎺夛紝鐩村埌娌℃湁涓€瀵圭浉浜?*/
static void dirty_rect_compact(page *p)
{
    for(int i = 0; i < p->dirty_rect_count; i++)
    {
        for(int j = i + 1; j < p->dirty_rect_count;)
        {
            if(!dirty_rect_hit(p->dirty_rects[i], p->dirty_rects[j]))
            {
                j++;
                continue;
            }
            dirty_rect_join(p->dirty_rects[i], p->dirty_rects[j]);
            p->dirty_rects[j] = p->dirty_rects[p->dirty_rect_count - 1];
            p->dirty_rect_count--;
            j = i + 1; /* 骞跺畬涔嬪悗闈㈢Н鍙樺ぇ锛屽墠闈㈢殑涔熻閲嶆柊鍒や竴娆?*/
        }
    }
}

/* 瑙嗗彛鍧愭爣鐨勭煩褰㈠苟杩涜剰鍖猴紱瀹屽叏鍦ㄨ鍙ｅ灏变涪寮?*/
static void dirty_union_view(page *p, int x0, int y0, int x1, int y1)
{
    if(!p || !p->doc) return;

    if(x0 < 0) x0 = 0;
    if(y0 < 0) y0 = 0;
    if(x1 > p->width) x1 = p->width;
    if(y1 > p->height) y1 = p->height;
    if(x1 <= x0 || y1 <= y0) return;

    if(p->dirty_full) return; /* 宸茬粡鏄暣灞忥紝涓嶇敤鍐嶈鐭╁舰 */

    page::dirty_rect r = { x0, y0, x1, y1 };

    /* 鍏堢湅鑳戒笉鑳界洿鎺ュ苟杩涙煇涓凡鏈夌煩褰紙鏈€甯歌鐨勬儏鍐碉細鍚屼竴涓寜閽殑 hover 鍓嶅悗涓ゆ锛?*/
    for(int i = 0; i < p->dirty_rect_count; i++)
    {
        if(dirty_rect_hit(p->dirty_rects[i], r))
        {
            dirty_rect_join(p->dirty_rects[i], r);
            dirty_rect_compact(p);
            p->dirty = 1;
            return;
        }
    }

    if(p->dirty_rect_count < 8)
    {
        p->dirty_rects[p->dirty_rect_count++] = r;
        p->dirty = 1;
        return;
    }

    /* 8 涓Ы閮芥弧浜嗭細骞惰繘"闀垮畬鏈€灏?鐨勯偅涓€傝繖姣?鐩存帴閫€鏁村睆"娓╁拰寰楀锛?     * 婊℃Ы鏈韩閫氬父鎰忓懗鐫€灞忓箷宸茬粡鑺卞緱宸笉澶氾紝浣嗗苟涓€娆″線寰€浠嶇劧鍙鐩栦竴鍧楀尯鍩熴€?*/
    int       best      = 0;
    long long best_cost = -1;
    for(int i = 0; i < p->dirty_rect_count; i++)
    {
        page::dirty_rect u = p->dirty_rects[i];
        dirty_rect_join(u, r);
        long long area_u  = (long long) (u.x1 - u.x0) * (u.y1 - u.y0);
        long long area_i  = (long long) (p->dirty_rects[i].x1 - p->dirty_rects[i].x0) *
                            (p->dirty_rects[i].y1 - p->dirty_rects[i].y0);
        long long cost = area_u - area_i;
        if(best_cost < 0 || cost < best_cost)
        {
            best_cost = cost;
            best      = i;
        }
    }
    dirty_rect_join(p->dirty_rects[best], r);
    dirty_rect_compact(p);
    p->dirty = 1;
}

/* litehtml 缁欑殑鏄?*鏂囨。鍧愭爣**鐨勭洅瀛愶紝鍑?scroll_y 鎹㈡垚瑙嗗彛鍧愭爣 */
static void dirty_doc_box(page *p, const position &box)
{
    if(!p) return;
    int x0 = (int) box.x;
    int y0 = (int) box.y - p->scroll_y;
    dirty_union_view(p, x0, y0, x0 + (int) box.width, y0 + (int) box.height);
}

/* ------------------------------ 闃舵49锛歩frame 鍑犱綍 / 鍚堟垚 / 鍛戒腑 ------------------------------ */

struct frame_box
{
    int x = 0, y = 0, w = 0, h = 0;
};

static bool frame_box_for(page *p, embedded_frame *f, frame_box &out)
{
    if(!p || !p->doc || !f || !f->node) return false;
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, f->node);
    if(!el) return false;
    std::shared_ptr<litehtml::render_item> ri = el->get_render_item();
    if(!ri) return false;
    position placement = ri->get_placement();
    out.x = (int) placement.x;
    out.y = (int) placement.y;
    out.w = (int) ri->pos().width;
    out.h = (int) ri->pos().height;
    return out.w > 0 && out.h > 0;
}

/* 鎸囬拡鏄惁钀藉湪鏌愪釜 iframe 鐨勫唴瀹圭洅閲岋紱鍛戒腑鏃堕『甯︾粰瀛愰〉鏈湴鍧愭爣銆?*/
static embedded_frame *frame_at(page *p, int x, int y, int *local_x, int *local_y)
{
    if(!p) return nullptr;
    for(auto &f : p->frames)
    {
        frame_box b;
        if(!frame_box_for(p, f.get(), b)) continue;
        int top = b.y - p->scroll_y;
        if(x >= b.x && x < b.x + b.w && y >= top && y < top + b.h)
        {
            if(local_x) *local_x = x - b.x;
            if(local_y) *local_y = y - top;
            return f.get();
        }
    }
    return nullptr;
}

static void dirty_frame(page *p, embedded_frame *f)
{
    if(!p || !f) return;
    frame_box b;
    if(!frame_box_for(p, f, b)) return;
    int y = b.y - p->scroll_y;
    dirty_union_view(p, b.x, y, b.x + b.w, y + b.h);
}

/* 闃舵50锛氬瓙甯ц嚜宸辩殑绔栧悜婊氬姩鏉°€傚搴?12px锛岀洊鍦ㄥ唴瀹瑰彸渚э紙overlay 椋庢牸锛屽拰鐜颁唬
 * 绉诲姩 WebView 涓€鑷达級锛屼笉鏀瑰彉瀛愰〉 viewport 瀹藉害锛涙嫋鍔ㄦ椂鎸夋媷鎸囨瘮渚嬬畻鐩爣 scroll_y銆?*/
static int frame_scrollbar_width(const embedded_frame *f)
{
    return f && f->child && host_scroll_max(f->child) > 0 ? 12 : 0;
}

static void frame_scrollbar_geom(page *p, embedded_frame *f, frame_box b, int *thumb_y, int *thumb_h)
{
    (void) p;
    int maxs = (f && f->child) ? host_scroll_max(f->child) : 0;
    if(maxs <= 0)
    {
        *thumb_y = *thumb_h = 0;
        return;
    }
    int track_h = b.h;
    int h       = (int) ((long long) track_h * track_h / (track_h + maxs));
    if(h < 24) h = 24;
    if(h > track_h) h = track_h;
    int top = 0;
    if(track_h > h && maxs > 0)
        top = (int) ((long long) (f->child->scroll_y) * (track_h - h) / maxs);
    if(top < 0) top = 0;
    if(top > track_h - h) top = track_h - h;
    *thumb_y = top; /* 杞ㄩ亾鍐呯浉瀵逛綅缃?*/
    *thumb_h = h;
}

static void draw_frame_scrollbar(uint32_t *pixels, int stride_px, page *p, embedded_frame *f,
                                 frame_box b, int ox, int oy)
{
    int sw = frame_scrollbar_width(f);
    if(!pixels || sw <= 0) return;
    int sx = ox + b.w - sw;
    int sy = oy;
    int ey = oy + b.h;
    for(int y = sy; y < ey; y++)
    {
        uint32_t *row = pixels + (size_t) y * (size_t) stride_px + (size_t) sx;
        for(int x = 0; x < sw; x++) row[x] = 0xFFE8E8E8u;
    }
    int ty = 0, th = 0;
    frame_scrollbar_geom(p, f, b, &ty, &th);
    for(int y = sy + ty; y < sy + ty + th; y++)
    {
        uint32_t *row = pixels + (size_t) y * (size_t) stride_px + (size_t) sx;
        for(int x = 0; x < sw; x++) row[x] = 0xFF9A9A9Au;
    }
}

/* 鍛戒腑瀛愬抚婊氬姩鏉℃椂杩斿洖 frame锛屽苟缁欏嚭鎸囬拡鍦ㄨ建閬撳唴鐨勫眬閮?y銆?*/
static embedded_frame *frame_scrollbar_at(page *p, int x, int y, int *local_y)
{
    if(!p) return nullptr;
    for(auto &f : p->frames)
    {
        frame_box b;
        if(!f || !frame_box_for(p, f.get(), b)) continue;
        int sw = frame_scrollbar_width(f.get());
        if(sw <= 0) continue;
        int sy = b.y - p->scroll_y;
        if(x >= b.x + b.w - sw && x < b.x + b.w && y >= sy && y < sy + b.h)
        {
            if(getenv("WEBGLANCE_DIAG"))
                std::fprintf(stderr, "[diag] scrollbar hit %s x=%d y=%d box=%d,%d %dx%d sw=%d\n",
                             f->id.c_str(), x, y, b.x, sy, b.w, b.h, sw);
            if(local_y) *local_y = y - sy;
            return f.get();
        }
    }
    return nullptr;
}

/* 鎷栧姩鏃舵寜"鎷囨寚浣嶇疆 鈫?姣斾緥"绠楃洰鏍?scroll_y锛涚偣杞ㄩ亾绌虹櫧鍒欏厛鎶婃媷鎸囦腑蹇冭烦鍒版寚閽堝銆?*/
static int frame_scrollbar_drag_to(page *p, embedded_frame *f, int local_y, int grab)
{
    if(!p || !f || !f->child) return 0;
    frame_box b;
    if(!frame_box_for(p, f, b)) return 0;
    int maxs = host_scroll_max(f->child);
    if(maxs <= 0) return 0;
    int ty = 0, th = 0;
    frame_scrollbar_geom(p, f, b, &ty, &th);
    int top = local_y - grab;
    if(top < 0) top = 0;
    if(top > b.h - th) top = b.h - th;
    int target = (b.h > th) ? (int) ((long long) top * maxs / (b.h - th)) : 0;
    int delta  = target - f->child->scroll_y;
    if(delta == 0) return 0;
    page_scroll(f->child, delta);
    dirty_frame(p, f);
    return 1;
}


/* 鎶婂瓙椤电敾鍒扮埗缂撳啿銆傚畬鍏ㄥ彲瑙佷笖鑴忓尯瑕嗙洊鏁村潡鏃剁洿鎺ョ敾杩涚埗缂撳啿锛堥浂鎷疯礉锛夛紱
 * 鍚﹀垯鍏堢敾鍒颁复鏃剁紦鍐插啀鎸変氦闆嗘嫹璐濓紝淇濊瘉閮ㄥ垎婊氬嚭瑙嗗彛/灞€閮ㄨ剰鍖轰笉瓒婄晫銆?*/
static void draw_frames(page *p, uint32_t *pixels, int width, int height, int stride_px,
                        int clip_x0, int clip_y0, int clip_x1, int clip_y1)
{
    if(!p || !pixels || width <= 0 || height <= 0) return;
    for(auto &f : p->frames)
    {
        if(!f || !f->child) continue;
        frame_box b;
        if(!frame_box_for(p, f.get(), b)) continue;
        int sx = b.x;
        int inset = p->top_inset;
        if(inset < 0) inset = 0;
        if(inset > height / 2) inset = 0;
        int sy = b.y - p->scroll_y + inset;
        int ix0 = std::max(clip_x0, sx);
        int iy0 = std::max(clip_y0, sy);
        int ix1 = std::min(clip_x1, sx + b.w);
        int iy1 = std::min(clip_y1, sy + b.h);
        ix0     = std::max(ix0, 0);
        iy0     = std::max(iy0, 0);
        ix1     = std::min(ix1, width);
        iy1     = std::min(iy1, height);
        if(ix0 >= ix1 || iy0 >= iy1) continue;

        if(f->child->width != b.w || f->child->height != b.h)
            page_set_viewport(f->child, b.w, b.h);

        bool direct = (sx >= 0 && sy >= 0 && sx + b.w <= width && sy + b.h <= height &&
                       ix0 == sx && iy0 == sy && ix1 == sx + b.w && iy1 == sy + b.h);
        if(direct)
        {
            page_render(f->child, pixels + (size_t) sy * (size_t) stride_px + (size_t) sx, b.w, b.h,
                        stride_px);
            draw_frame_scrollbar(pixels, stride_px, p, f.get(), b, sx, sy);
        }
        else
        {
            std::vector<uint32_t> tmp((size_t) b.w * (size_t) b.h, 0xFFFFFFFFu);
            page_render(f->child, tmp.data(), b.w, b.h, b.w);
            draw_frame_scrollbar(tmp.data(), b.w, p, f.get(), b, 0, 0);
            int copy_w = ix1 - ix0;
            for(int row = iy0; row < iy1; row++)
            {
                uint32_t *dst = pixels + (size_t) row * (size_t) stride_px + (size_t) ix0;
                uint32_t *src = tmp.data() + (size_t) (row - sy) * (size_t) b.w + (size_t) (ix0 - sx);
                std::memcpy(dst, src, (size_t) copy_w * sizeof(uint32_t));
            }
        }
    }
}

/* ------------------------------ 闃舵8锛氶噸寤哄悗鐨勫眬閮ㄩ噸缁?------------------------------ */

static void grow_with_descendants(const litehtml::element *el, int &x0, int &y0, int &x1, int &y1);

/* 鎷嶅揩鐓э細鎶?Lexbor 鑺傜偣 鈫?褰撳墠鐩掑瓙 + 鍐呭鎸囩汗"璁颁笅鏉ャ€? * 蹇呴』鍦?render() 涔嬪悗鎷嶏紙render 涔嬪墠鎵€鏈夌洅瀛愮殑鍧愭爣閮芥槸 0锛夈€?*/
/* litehtml 排版的收尾阶段可能丢掉元素（head、重复根、被 display:none 整棵摘掉的子树），
 * 而 p->map 里是裸指针，后面每次按 map 取 get_placement 都会踩已释放内存。
 * 每轮 render 之后按当前文档树剪一遍，只保留可达元素。 */
static void gather_live_elements(const litehtml::element *el,
                                 std::unordered_set<const litehtml::element *> &live)
{
    if(!el) return;
    live.insert(el);
    for(const auto &child : el->children())
        gather_live_elements(child.get(), live);
}

static void prune_dead_map(page *p)
{
    if(!p || !p->doc) return;
    std::unordered_set<const litehtml::element *> live;
    std::shared_ptr<litehtml::element> root = p->doc->root();
    gather_live_elements(root.get(), live);
    size_t before = p->map.size();
    p->map.erase(std::remove_if(p->map.begin(), p->map.end(),
                                [&](const std::pair<litehtml::element *, lxb_dom_node_t *> &kv) {
                                    return live.find(kv.first) == live.end();
                                }),
                 p->map.end());
    if(p->map.size() != before)
        std::fprintf(stderr, "[page] 剪掉失效元素映射 %zu 个（重建后元素已被 litehtml 释放）\n",
                     before - p->map.size());
}

static void snap_take(page *p)
{
    if(!p) return;
    p->snap.clear();
    p->snap.reserve(p->map.size());
    for(auto &kv : p->map)
    {
        position box = kv.first->get_placement();
        page_snap s;
        s.node = kv.second;
        s.x    = (int) box.x;
        s.y    = (int) box.y;
        s.w    = (int) box.width;
        s.h    = (int) box.height;
        s.sig  = mini_ele::lexbor_node_signature(kv.second);
        s.sx0  = s.x;
        s.sy0  = s.y;
        s.sx1  = s.x + s.w;
        s.sy1  = s.y + s.h;
        grow_with_descendants(kv.first, s.sx0, s.sy0, s.sx1, s.sy1);
        p->snap.push_back(s);
    }
}

/* 闃舵8锛氫竴涓厓绱?瀹為檯鐢诲埌鍝効"= 鑷繁鐨勭洅瀛?鈭?鎵€鏈夊悗浠ｇ殑鐩掑瓙銆? * 鍙湅鑷繁鐨勭洅瀛愪笉澶燂細瀹氬鐩掑瓙閲屾湁娌℃崲琛岀殑闀挎枃鏈椂锛屽瓧褰細婧㈠嚭鑷繁鐨勭洅瀛? * 锛坋vents.html 鐨勬寜閽氨鏄繖鏍凤紝瀹炴祴婕忔帀 996 涓儚绱狅級銆傛枃鏈墖娈垫槸瀹冪殑瀛愬厓绱狅紝
 * 瀛愬厓绱犵殑鐩掑瓙鎵嶆槸瀛楀舰鐨勭湡瀹炶寖鍥淬€?*/
static void grow_with_descendants(const litehtml::element *el, int &x0, int &y0, int &x1, int &y1)
{
    if(!el) return;
    position box = el->get_placement();
    int      bx0 = (int) box.x, by0 = (int) box.y;
    int      bx1 = bx0 + (int) box.width, by1 = by0 + (int) box.height;
    if(bx0 < x0) x0 = bx0;
    if(by0 < y0) y0 = by0;
    if(bx1 > x1) x1 = bx1;
    if(by1 > y1) y1 = by1;
    for(const auto &child : el->children())
    {
        grow_with_descendants(child.get(), x0, y0, x1, y1);
    }
}

/* 鎷挎柊甯冨眬璺熷揩鐓ф瘮锛屾妸"鍙樹簡鐨勫湴鏂?骞舵垚涓€鍧楄剰鍖恒€傝繑鍥?1 琛ㄧず鏈変笢瑗胯閲嶇敾銆? * 鍒?鍙樹簡"鐨勪袱鏉★細鐩掑瓙鍧愭爣/灏哄鍙樹簡锛堥噸鎺掞級锛屾垨鎸囩汗鍙樹簡锛堟枃瀛?鏍峰紡/灞炴€у彉浜嗭級銆? * 涓轰粈涔堜笉鍙湅鐩掑瓙锛氬畾瀹界洅瀛愰噷鎶?"3" 鏀规垚 "4"锛岀洅瀛愪竴妯′竴鏍凤紝鍙湁瀛楀舰鍙樹簡鈥斺€? * 閭ｇ鎯呭喌鍙湁鎸囩汗鑳界湅鍑烘潵锛岃€屽畠鎭板ソ鏄畾鏃跺櫒璁℃暟鍣ㄦ渶甯歌鐨勬牱瀛愩€?*/
static int dirty_from_diff(page *p)
{
    if(!p || !p->doc) return 0;

    size_t n_old = p->snap.size();

    /* 鑺傜偣鎸囬拡 鈫?蹇収涓嬫爣锛汱exbor 鑺傜偣鐨勬寚閽堝湪涓ゆ閲嶅缓涔嬮棿涓嶅彉锛屽彲浠ョ洿鎺ュ綋 key */
    std::unordered_map<lxb_dom_node_t *, size_t> index;
    index.reserve(n_old * 2 + 8);
    for(size_t i = 0; i < n_old; ++i)
    {
        if(p->snap[i].node) index.emplace(p->snap[i].node, i);
    }

    int  changed = 0, added = 0, removed = 0;
    bool any     = false;
    int  ux0 = 0, uy0 = 0, ux1 = 0, uy1 = 0;
    auto grow = [&](int x, int y, int w, int h) {
        if(w <= 0 || h <= 0) return;
        if(!any)
        {
            ux0 = x;
            uy0 = y;
            ux1 = x + w;
            uy1 = y + h;
            any = true;
            return;
        }
        if(x < ux0) ux0 = x;
        if(y < uy0) uy0 = y;
        if(x + w > ux1) ux1 = x + w;
        if(y + h > uy1) uy1 = y + h;
    };

    std::vector<char> seen(n_old, 0);

    for(auto &kv : p->map)
    {
        position box = kv.first->get_placement();
        int      x = (int) box.x, y = (int) box.y, w = (int) box.width, h = (int) box.height;
        uint32_t sig = mini_ele::lexbor_node_signature(kv.second);

        auto it = index.find(kv.second);
        if(it == index.end())
        {
            ++added; /* 鏂板嚭鐜扮殑鍏冪礌锛堣剼鏈彃杩涙潵鐨勶級 */
            int ax0 = x, ay0 = y, ax1 = x + w, ay1 = y + h;
            grow_with_descendants(kv.first, ax0, ay0, ax1, ay1);
            grow(ax0, ay0, ax1 - ax0, ay1 - ay0);
            continue;
        }
        page_snap &o = p->snap[it->second];
        seen[it->second] = 1;
        if(o.x != x || o.y != y || o.w != w || o.h != h)
        {
            ++changed;
            /* 鏃т綅缃紙鍚棫瀛愭爲婧㈠嚭鐨勯儴鍒嗭級瑕佹槸涓嶉噸鐢伙紝鏃у唴瀹逛細鐣欏湪鍘熷湴 */
            grow(o.sx0, o.sy0, o.sx1 - o.sx0, o.sy1 - o.sy0);
            int nx0 = x, ny0 = y, nx1 = x + w, ny1 = y + h;
            grow_with_descendants(kv.first, nx0, ny0, nx1, ny1);
            grow(nx0, ny0, nx1 - nx0, ny1 - ny0);
        } else if(o.sig != sig)
        {
            ++changed;
            int nx0 = x, ny0 = y, nx1 = x + w, ny1 = y + h;
            grow_with_descendants(kv.first, nx0, ny0, nx1, ny1);
            grow(nx0, ny0, nx1 - nx0, ny1 - ny0);
        }
    }
    for(size_t i = 0; i < n_old; ++i)
    {
        if(!seen[i] && p->snap[i].node)
        {
            ++removed; /* 琚剼鏈垹鎺夌殑鍏冪礌 */
            grow(p->snap[i].sx0, p->snap[i].sy0, p->snap[i].sx1 - p->snap[i].sx0,
                 p->snap[i].sy1 - p->snap[i].sy0);
        }
    }

    if(!any) return 0; /* 閲嶅缓浜嗭紝浣嗙敾闈笂涓€鐐规病鍙樷€斺€旇繛閲嶇粯閮界渷浜?*/

    /* 杈圭紭鐣?2 px锛氭枃瀛楃殑闄嶉儴/鎶楅敮榻夸細瓒呭嚭鐩掑瓙涓€涓ゅ儚绱狅紙瀹炴祴 events.html 鐨勬寜閽笅娌?     * 姝ｅソ鍦ㄨ剰鍖哄澶氬嚭 1 琛?2 涓儚绱狅級锛屼笉鐣欒繖鐐逛綑閲忓氨浼氱暀涓嬩竴鏉℃棫杈广€?*/
    ux0 -= 2;
    uy0 -= 2;
    ux1 += 2;
    uy1 += 2;

    int w = ux1 - ux0, h = uy1 - uy0;
    /* 鍙樺寲闈㈠お澶у氨閫€鍥炴暣灞忥細鍑犲崄涓皬鐩掑瓙鎷煎嚭鏉ョ殑骞堕泦鍙嶈€屼笉姣斾竴娆℃暣灞忎究瀹滐紝
     * 鑰屼笖杩欑"椤甸潰鏁翠綋閲嶆帓"鐨勫満鏅湰鏉ュ氨娌℃湁灞€閮ㄥ彲鐢?*/
    long area = (long) w * (long) h;
    bool full = area > (long) p->width * (long) p->height * 6L / 10L;
    if(full)
    {
        dirty_all(p, "DOM rebuild (too much changed)");
    } else
    {
        dirty_union_view(p, ux0, uy0 - p->scroll_y, ux1, uy1 - p->scroll_y);
    }

    /* 鏃ュ織鏀舵暃锛氬墠 3 娆￠€愭潯鎵擄紝涔嬪悗姣?64 娆′竴鏉★紙鏃х殑"姣忔涓€琛?鍦ㄥ畾鏃跺櫒椤甸潰涓婁細鍒峰埌鍑犲崈琛岋級銆?     * 琛岄噷甯︿笂"鍙樹簡鍑犱釜鐩掑瓙 / 鑴忓尯澶氬ぇ"锛岃繖涔熸槸灞€閮ㄩ噸缁樺埌搴曠渷浜嗗灏戠殑鍞竴璇佹嵁銆?*/
    ++p->rebuild_count;
    if(p->rebuild_count <= 3 || (p->rebuild_count % 64) == 0)
    {
        std::fprintf(stderr, "[page] DOM 閲嶅缓 #%d锛氬彉鍖?%d / 鏂板 %d / 鍒犻櫎 %d 涓洅瀛愶紝鑴忓尯 %d,%d %dx%d%s\n",
                     p->rebuild_count, changed, added, removed, ux0, uy0 - p->scroll_y, w, h,
                     full ? "锛堥€€鍥炴暣灞忥級" : "");
    }
    return 1;
}

extern "C" {

/* 闃舵10 鐨勫厓绱犵骇婊氬姩閽╁瓙瀹氫箟鍦?rebuild_if_dirty 涔嬪悗锛堥偅閲屾墠鑳界洿鎺ヨ皟閲嶅缓锛夛紝
 * 浣?page_create 鏇存棭灏辨妸瀹冧滑鎸傝繘 js_host锛屾墍浠ュ厛鍦ㄥ悓涓€涓摼鎺ユ閲岀粰澹版槑銆?*/
static int  host_elem_scroll(void *user, lxb_dom_node_t *node, int horizontal);
static void host_set_elem_scroll(void *user, lxb_dom_node_t *node, int horizontal, int value);
/* 闃舵11 鐨勫厓绱犲嚑浣曢挬瀛愬悓鐞嗭紙page_create 閲岃鎸傝繘 js_host锛?*/
static int  host_elem_metric(void *user, lxb_dom_node_t *node, int which);
static lxb_dom_node_t *host_offset_parent(void *user, lxb_dom_node_t *node);
/* 闃舵17 绗竷鐗囷細鎸夎鍙ｅ潗鏍囧懡涓紙document.elementFromPoint锛?*/
static lxb_dom_node_t *host_hit_test(void *user, int x, int y);
static int            host_caret_at_x(void *user, lxb_dom_node_t *node, int x, int *byte_offset);
/* 闃舵17 绗崄鐗囷細getComputedStyle 鐨勫涓诲疄鐜帮紙鍙毚闇?litehtml css_properties 鐪熸湁鐨勫瓧娈碉級 */
static int            host_computed_style(void *user, lxb_dom_node_t *node, const char *prop, char *buf, int cap);
/* 闃舵12 绗簩鐗囩殑鐒︾偣閽╁瓙锛堝悓鏍疯鎸傝繘 js_host锛?*/
static lxb_dom_node_t *host_get_focus(void *user);
static size_t           host_get_value(void *user, lxb_dom_node_t *node, char *out, int cap);
static void             host_set_value(void *user, lxb_dom_node_t *node, const char *text);
static int              host_get_caret(void *user, lxb_dom_node_t *node);
static void             host_set_caret(void *user, lxb_dom_node_t *node, int caret);
/* 闃舵16 绗簩鐗囩殑閫夊尯閽╁瓙锛堝悓鏍疯鎸傝繘 js_host锛?*/
static int              host_get_sel(void *user, lxb_dom_node_t *node, int *start, int *end);
static void             host_set_sel(void *user, lxb_dom_node_t *node, int start, int end);
static int             host_set_focus(void *user, lxb_dom_node_t *node);
/* 闃舵16 绗簩鐗囷細鐐瑰嚮鍛戒腑鐨勪袱涓皬宸ュ叿銆俻age_mouse_down 鍦ㄦ枃浠堕噷鍑虹幇寰楁瘮瀹冧滑鏃╋紝
 * 鎵€浠ュ厛澹版槑锛堝畾涔夊湪杈撳叆妗嗙紪杈戦偅涓€鑺傦紝鍜?edit_caret_rect 鍚屾锛夈€?*/
static lxb_dom_node_t *input_ancestor(lxb_dom_node_t *n);
static int             edit_byte_at_x(page *p, lxb_dom_node_t *node, int doc_x);
static void            dirty_edit_box(page *p);
static int             page_focus_set(page *p, lxb_dom_node_t *node);
/* 闃舵14 鐨?canvas 鑴忓尯閽╁瓙锛坧age_create 閲岃鎸傝繘 js_host锛?*/
static void            host_invalidate_node(void *user, lxb_dom_node_t *node);
/* 闃舵15锛歞ocument.title 鈫?绐楀彛鏍囬锛堝悓鏍疯鍦?page_create 閲屾寕杩?js_host锛?*/
static void            host_set_title(void *user, const char *text);
/* 闃舵34锛氳法鏂囨。瀵艰埅 / 閲嶈浇鐨勬剰鍥捐褰曪紙涔熻鍦?page_create 閲屾寕杩?js_host锛?*/
static int             host_request_navigation(void *user, const char *url, int replace);
static int             host_request_reload(void *user);
static int             host_request_history_go(void *user, int delta);
static int             host_history_length(void *user);
/* 闃舵36锛歚<a target="_blank">` 鐨勬柊鏍囩鎰忓浘 */
static int             host_request_new_tab(void *user, const char *url);

/* 璋冭瘯寮€鍏筹細WEBGLANCE_FORCE_FALLBACK=1 鏃跺己鍒惰蛋"Lexbor 瑙ｆ瀽澶辫触 鈫?鍥為€€ gumbo"杩欐潯璺緞銆? * 瀛樺湪鐨勭悊鐢卞彧鏈変竴涓€斺€旈檷绾ф彁绀烘潯锛圧18锛夊湪鐪熷疄鐜閲屽嚑涔庤Е鍙戜笉鍒帮紝寰楁湁鍔炴硶楠岃瘉瀹冦€? * 鐢熶骇浣跨敤涓嶈璁捐繖涓幆澧冨彉閲忋€?*/
static bool force_fallback()
{
    const char *v = std::getenv("WEBGLANCE_FORCE_FALLBACK");
    return v && v[0] && v[0] != '0';
}

/* 闃舵13 绗竴鐗囷細localStorage 鐨勫瓧鑺傚嚭鍏ュ彛銆傞〉闈㈠眰鍙煡閬?"璺緞 + 缂撳啿""锛? * 鏂囦欢浣嶇疆涓庤鍐欑粏鑺傚湪 storage_win.cpp锛坵indows.h 涓?litehtml 鏈夊悓鍚嶇鍙凤紝涓嶈兘鍚?TU锛夛紝
 * 搴忓垪鍖栨牸寮忓湪 js_dom.cpp銆備笁灞傚悇绠′竴娈碉紝璋佹崲瀹炵幇閮戒笉鐗靛姩鍙﹀涓ゅ眰銆?*/
static size_t host_storage_read(void *user, char *out, int cap)
{
    page *p = static_cast<page *>(user);
    if(!p || p->storage_path.empty()) return 0;
    return (size_t) mini_ele_storage_load(p->storage_path.c_str(), out, cap);
}

static int host_storage_write(void *user, const char *text, int len)
{
    page *p = static_cast<page *>(user);
    if(!p || p->storage_path.empty()) return 0;
    return mini_ele_storage_save(p->storage_path.c_str(), text, len);
}

/* 闃舵13 绗笁鐗囷細`storage` 浜嬩欢鐨勪笁浠跺師鏂欍€? *  identity 鐩存帴缁欏簱鏂囦欢璺緞锛堝悓涓€涓?.dat = 鍚屼竴涓簱锛夛紱stamp 鏄枃浠剁殑"浠?锛? *  url 鏄枃妗?URL锛堟湰宸ョ▼鎸?椤甸潰鎵€鍦ㄧ洰褰?鎷兼垚 file:/// 褰㈠紡锛夈€?*/
static size_t host_storage_ident(void *user, char *out, int cap)
{
    page *p = static_cast<page *>(user);
    if(!p || p->storage_path.empty() || !out || cap <= 0) return 0;
    size_t n = p->storage_path.size();
    if(n >= (size_t) cap) n = (size_t) cap - 1;
    std::memcpy(out, p->storage_path.c_str(), n);
    out[n] = '\0';
    return n;
}

static long long host_storage_stamp(void *user)
{
    page *p = static_cast<page *>(user);
    if(!p || p->storage_path.empty()) return 0;
    return mini_ele_storage_stamp(p->storage_path.c_str());
}

static size_t host_page_url(void *user, char *out, int cap)
{
    page *p = static_cast<page *>(user);
    if(!p || !out || cap <= 0) return 0;
    size_t n = p->page_url.size();
    if(n >= (size_t) cap) n = (size_t) cap - 1;
    std::memcpy(out, p->page_url.c_str(), n);
    out[n] = '\0';
    return n;
}

/* 闃舵29锛歭ocation.href 鐢?*鏂囨。** URL銆傛病鏈?document_url 鏃堕€€鍥炵洰褰?URL锛? * 淇濇寔闃舵26 涔嬪墠鐨勮涓轰笉鍙橈紙绾唴鑱旈〉闈㈡湰鏉ュ氨娌℃湁鏂囦欢璺緞锛夈€?*/
static size_t host_document_url(void *user, char *out, int cap)
{
    page *p = static_cast<page *>(user);
    if(!p || !out || cap <= 0) return 0;
    const std::string &u = p->document_url.empty() ? p->page_url : p->document_url;
    size_t n = u.size();
    if(n >= (size_t) cap) n = (size_t) cap - 1;
    std::memcpy(out, u.c_str(), n);
    out[n] = '\0';
    return n;
}

/* 闃舵49锛歩frame JS 妗ョ殑瀹夸富渚с€傚抚鏍戝彧鍦ㄩ〉闈㈠眰锛孞S 灞傛寜 id 鎵剧洿鎺ュ瓙甯э紱
 * 宓屽甯х敱鍚勮嚜鐨勭埗椤佃浆鍙戯紝璺ㄥ眰涓嶉亶鍘嗭紝閬垮厤涓€涓?id 鍦ㄦ暣妫垫爲閲岃璇В銆?*/
static embedded_frame *frame_by_id(page *p, const char *id)
{
    if(!p || !id || !id[0]) return nullptr;
    for(auto &f : p->frames)
        if(f->id == id) return f.get();
    return nullptr;
}

static int host_frame_count(void *user)
{
    page *p = static_cast<page *>(user);
    return p ? (int) p->frames.size() : 0;
}

static int host_frame_id_at(void *user, int index, char *out, int cap)
{
    page *p = static_cast<page *>(user);
    if(!p || !out || cap <= 0 || index < 0 || index >= (int) p->frames.size()) return 0;
    std::snprintf(out, (size_t) cap, "%s", p->frames[(size_t) index]->id.c_str());
    return 1;
}

static int host_frame_id_for_node(void *user, lxb_dom_node_t *node, char *out, int cap)
{
    page *p = static_cast<page *>(user);
    if(!p || !node || !out || cap <= 0) return 0;
    for(auto &f : p->frames)
        if(f->node == node)
        {
            std::snprintf(out, (size_t) cap, "%s", f->id.c_str());
            return 1;
        }
    return 0;
}

static int host_frame_same_origin(void *user, const char *frame_id)
{
    page *p = static_cast<page *>(user);
    embedded_frame *f = frame_by_id(p, frame_id);
    if(!f || !f->child) return 0;
    /* about:blank / no-src frames inherit the parent document's origin. */
    if(!f->opaque_origin && (f->src.empty() || f->src == "about:blank")) return 1;
    /* sandbox 鏈?allow-same-origin锛氫笉绠?URL 鏄惁鐩稿悓閮芥寜 opaque origin 闅旂銆?*/
    if(f->opaque_origin || f->child->opaque_origin) return 0;
    if(getenv("WEBGLANCE_DIAG"))
        std::fprintf(stderr, "[diag] frame same-origin %s parent=[%s] child=[%s]\n", frame_id,
                     p->origin.c_str(), f->child->origin.c_str());
    return f->child->origin == p->origin ? 1 : 0;
}

static int host_frame_eval(void *user, const char *frame_id, const char *code, char *out, int out_cap,
                           char *err, int err_cap)
{
    page *p = static_cast<page *>(user);
    embedded_frame *f = frame_by_id(p, frame_id);
    if(!f || !f->child || !f->child->js || !code) return 0;

    if(out && out_cap > 0) out[0] = '\0';
    if(err && err_cap > 0) err[0] = '\0';
    bool ok = mini_ele::js_eval_global_capture(f->child->js, code, std::strlen(code), "iframe-eval", out, out_cap,
                                               err, err_cap);
    return ok ? 1 : 0;
}

static int host_frame_post(void *user, const char *frame_id, const char *json, const char *target_origin)
{
    page *p = static_cast<page *>(user);
    embedded_frame *f = frame_by_id(p, frame_id);
    if(!p || !f || !f->child || !json) return 0;
    if(target_origin && target_origin[0] && std::strcmp(target_origin, "*") != 0 &&
       f->child->origin != target_origin)
        return 0;

    frame_message m;
    m.json      = json;
    m.origin    = p->origin;
    m.source_id = p->frame_id;
    f->child->inbox.push_back(std::move(m));
    return 1;
}

static int host_parent_post(void *user, const char *json, const char *target_origin)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->parent_page || !json) return 0;
    if(target_origin && target_origin[0] && std::strcmp(target_origin, "*") != 0 &&
       p->parent_page->origin != target_origin)
        return 0;

    frame_message m;
    m.json      = json;
    m.origin    = p->origin;
    m.source_id = p->frame_id;
    p->parent_page->inbox.push_back(std::move(m));
    return 1;
}

static std::string js_quote(const std::string& s)
{
    std::string out = "\"";
    for(char c : s)
    {
        if(c == '\\' || c == '"') { out += '\\'; out += c; }
        else if(c == '\n') out += "\\n";
        else if(c == '\r') out += "\\r";
        else out += c;
    }
    out += '"';
    return out;
}

static int host_parent_set(void *user, const char *name, const char *json)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->parent_page || !p->parent_page->js || !name || !json) return 0;
    std::string code = "globalThis[" + js_quote(name) + "] = " + json + ";";
    char out[64] = {0}, err[256] = {0};
    return mini_ele::js_eval_global_capture(p->parent_page->js, code.c_str(), code.size(),
                                            "parent-set", out, (int) sizeof(out), err,
                                            (int) sizeof(err)) ? 1 : 0;
}

static int host_self_id(void *user, char *out, int cap)
{
    page *p = static_cast<page *>(user);
    if(!p || !out || cap <= 0) return 0;
    std::snprintf(out, (size_t) cap, "%s", p->frame_id.c_str());
    return p->frame_id.empty() ? 0 : 1;
}

static int host_has_parent(void *user)
{
    page *p = static_cast<page *>(user);
    return (p && p->parent_page) ? 1 : 0;
}

/* 闃舵50锛歴andbox 娌″啓 allow-popups锛堟垨娌″啓 allow-modals锛夋椂锛屽搴斿姩浣滅洿鎺ユ嫆缁濄€? * 闈?sandbox 椤甸潰涓€寰嬪厑璁搞€?*/
static int host_allow_popups(void *user)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->sandbox_present) return 1;
    return (p->sandbox_flags & kSandboxPopups) ? 1 : 0;
}

/* 闃舵13 绗簩鐗囷細fetch 鐨勫彇瀛楄妭鍑哄叆鍙ｃ€傞〉闈㈠眰鍙垽鏂?杩欐槸涓嶆槸 http(s)"锛? * 鐪熸鐨勮姹備笌鏂囦欢璇诲彇閮藉湪 net_win.cpp锛坵indows.h / winhttp.h 涓嶈兘杩涜繖涓?TU锛岃 R39锛夈€? * **鍚屾**锛氳皟鐢ㄥ畠鐨勮剼鏈細闃诲鍒板搷搴斿洖鏉ユ垨瓒呮椂鈥斺€斾笉寮€绾跨▼鏄?R12 鐨勫彇鑸嶃€?*/
static int host_net_fetch(void *user, const char *url, const char *method, const char *headers, const char *body,
                          int body_len, int timeout_ms, char **out_body, int *out_len, int *out_status,
                          char **out_headers, char *err, int errcap)
{
    page *p = static_cast<page *>(user);
    if(!p || !url || !url[0]) return -1;

    auto has_prefix = [](const char *s, const char *prefix) {
        size_t n = 0;
        while(prefix[n]) n++;
        for(size_t i = 0; i < n; ++i)
        {
            char c = s[i];
            if(c >= 0 && c < 0x20) return false;
            if(c >= (char)0x41 && c <= (char)0x5A) c = (char) (c - 0x41 + 0x61);
            if(c != prefix[i]) return false;
        }
        return true;
    };

    /* 闃舵17 绗簩鍗佷節鐗囷細--base-url 鏃舵妸**绔欑偣鏍硅矾寰?*锛?/login" 杩欑锛夎В鏋愭垚缁濆
     * http(s)銆傞〉闈㈣嚜宸辩殑鐩稿璧勬簮锛?platform-config.json"锛変粛鎸?file:/// 椤甸潰鐩綍鍙栵紝
     * 鍚﹀垯鐧诲綍椤靛惎鍔ㄦ椂璇婚厤缃細琚鍙戝埌 API 鏈嶅姟銆?*/
    std::string resolved;
    const char *final_url = url;
    const char *base = (p->cont ? p->cont->base_dir.c_str() : "");
    if(!p->request_base.empty() && url[0] == '/' && url[1] != '/')
    {
        resolved = p->request_base + url;
        final_url = resolved.c_str();
    }
    else if(base && (base[0] == 'h' || base[0] == 'H') &&
            (has_prefix(base, "http://") || has_prefix(base, "https://")) &&
            !has_prefix(final_url, "http://") && !has_prefix(final_url, "https://"))
    {
        /* 闃舵37锛欻TTP 鏂囨。閲岀殑 fetch("data.json") 瑕佽惤鍦ㄦ枃妗ｅ悓鐩綍锛?         * 涓嶆槸鏈湴鏂囦欢绯荤粺銆傛牴璺緞 "/x" 鎷煎洖 origin銆?*/
        if(url[0] == '/' && url[1] != '/')
        {
            size_t scheme = std::string(base).find("://");
            size_t slash  = (scheme == std::string::npos) ? std::string::npos
                                                          : std::string(base).find('/', scheme + 3);
            resolved = ((slash == std::string::npos) ? std::string(base) : std::string(base).substr(0, slash)) + url;
        }
        else if(url[0] != '/')
        {
            resolved = std::string(base) + "/" + url;
        }
        if(!resolved.empty()) final_url = resolved.c_str();
    }

    if(has_prefix(final_url, "http://") || has_prefix(final_url, "https://"))
        return mini_ele_http_request(final_url, method, headers, body, body_len, timeout_ms, out_body, out_len,
                                     out_status, out_headers, nullptr, err, errcap);

    return mini_ele_file_request(base, url, out_body, out_len, out_status, out_headers, err, errcap);
}

static void host_net_free(void *user, char *p_bytes)
{
    (void) user;
    mini_ele_bytes_free(p_bytes);
}

page_t *page_create(const char *html, int width, int height, const page_options *opts)
{
    return page_create_internal(html, width, height, opts, nullptr, nullptr, 0);
}

static page *page_create_internal(const char *html, int width, int height, const page_options *opts,
                                  page *parent, const char *frame_id, int frame_depth)
{
    if(!html)
    {
        std::fprintf(stderr, "[page] html 涓虹┖\n");
        return nullptr;
    }
    if(width <= 0) width = 800;
    if(height <= 0) height = 600;

    page *p = new page();
    p->parent_page = parent;
    p->frame_depth = frame_depth;
    if(frame_id) p->frame_id = frame_id;
    p->cont = new olive_container();
    p->width  = width;
    p->height = height;
    p->cont->viewport_w = width;
    p->cont->viewport_h = height;

    /* 闃舵6锛氬厛鎶婃爣棰樺彇鍑烘潵锛堢獥鍙ｆ爣棰樿瀹冿紝涓庤В鏋愬櫒鏃犲叧锛?*/
    extract_title(html, p->title, sizeof p->title);

    if(opts)
    {
        if(opts->font_path) p->cont->font_path = opts->font_path;
        if(opts->font_family) p->cont->font_family = opts->font_family;
        if(opts->base_dir) p->cont->base_dir = opts->base_dir;
        if(opts->default_font_size > 0) p->cont->default_font_size = opts->default_font_size;
        if(opts->background != 0) p->background = opts->background;
        if(opts->initial_hash) p->initial_hash = opts->initial_hash;
        if(opts->doc_history_len > 0) p->doc_history_len = opts->doc_history_len;
        p->sandbox_present = opts->sandbox_present ? 1 : 0;
        p->sandbox_flags   = opts->sandbox_flags;
    }
    /* 鑴氭湰鎵ц鍓嶅氨瑕佽兘鏌ュ浘鐗囧昂瀵革紙img.naturalWidth锛夛紝鎵€浠ユ椿鍔ㄩ〉鍦ㄩ€夐」钀藉湴鍚庡氨鐧昏銆?*/
    g_active_page = p;

    /* 闃舵13 绗竴鐗囷細localStorage 鐨勮惤鐩樿矾寰勩€傛寜 base_dir 鏁ｅ垪 => 鍚屼竴鐩綍鐨勯〉闈㈠叡鐢ㄤ竴涓簱锛?     * 娌℃湁 base_dir 涔熻兘鐢紙鏁ｅ垪绌轰覆锛夛紝鍙槸鎵€鏈?娌＄粰鐩綍"鐨勯〉闈㈠叡鐢ㄤ竴鏉″簱銆?*/
    {
        char path_buf[512] = {0};
        if(mini_ele_storage_path(opts ? opts->base_dir : nullptr, path_buf, (int) sizeof path_buf))
            p->storage_path = path_buf;
        else
            std::fprintf(stderr, "[storage] 绠椾笉鍑哄簱璺緞锛屾湰椤?localStorage 涓嶅彲鐢╘n");
    }

    /* 闃舵13 绗笁鐗囷細storage 浜嬩欢鐨?url 瀛楁 = 鏂囨。 URL銆傛湰宸ョ▼椤甸潰娌℃湁鐪?URL锛?     * 鐢?椤甸潰鎵€鍦ㄧ洰褰?鎷间竴涓?file:/// 褰㈠紡锛涘悓鐩綍鐨勯〉闈?url 鐩稿悓锛屽拰娴忚鍣ㄧ殑鍙ｅ緞涓€鑷淬€?     *
     * 闃舵26 绗竴鐗囷細鐩綍鍏堣ˉ鎴?*缁濆璺緞**鍐嶆嫾銆傝窇鍦?build\ 涓嬬敤 --html ..\tests\x.html
     * 鏃?base_dir 鏄浉瀵硅矾寰勶紝location.href 浼氬彉鎴?"file:///../tests/"鈥斺€旈敋鐐硅В鏋愬嚭鏉ョ殑
     * 鍦板潃涔熷甫 ".."锛宯etwork 闈㈡澘閲屽氨鏄竴鏉＄湅涓嶆噦鐨?URL銆傝ˉ鎴愮粷瀵硅矾寰勫悗
     * location.href = "file:///C:/Users/鈥?tests/"锛屼笌娴忚鍣ㄥ彛寰勪竴鑷淬€?*/
    if(opts && opts->base_dir && opts->base_dir[0])
    {
        std::string d = opts->base_dir;
        for(size_t i = 0; i < d.size(); i++)
            if(d[i] == '\\') d[i] = '/';
        bool absolute = !d.empty() && (d[0] == '/' || d[0] == '\\' ||
                                       (d.size() >= 2 && std::isalpha((unsigned char) d[0]) && d[1] == ':'));
        const bool http_base = d.compare(0, 7, "http://") == 0 || d.compare(0, 8, "https://") == 0;
        if(!absolute && !http_base)
        {
            char full[2048] = {0};
            if(_fullpath(full, opts->base_dir, (int) sizeof full) != nullptr)
            {
                d = full;
                for(size_t i = 0; i < d.size(); i++)
                    if(d[i] == '\\') d[i] = '/';
            }
        }
        while(!d.empty() && d.back() == '/') d.pop_back();
        /* 闃舵37锛欻TTP 鏂囨。鐨?page_url 鏈韩灏辨槸缃戠粶鐩綍锛屼笉鑳藉啀濂椾竴灞?file:///銆?         * 鏈湴鏂囨。浠嶆寜鑰佸彛寰勶細file:///C:/dir/銆?*/
        p->page_url = http_base ? (d + "/") : ("file:///" + d + "/");
        /* 闃舵29锛氭枃妗?URL锛坆ase_dir 鐨?*鏂囦欢鍚?*閮ㄥ垎鐢?main 浼犺繘鏉ワ級銆?         * 鍙帴鍙楃粷瀵?file:/// 鎴?http(s)锛屽埆鐨勫啓娉曞畞鍙笉鐢紝鍏嶅緱 location.href 鍙樻垚鎬覆銆?*/
        if(opts->document_url && opts->document_url[0])
        {
            std::string u = opts->document_url;
            if(u.compare(0, 8, "file:///") == 0 || u.compare(0, 7, "http://") == 0 ||
               u.compare(0, 8, "https://") == 0)
                p->document_url = u;
        }
    }
    /* 闃舵17 绗簩鍗佷節鐗囷細璇锋眰鍩哄噯锛?-base-url锛夈€傚幓鎺夊熬鏂滄潬锛岃В鏋愭椂缁熶竴琛ャ€?*/
    if(opts && opts->request_base && opts->request_base[0])
    {
        p->request_base = opts->request_base;
        while(!p->request_base.empty() && p->request_base.back() == '/') p->request_base.pop_back();
        std::fprintf(stderr, "[net] 璇锋眰鍩哄噯 = %s\n", p->request_base.c_str());
    }

    /* 闃舵49锛歰rigin 鍦ㄨ窇鑴氭湰鍓嶅氨瀹氫笅鏉ャ€俰frame.contentDocument 鐨勫悓婧愬垽鏂€?     * postMessage 鐨?targetOrigin 閮介潬瀹冿紱涓嶅湪姣忔鍙栫敤鏃堕噸鏂扮寽銆?*/
    {
        std::string doc_url = !p->document_url.empty() ? p->document_url : p->page_url;
        p->origin = url_origin(doc_url);
        if(p->origin.empty() && parent)
            p->origin = parent->origin; /* srcdoc / about:blank 缁ф壙鐖?origin */
        /* 闃舵50锛歰paque sandbox 鍦ㄨ剼鏈墽琛屽墠灏辨妸 origin 瀹氭垚 "null"锛?         * 鍚﹀垯棣栧睆 <script> 閲岀殑 postMessage/window.open 浼氭寜鐪熷疄 origin 鏀捐銆?*/
        if(p->sandbox_present && !(p->sandbox_flags & kSandboxSameOrigin))
        {
            p->opaque_origin = 1;
            p->origin        = "null";
        }
    }

    /* 鍏煎妗ｏ細Element Plus / pure-admin 杩欑被鍚庡彴妯℃澘鐨勫竷灞€瀹瑰櫒渚濊禆娴忚鍣?flex 鐨?     * "鍐呭鎾戦珮"琛屼负锛屼笂娓?litehtml 鍦ㄧ櫨鍒嗘瘮楂樺害 + 鍒楀悜 flex 涓婁細鎶婄洅鎶樺彔鎴?0锛?     * 瀵艰嚧鍐呭鍖鸿鍘嬫垚涓€鏉＄獎甯︺€佽彍鍗曢」涓嶈繘缁樺埗銆傝繖閲屽彧瀵?*鏄庣‘鏀寔鐨勫瓙闆?*
     * 锛圗lement Plus 鍚庡彴椤碉級鍋氬潡绾у厹搴曪紝涓嶆敼绗笁鏂规簮鐮侊紝涔熶笉褰卞搷鏅€氱珯鐐广€?*/
    std::string compat_html_storage;
    const char *compat_html = html;
    if(html && std::strstr(html, "</head>"))
    {
        static const char kCompatCss[] =
            "<style id=\"miniele-compat\">"
            ".el-scrollbar__wrap,.el-scrollbar__view{display:block!important;height:100%!important}"
            ".outer-most{display:block!important}"
            /* 闃舵17 绗笁鍗佷簲鐗囷細Element Plus 鐨?el-card 鏄?display:flex + column锛?             * 涓婃父 litehtml 瀵硅繖涓粍鍚堢畻涓嶅嚭鑷姩楂樺害锛屽崱鐗囧拰 body 閮芥槸 0 楂橈紝鏁撮〉鍐呭
             * 鍙墿 header 涓€琛屻€傛槑纭敮鎸佸瓙闆嗛噷鎶婂崱鐗囬檷绾ф垚鍧楃骇锛堜笉褰卞搷鍗＄墖鍐呭叾浠栫粍浠讹級銆?*/
            ".el-card{display:block!important}"
            ".el-card__body{display:block!important;height:auto!important}"
            /* Element Plus 鐨勮緭鍏ユ/涓嬫媺妗嗚竟妗嗘槸 inset box-shadow锛宭itehtml 涓嶇敾 inset
             * 闃村奖锛屾帶浠朵細鍙樻垚"娌℃鐨勭櫧鍧?銆傚瓙闆嗛噷鎹㈡垚绛変环 1px 瀹炵嚎杈规銆?*/
            ".el-input__wrapper,.el-select__wrapper,.el-textarea__inner{"
            "box-shadow:none!important;border:1px solid #dcdfe6!important}"
            /* Element Plus 鐨勫脊绐楅伄缃╂槸 fixed + left/right:0锛屼笂娓?litehtml 瀵?fixed 鐨?             * right/bottom 涓嶆拺瀹斤紝涓旀妸 containing block 鍘熺偣绠楀埌闈欐€佺埗绾э紙瀹炴祴 244,551锛夛紝
             * 寮圭獥琚帹鍒拌鍙ｅ銆傛槑纭敮鎸佸瓙闆嗛噷鏀规垚 absolute 閿氬埌椤甸潰鍘熺偣 + 瑙嗗彛瀹介珮銆?*/
            ".el-overlay,.el-overlay-dialog{position:absolute!important;left:0!important;top:0!important;"
            "width:100%!important;height:100%!important}"
            "</style>";
        compat_html_storage = std::string(html);
        size_t at = compat_html_storage.find("</head>");
        compat_html_storage.insert(at, kCompatCss);
        compat_html = compat_html_storage.c_str();
    }

    try
    {
        if(opts && opts->parser == 1)
        {
            /* 闃舵2/3锛欴OM 鐢?Lexbor 鎻愪緵锛宭itehtml 鍙仛甯冨眬涓庣粯鍒?*/
            p->lex = force_fallback() ? nullptr : mini_ele::lexbor_parse(compat_html);
            if(p->lex)
            {
                p->cont->lex_doc = p->lex; /* 闃舵47锛?link integrity> 鍙嶆煡 */
                /* 闃舵12 绗笁鐗囷細`<input value="abc">` 鐨勫垵鍊艰鍙樻垚瀹冪殑鏂囨湰瀛愯妭鐐规墠鑳借鎺掔増銆?                 * 杩欎竴姝ュ湪寤烘爲涔嬪墠鍋氾紝绗竴娆＄敾鍑烘潵灏辨湁鍊硷紝涓嶉渶瑕佺瓑鐒︾偣銆?*/
                mini_ele::lexbor_init_input_values(mini_ele::lexbor_document_node(p->lex));
                p->doc = mini_ele::lexbor_build_document(p->lex, p->cont, litehtml::master_css, {}, &p->map,
                                                          p->cont->base_dir);
                if(p->doc)
                {
                    std::fprintf(stderr, "[page] 瑙ｆ瀽鍣?= Lexbor锛堥樁娈?/4锛夛紝litehtml 鍙仛甯冨眬涓庣粯鍒禱n");
                }
            } else
            {
                /* 鍥為€€鏄埢鎰忕殑锛氭ˉ鎺ュ眰鍑洪棶棰樻椂蹇呴』杩樿兘鐢诲嚭涓滆タ锛屽惁鍒欐棤娉曞垽鏂棶棰樺嚭鍦ㄦˉ鎺ヨ繕鏄覆鏌撱€?                 * 浣嗛檷绾ц鍙锛圧18锛夛細鑴氭湰涓庝簨浠跺湪杩欐潯璺緞涓婁笉鍙敤锛岀敾闈㈤《閮ㄧ敾鎻愮ず鏉°€?*/
                std::fprintf(stderr, "[page] Lexbor 瑙ｆ瀽澶辫触锛屽洖閫€鍒板唴缃?gumbo 瑙ｆ瀽鍣紙鑴氭湰涓庝簨浠朵笉鍙敤锛塡n");
                p->doc      = document::createFromString(estring(compat_html), p->cont);
                p->degraded = 1;
            }
        } else
        {
            p->doc = document::createFromString(estring(compat_html), p->cont);
            std::fprintf(stderr, "[page] 瑙ｆ瀽鍣?= gumbo锛坙itehtml 鍐呯疆锛夛紱gumbo 璺緞娌℃湁鍙彉 DOM锛屼笉鎵ц鑴氭湰\n");
        }
    } catch(const std::exception &e)
    {
        std::fprintf(stderr, "[page] HTML 瑙ｆ瀽寮傚父锛?s\n", e.what());
        delete p->cont;
        delete p;
        return nullptr;
    }

    if(!p->doc)
    {
        std::fprintf(stderr, "[page] HTML 瑙ｆ瀽澶辫触\n");
        mini_ele::lexbor_free_document(p->lex);
        delete p->cont;
        delete p;
        return nullptr;
    }

    /* 闃舵49锛氬厛寤哄瓙甯э紝鍐嶈窇鐖堕〉鑴氭湰銆傜埗椤佃剼鏈噷鐨?iframe.contentWindow 鎵嶆嬁寰楀埌涓滆タ锛?     * 瀛愰〉鑴氭湰鐢卞瓙 page_create_internal 鑷繁鎸夋枃妗ｉ『搴忚窇銆?*/
    if(p->lex)
    {
        g_active_page = p;
        load_iframes(p);
        g_active_page = p;
    }

    /* 闃舵3/4锛氬缓 JS 寮曟搸锛堣繍琛屾椂闅忛〉闈㈠父椹伙級锛岃窇鍐呰仈 <script>銆?     * DOM 鏀硅繃灏辨寜鏀瑰悗鐨?DOM 鏁存５閲嶅缓鈥斺€攍itehtml 鐨勯噸寤烘覆鏌撴爲鍏ュ彛鏄鏈夌殑銆?*/
    if(p->lex && !(opts && opts->disable_scripts))
    {
        /* 闃舵7/10锛氭妸婊氬姩浣嶇疆浠ュ洖璋冪殑褰㈠紡浜ょ粰 JS锛堟暣椤垫粴鍔?+ 鍏冪礌绾у鍣ㄦ粴鍔ㄩ兘璧拌繖閲岋級 */
        p->js_host.user            = p;
        p->js_host.scroll_y        = host_scroll_y;
        p->js_host.scroll_max      = host_scroll_max;
        p->js_host.set_scroll_y    = host_set_scroll_y;
        p->js_host.elem_scroll     = host_elem_scroll;
        p->js_host.set_elem_scroll = host_set_elem_scroll;
        p->js_host.elem_metric     = host_elem_metric;
        p->js_host.offset_parent   = host_offset_parent;
    p->js_host.hit_test        = host_hit_test;
    p->js_host.caret_at_x      = host_caret_at_x;
    p->js_host.computed_style  = host_computed_style;
        p->js_host.get_focus       = host_get_focus;
        p->js_host.set_focus       = host_set_focus;
        p->js_host.get_value       = host_get_value;
        p->js_host.set_value       = host_set_value;
        p->js_host.get_caret       = host_get_caret;
        p->js_host.set_caret       = host_set_caret;
        p->js_host.get_sel         = host_get_sel; /* 闃舵16 绗簩鐗囷細閫夊尯 */
        p->js_host.set_sel         = host_set_sel;
        p->js_host.storage_read    = host_storage_read;
        p->js_host.storage_write   = host_storage_write;
        p->js_host.storage_ident   = host_storage_ident;   /* 闃舵13 绗笁鐗囷細storage 浜嬩欢 */
        p->js_host.storage_stamp   = host_storage_stamp;
        p->js_host.page_url        = host_page_url;
    p->js_host.document_url    = host_document_url;   /* 闃舵29锛歭ocation.href 鐢ㄦ枃妗?URL */
    p->js_host.net_fetch       = host_net_fetch;   /* 闃舵13 绗簩鐗囷細fetch */
    p->js_host.net_free        = host_net_free;
        p->js_host.invalidate_node = host_invalidate_node; /* 闃舵14锛歝anvas 灞€閮ㄨ剰鍖?*/
        p->js_host.set_title       = host_set_title;       /* 闃舵15锛歞ocument.title 鈫?绐楀彛鏍囬 */
        p->js_host.request_navigation = host_request_navigation; /* 闃舵34锛氳法鏂囨。瀵艰埅 鈫?涓诲惊鐜?*/
        p->js_host.request_reload     = host_request_reload;
        p->js_host.request_history_go = host_request_history_go; /* 闃舵35锛氳法鏂囨。 back/forward */
        p->js_host.history_length     = host_history_length;
        p->js_host.request_new_tab    = host_request_new_tab;    /* 闃舵36锛歵arget=_blank 鏂版爣绛?*/
        /* 闃舵49锛歩frame 妗?*/
        p->js_host.frame_count       = host_frame_count;
        p->js_host.frame_id_at       = host_frame_id_at;
        p->js_host.frame_id_for_node = host_frame_id_for_node;
        p->js_host.frame_same_origin = host_frame_same_origin;
        p->js_host.frame_eval        = host_frame_eval;
        p->js_host.frame_post        = host_frame_post;
        p->js_host.parent_post       = host_parent_post;
    p->js_host.parent_set        = host_parent_set;
        p->js_host.self_id           = host_self_id;
        p->js_host.has_parent        = host_has_parent;
        p->js_host.allow_popups      = host_allow_popups;

        p->js = mini_ele::js_engine_create(p->lex, width, height, &p->js_host);
        if(p->cont) p->cont->js = p->js; /* 闃舵34锛?a> 鐐瑰嚮杞粰 JS 灞?*/
        if(p->js && !p->initial_hash.empty())
            mini_ele::js_engine_set_initial_hash(p->js, p->initial_hash.c_str());

        /* 闃舵11锛氬唴鑱旇剼鏈篃瑕佽寰楀埌甯冨眬锛堟祻瑙堝櫒閲屽竷灞€瀵?JS 鏄悓姝ュ彲瑙佺殑锛岃 clientHeight 绔嬪嵆鏈夊€硷級銆?         * 鏈澹冲師鏈槸"鑴氭湰鍏堣窇銆佹渶鍚庢墠 render"锛屼簬鏄剼鏈噷璇诲埌鐨勫嚑浣曞叏鏄?0鈥斺€斿嚑浣?API 涓€涓婄嚎灏变細
         * 琚繖涓『搴忕粖浣忋€傛墍浠ヨ剼鏈繖妫垫爲鍏?render 涓€娆★紱浠ｄ环鏄墦寮€鏂囦欢澶氫竴娆″竷灞€锛堜竴娆℃€э紝闈炴瘡甯э級銆?*/
        if(p->doc) p->doc->render((pixel_t) width, render_all);
        prune_dead_map(p);

        bool dirty = p->js ? mini_ele::js_run_document_scripts(p->js) : false;
        if(dirty)
        {
            document::ptr rebuilt =
                mini_ele::lexbor_build_document(p->lex, p->cont, litehtml::master_css, {}, &p->map,
                                                p->cont->base_dir);
            if(rebuilt)
            {
                p->doc = rebuilt;
                std::fprintf(stderr, "[page] JS 鏀硅繃 DOM锛屽凡鎸夋柊 DOM 閲嶅缓娓叉煋鏍慭n");
            } else
            {
                std::fprintf(stderr, "[page] JS 鏀硅繃 DOM 浣嗛噸寤哄け璐ワ紝淇濈暀鑴氭湰鎵ц鍓嶇殑娓叉煋鏍慭n");
            }
        }
        /* 鍒濆鑴氭湰鐨勮剰鏍囪鍦ㄨ繖閲屾秷璐规帀锛屽埆璁╃涓€娆￠紶鏍囩Щ鍔ㄧ櫧閲嶅缓涓€娆?*/
        /* 脚本里就 append 的 iframe（async_test().step 的常见写法）也要同步子帧；
         * 初始 load_iframes 发生在脚本之前，这里补一次。 */
        sync_iframes(p);
        mini_ele::js_take_dirty(p->js);
    }

    /* litehtml 蹇呴』 render() 涔嬪悗鎵嶈兘 draw()锛屽惁鍒欐墍鏈夌洅瀛愮殑鍧愭爣閮芥槸 0 */
    p->doc->render((pixel_t) width, render_all);
    snap_take(p); /* 闃舵8锛氱涓€娆￠噸寤鸿璺熻繖浠藉竷灞€姣?*/
    g_active_page = p;
    return p;
}

void page_destroy(page_t *p)
{
    page_destroy_internal(p);
}

static void page_destroy_internal(page *p)
{
    if(!p) return;
    const bool diag = getenv("WEBGLANCE_DIAG") != nullptr;
    if(diag) { std::fprintf(stderr, "[destroy] begin %p depth=%d\n", (void *) p, p->frame_depth); std::fflush(stderr); }
    if(g_active_page == p) g_active_page = nullptr;
    /* 闃舵49锛氬厛閿€姣佸瓙甯с€傚瓙 page 鐨?parent_page 鏄８鎸囬拡锛岀埗 page 杩樻椿鐫€鏃跺畠鎵嶆湁鏁堛€?*/
    destroy_frames(p);
    if(diag) { std::fprintf(stderr, "[destroy] frames done %p\n", (void *) p); std::fflush(stderr); }
    /* 椤哄簭瑕佺揣锛氬厛鏀?JS锛堢洃鍚櫒閲岀殑鍑芥暟瀵硅薄鎸囧悜 context锛夛紝鍐嶆斁鏂囨。涓?DOM */
    mini_ele::js_engine_destroy(p->js); /* 閲岄潰宸茬粡椤烘墜 canvas_forget_document锛堥樁娈?4锛?*/
    if(diag) { std::fprintf(stderr, "[destroy] js done %p\n", (void *) p); std::fflush(stderr); }
    /* JS 寤轰笉璧锋潵锛堥檷绾ц矾寰勶級鏃剁敾甯冧篃鍙兘瀛樺湪杩囷紝杩欓噷鍐嶄繚闄╀竴娆♀€斺€旀寜鏂囨。娓呮槸骞傜瓑鐨?*/
    mini_ele::canvas_forget_document(p->lex);
    p->doc.reset();
    mini_ele::lexbor_free_document(p->lex);
    if(diag) { std::fprintf(stderr, "[destroy] doc done %p\n", (void *) p); std::fflush(stderr); }
    delete p->cont;
    if(diag) { std::fprintf(stderr, "[destroy] cont done %p\n", (void *) p); std::fflush(stderr); }
    delete p;
}

void page_set_viewport(page_t *p, int width, int height)
{
    if(!p || !p->doc) return;
    if(width <= 0 || height <= 0) return;
    /* 椤甸潰瑙嗗彛 = 绐楀彛瀹㈡埛鍖?*鍑忓幓椤舵爮**锛氭祻瑙堝櫒閲?tab 鏍忎笉灞炰簬椤甸潰瑙嗗彛锛?     * 椤甸潰 100% 楂樺害涔熸墸鎺夊畠銆傞《鏍忛偅鍑犺浠嶇敱澶栧３鐢诲湪鏈€涓婇潰銆?*/
    int inset = p->top_inset;
    if(inset < 0) inset = 0;
    if(inset > height / 2) inset = 0; /* 鑿滃崟闈㈡澘灞曞紑鏃?main 鎶?inset 璁炬垚鏁村睆锛屽彧鐢ㄤ簬绂佹鎼繍 */
    int vh = height - inset;
    if(vh < 1) vh = 1;
    p->width  = width;
    p->height = height;
    p->cont->viewport_w = width;
    p->cont->viewport_h = vh;
    if(p->js) mini_ele::js_set_viewport(p->js, width, vh);
    /* 瑙嗗彛鍙樼煯鏃舵粴鍔ㄤ綅缃彲鑳借秺鐣岋紝鍏堝す浣忓啀甯冨眬 */
    int max_scroll = (int) p->doc->height() - vh;
    if(max_scroll < 0) max_scroll = 0;
    if(p->scroll_y > max_scroll) p->scroll_y = max_scroll;
    p->cont->scroll_y = p->scroll_y;
    p->doc->render((pixel_t) width, render_all);
    /* 閲嶆帓涔嬪悗鎵€鏈夊潗鏍囬兘鍙樹簡锛屾暣灞忚剰锛涘揩鐓т篃瑕侀噸鎷嶏紝鍚﹀垯涓嬩竴娆￠噸寤烘嬁鏃у嚑浣曞仛鍩虹嚎 */
    dirty_all(p, "瑙嗗彛鍙樺寲");
    snap_take(p);
    std::fprintf(stderr, "[page] 瑙嗗彛鍙樺寲 %dx%d锛屾寜鏂板搴﹂噸鎺掑悗鏂囨。楂樺害 = %d px\n", width, height,
                 (int) p->doc->height());
}

/* ------------------------------ 闃舵4锛氳緭鍏?------------------------------ */

/* 鎶?litehtml 鍛戒腑鐨勫厓绱犵炕鎴?Lexbor 鑺傜偣锛涙嬁涓嶅埌灏辫繑鍥?nullptr锛堢偣鍦ㄧ┖鐧藉锛?*/
static lxb_dom_node_t *hit_node(page *p, int x, int y, const litehtml::element *el)
{
    if(!p || !p->doc) return nullptr;

    /* 闃舵17 绗簩鐗囷細**鎸夊潗鏍囪嚜宸卞懡涓竴娆?*锛屼笉鍐嶅彧渚濊禆 `get_over_element()`銆?     * 鍚庤€呭彧鏈?鐪?hover"锛圡OTION锛夋墠浼氬埛鏂帮紱鑷姩鍖栭噷 `Warp` 鍑烘潵鐨勭偣鍑汇€佽剼鏈垰寤哄嚭鏉ョ殑鑺傜偣锛?     * 瀹冨彲鑳借繕鍋滃湪 `body` 涓娾€斺€旂棁鐘舵槸"鐐瑰湪鎸夐挳涓婏紝mousedown 鍗存姤 target=BODY"銆?     * 鐢ㄧ殑姝ｆ槸 litehtml 鑷繁鍦?on_mouse_over 閲岄偅濂楋細浠庢覆鏌撴爲鏍规寜鐐规壘鏈€娣卞厓绱犮€?     * 鍧愭爣鍙ｅ緞涓?on_lbutton_down 涓€鑷达紙绗竴涓?y 鏄枃妗ｅ潗鏍囷紝绗簩涓槸瑙嗗彛鍧愭爣锛夈€?*/
    std::shared_ptr<litehtml::element> by_point;
    if(std::shared_ptr<litehtml::render_item> root = p->doc->root_render())
    {
        by_point = root->get_element_by_point((pixel_t) x, (pixel_t) (y + p->scroll_y), (pixel_t) x,
                                              (pixel_t) y, nullptr);
    }

    const litehtml::element *pick = by_point ? by_point.get() : el;
    if(!pick) return nullptr;
    if(getenv("WEBGLANCE_DIAG"))
        fprintf(stderr, "[diag] HIT %s .%s id=%s @%d,%d box=%d,%d %dx%d\n", pick->get_tagName(),
                pick->get_attr("class"), pick->get_attr("id", ""), x, y,
                (int) pick->get_placement().x, (int) pick->get_placement().y,
                (int) pick->get_placement().width, (int) pick->get_placement().height);
    return mini_ele::lexbor_node_for_element(p->map, pick);
}

/* 闃舵17 绗竷鐗囷細`document.elementFromPoint(x, y)` 鐨勫涓诲疄鐜般€? * 鍙ｅ緞涓?hit_node 瀹屽叏涓€鑷达紙x 瑙嗗彛妯潗鏍囥€亂 瑙嗗彛绾靛潗鏍囷紝鍐呴儴鑷繁鍔犻〉闈㈡粴鍔級锛? * 鍖哄埆鍙湁涓€鐐癸細**娌℃湁 el 鍙互閫€**鈥斺€旂偣鍦ㄧ┖鐧藉灏变氦鍥?nullptr锛堟祻瑙堝櫒缁?null锛夈€?*/
static lxb_dom_node_t *host_hit_test(void *user, int x, int y)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc) return nullptr;
    std::shared_ptr<litehtml::render_item> root = p->doc->root_render();
    if(!root) return nullptr;
    std::shared_ptr<litehtml::element> at = root->get_element_by_point(
        (pixel_t) x, (pixel_t) (y + p->scroll_y), (pixel_t) x, (pixel_t) y, nullptr);
    if(!at) return nullptr;
    return mini_ele::lexbor_node_for_element(p->map, at.get());
}

/* 闃舵17 绗叓鐗囷細`caretPositionFromPoint` 鐨勬í鍧愭爣 鈫?瀛楄妭涓嬫爣銆? * 澶嶇敤鐐瑰嚮钀界偣閭ｅ锛坄edit_byte_at_x`锛屾寜姣忎釜鍓嶇紑瀹藉害鍙栨渶杩戣竟鐣岋級锛涗笉鏄紪杈戞缁?-1銆?*/
static int host_caret_at_x(void *user, lxb_dom_node_t *node, int x, int *byte_offset)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc || !node || !byte_offset) return -1;
    int b = edit_byte_at_x(p, node, x);
    if(b < 0) return -1;
    *byte_offset = b;
    return 0;
}

/* 闃舵17 绗崄鐗囷細`getComputedStyle` 鐨勫涓诲疄鐜般€? *
 * 鍙炕璇?litehtml `css_properties` 鐪熸湁鐨勫瓧娈碉紙display / position / 棰滆壊 / 瀛楀彿 / 琛岄珮 / 鐩掓ā鍨?/
 * 鍋忕Щ / 婧㈠嚭 / 鍙鎬?/ z-index / 鏂囨湰瀵归綈锛夈€傛病瀛樼殑瀛楁锛坒ont-family銆乫ont-weight銆乷pacity銆? * transform锛変竴寰嬭繑鍥?-1锛孞S 灞傜粰绌轰覆鈥斺€?*涓嶇紪鍊?*锛屽惁鍒欑粍浠跺簱鎷跨潃鍋囧€煎仛鍒嗘敮姣旀嬁涓嶅埌鏇寸碂銆? *
 * 闀垮害鍙ｅ緞锛氳兘鎷垮埌 render_item 鐨勭敤**甯冨眬鍚庣殑鍍忕礌**锛坵idth/height锛夛紝鍏朵綑鐢?css_length 鐨勫瓧绗︿覆
 * 锛堝彲鑳芥槸 `0` / `10px` / `50%`锛屼笌娴忚鍣?computed value 鍦ㄧ櫨鍒嗘瘮涓婄殑宸紓鍐欒繘 ROADMAP 杈圭晫锛夈€?*/
static const char *computed_display_text(int v)
{
    switch(v)
    {
    case display_none: return "none";
    case display_block: return "block";
    case display_inline: return "inline";
    case display_inline_block: return "inline-block";
    case display_inline_table: return "inline-table";
    case display_list_item: return "list-item";
    case display_table: return "table";
    case display_table_caption: return "table-caption";
    case display_table_cell: return "table-cell";
    case display_table_column: return "table-column";
    case display_table_column_group: return "table-column-group";
    case display_table_footer_group: return "table-footer-group";
    case display_table_header_group: return "table-header-group";
    case display_table_row: return "table-row";
    case display_table_row_group: return "table-row-group";
    case display_inline_text: return "inline";
    case display_flex: return "flex";
    case display_inline_flex: return "inline-flex";
    case display_grid: return "grid";
    case display_inline_grid: return "inline-grid";
    case display_contents: return "contents";
    default: return "inline";
    }
}

static const char *computed_position_text(int v)
{
    switch(v)
    {
    case element_position_relative: return "relative";
    case element_position_absolute: return "absolute";
    case element_position_fixed: return "fixed";
    default: return "static";
    }
}

static const char *computed_visibility_text(int v)
{
    switch(v)
    {
    case visibility_hidden: return "hidden";
    case visibility_collapse: return "collapse";
    default: return "visible";
    }
}

static const char *computed_overflow_text(int v)
{
    switch(v)
    {
    case overflow_hidden: return "hidden";
    case overflow_scroll: return "scroll";
    case overflow_auto: return "auto";
    case overflow_no_display: return "hidden";
    case overflow_no_content: return "hidden";
    default: return "visible";
    }
}

static const char *computed_align_text(int v)
{
    switch(v)
    {
    case text_align_right: return "right";
    case text_align_center: return "center";
    case text_align_justify: return "justify";
    default: return "left";
    }
}

static void computed_color_text(const web_color &c, char *buf, int cap)
{
    if(c.alpha >= 255)
        std::snprintf(buf, (size_t) cap, "rgb(%u, %u, %u)", (unsigned) c.red, (unsigned) c.green,
                      (unsigned) c.blue);
    else
        std::snprintf(buf, (size_t) cap, "rgba(%u, %u, %u, %.3g)", (unsigned) c.red, (unsigned) c.green,
                      (unsigned) c.blue, (double) c.alpha / 255.0);
}

/* 闀垮害 鈫?computed 鏂囨湰銆俵itehtml 鐨?`to_string()` 缁欑殑鏄?"200.000000(px)" 杩欑璋冭瘯鏍煎紡锛? * 娴忚鍣ㄥ彛寰勬槸 `200px`锛屾墍浠ヨ嚜宸辨寜 `val()/units()` 鎷硷紙% 缁?`50%`锛岄瀹氫箟鍊肩粰 `auto`锛夈€?*/
static void computed_length_text(const css_length &len, char *buf, int cap)
{
    if(len.is_predefined())
    {
        std::snprintf(buf, (size_t) cap, "auto");
        return;
    }
    const float v = len.val();
    const char *u = "";
    switch(len.units())
    {
    case css_units_percentage: u = "%"; break;
    case css_units_in: u = "in"; break;
    case css_units_cm: u = "cm"; break;
    case css_units_mm: u = "mm"; break;
    case css_units_em: u = "em"; break;
    case css_units_ex: u = "ex"; break;
    case css_units_pt: u = "pt"; break;
    case css_units_pc: u = "pc"; break;
    case css_units_vw: u = "vw"; break;
    case css_units_vh: u = "vh"; break;
    case css_units_vmin: u = "vmin"; break;
    case css_units_vmax: u = "vmax"; break;
    case css_units_rem: u = "rem"; break;
    case css_units_ch: u = "ch"; break;
    default: u = "px"; break;
    }
    if(len.units() == css_units_percentage)
        std::snprintf(buf, (size_t) cap, "%.4g%%", (double) v);
    else
        std::snprintf(buf, (size_t) cap, "%.4g%s", (double) v, u);
}

static bool compat_transform_translate(const std::string &transform, float base_w, float base_h, float &dx, float &dy)
{
    std::string lower = transform;
    for(char &c : lower) c = (char) std::tolower((unsigned char) c);
    bool any = false;
    auto parse_one = [&](const char *name, bool x_axis, bool y_axis, bool three_d) {
        std::string key = std::string(name) + "(";
        size_t at = lower.find(key);
        if(at == std::string::npos) return;
        const char *p = transform.c_str() + at + key.size();
        while(*p == ' ') ++p;
        char *end = nullptr;
        float a = std::strtof(p, &end);
        if(end == p) return;
        auto unit_value = [&](float v, char *&q, float base) {
            while(*q == ' ') ++q;
            if(*q == '%') { ++q; return v / 100.0f * base; }
            if(*q == 'p' && *(q + 1) == 'x') { q += 2; return v; }
            return v;
        };
        float vx = unit_value(a, end, base_w);
        if(three_d)
        {
            dx += vx;
            any = true;
            while(*end == ' ') ++end;
            if(*end == ',')
            {
                ++end;
                float b = std::strtof(end, &end);
                float vy = unit_value(b, end, base_h);
                dy += vy;
            }
        } else if(x_axis)
        {
            dx += vx;
            any = true;
        } else if(y_axis)
        {
            dy += unit_value(a, end, base_h);
            any = true;
        } else
        {
            dx += vx;
            any = true;
            while(*end == ' ') ++end;
            if(*end == ',')
            {
                ++end;
                float b = std::strtof(end, &end);
                float vy = unit_value(b, end, base_h);
                dy += vy;
            }
        }
    };
    parse_one("translate3d", false, false, true);
    parse_one("translatex", true, false, false);
    parse_one("translatey", false, true, false);
    parse_one("translate", false, false, false);
    return any;
}

static int host_computed_style(void *user, lxb_dom_node_t *node, const char *prop, char *buf, int cap)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc || !node || !prop || !buf || cap < 2) return -1;
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, node);
    if(!el) return -1;

    const litehtml::css_properties &css = el->css();
    std::string                     name = prop;

    auto put = [&](const char *s) {
        int n = (int) std::strlen(s);
        if(n >= cap) n = cap - 1;
        std::memcpy(buf, s, (size_t) n);
        buf[n] = '\0';
        return n;
    };
    auto put_len = [&](const css_length &len) {
        computed_length_text(len, buf, cap);
        return (int) std::strlen(buf);
    };

    if(name == "display") return put(computed_display_text(css.get_display()));
    if(name == "position") return put(computed_position_text(css.get_position()));
    if(name == "visibility") return put(computed_visibility_text(css.get_visibility()));
    if(name == "overflow" || name == "overflow-x" || name == "overflow-y")
        return put(computed_overflow_text(css.get_overflow()));
    if(name == "text-align") return put(computed_align_text(css.get_text_align()));
    if(name == "z-index")
    {
        std::snprintf(buf, (size_t) cap, "%d", css.get_z_index());
        return (int) std::strlen(buf);
    }
    if(name == "color")
    {
        computed_color_text(css.get_color(), buf, cap);
        return (int) std::strlen(buf);
    }
    if(name == "background-color")
    {
        computed_color_text(css.get_bg().m_color, buf, cap);
        return (int) std::strlen(buf);
    }
    if(name == "filter") return put(css.get_filter().c_str());
    if(name == "color-scheme") return put(css.get_color_scheme().c_str());
    if(name == "box-shadow") return put(css.get_box_shadow().c_str());
    if(name == "outline") return put(css.get_outline().c_str());
    if(name == "outline-offset") return put(css.get_outline_offset().c_str());
    if(name == "object-fit") return put(css.get_object_fit().c_str());
    if(name == "object-position") return put(css.get_object_position().c_str());
    if(name == "text-shadow") return put(css.get_text_shadow().c_str());
    if(name == "table-layout") return put(css.is_table_layout_fixed() ? "fixed" : "auto");
    if(name == "letter-spacing")
    {
        pixel_t ls = css.get_letter_spacing();
        if(ls.value() == 0.0f) return put("normal");
        std::snprintf(buf, (size_t) cap, "%gpx", ls.value());
        return (int) std::strlen(buf);
    }
    if(name == "font-size")
    {
        std::snprintf(buf, (size_t) cap, "%dpx", (int) css.get_font_size());
        return (int) std::strlen(buf);
    }
    if(name == "line-height")
    {
        pixel_t lh = css.line_height().computed_value;
        if(lh.value() <= 0.0f) return put("normal");
        std::snprintf(buf, (size_t) cap, "%dpx", (int) lh);
        return (int) std::strlen(buf);
    }
    if(name == "width" || name == "height")
    {
        std::shared_ptr<litehtml::render_item> ri = el->get_render_item();
        int                                    v  = 0;
        if(ri) v = (int) (name == "width" ? ri->width() : ri->height());
        if(v <= 0)
        {
            if(name == "width") return put_len(css.get_width());
            return put_len(css.get_height());
        }
        std::snprintf(buf, (size_t) cap, "%dpx", v);
        return (int) std::strlen(buf);
    }
    if(name == "margin-top") return put_len(css.get_margins().top);
    if(name == "margin-right") return put_len(css.get_margins().right);
    if(name == "margin-bottom") return put_len(css.get_margins().bottom);
    if(name == "margin-left") return put_len(css.get_margins().left);
    if(name == "padding-top") return put_len(css.get_padding().top);
    if(name == "padding-right") return put_len(css.get_padding().right);
    if(name == "padding-bottom") return put_len(css.get_padding().bottom);
    if(name == "padding-left") return put_len(css.get_padding().left);
    if(name == "border-top-width") return put_len(css.get_borders().top.width);
    if(name == "border-right-width") return put_len(css.get_borders().right.width);
    if(name == "border-bottom-width") return put_len(css.get_borders().bottom.width);
    if(name == "border-left-width") return put_len(css.get_borders().left.width);
    if(name == "top") return put_len(css.get_offsets().top);
    if(name == "right") return put_len(css.get_offsets().right);
    if(name == "bottom") return put_len(css.get_offsets().bottom);
    if(name == "left") return put_len(css.get_offsets().left);
    /* opacity 鐜板湪鍙備笌缁樺埗锛泃ransform 浠嶅彧鏀寔 translate 瀛愰泦锛宑omputed 鍏堜繚鎸?none銆?*/
    if(name == "opacity")
    {
        std::snprintf(buf, (size_t) cap, "%g", css.get_opacity());
        return (int) std::strlen(buf);
    }
    if(name == "transform")
    {
        const std::string &tr = css.get_transform();
        if(tr.empty() || tr == "none") return put("none");
        litehtml::position box = el->get_placement();
        float dx = 0.0f, dy = 0.0f;
        if(compat_transform_translate(tr, (float) box.width, (float) box.height, dx, dy))
        {
            std::snprintf(buf, (size_t) cap, "matrix(1, 0, 0, 1, %.4g, %.4g)", (double) dx, (double) dy);
            return (int) std::strlen(buf);
        }
        return put("none");
    }

    return -1;
}

/* 闃舵10锛氭暣妫甸噸寤轰細鎹㈡帀鍏ㄩ儴鍏冪礌锛屽鍣ㄦ粴鍔ㄤ綅缃繀椤绘寜**鑺傜偣**鎼繃鍘汇€? * 涓轰粈涔堥渶瑕佽繖涓€姝ワ細litehtml 鐨?restore_scroll_views 鍙椿鍦ㄥ畠鑷繁鐨?rebuild_render_tree 閲岋紝
 * 鎴戜滑璧扮殑鏄?Lexbor DOM 鈫?鏂板缓涓€妫?document"锛岄偅鏉¤矾涓嶆惉婊氬姩浣嶇疆銆傜棁鐘跺緢鍏蜂綋锛? * 椤甸潰鍦?scroll 鐩戝惉鍣ㄩ噷鏀逛竴涓瓧锛堚啋 瑙﹀彂閲嶅缓锛夛紝瀹瑰櫒绔嬪埢璺冲洖椤堕儴锛屾粴鍔ㄦ潯绛変簬"涓€纰板氨鍥炲脊"銆? * 鑺傜偣鎸囬拡鍦ㄤ袱娆￠噸寤轰箣闂翠笉鍙橈紙DOM 甯搁┗锛夛紝鎵€浠ヨ妭鐐瑰氨鏄挜鍖欍€?*/
static void scroll_state_save(page *p)
{
    if(!p) return;
    p->scroll_state.clear();
    for(auto &kv : p->map)
    {
        if(!kv.first) continue;
        std::shared_ptr<render_item> ri = kv.first->get_render_item();
        if(!ri) continue;
        int top  = (int) ri->get_scroll_top();
        int left = (int) ri->get_scroll_left();
        if(top == 0 && left == 0) continue; /* 鍥炲埌 0 鐨勫鍣ㄤ笉鐢ㄦ惉锛屾柊鏍戞湰鏉ュ氨鍦?0 */
        page_scroll_state s;
        s.node = kv.second;
        s.top  = top;
        s.left = left;
        p->scroll_state.push_back(s);
    }
}

/* 閲嶅缓 + render 涔嬪悗鎶婁綅缃惉鍥炴柊鏍戙€傚繀椤荤瓑 render 璺戝畬鈥斺€攕croll_view 鏄湪甯冨眬閲屾墠寤哄嚭鏉ョ殑銆? * 杩欓噷浠?0 寮€濮嬫粴鍒扮洰鏍囧€硷紙鏂版爲鐨?scroll_view 鍒濆€间竴瀹氭槸 0锛夛紝澶瑰彇浠嶇劧鐢?litehtml 璐熻矗銆?*/
static void scroll_state_restore(page *p)
{
    if(!p || p->scroll_state.empty()) return;
    for(const page_scroll_state &s : p->scroll_state)
    {
        litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, s.node);
        if(!el) continue;
        if(s.top) el->v_scroll((pixel_t) s.top);
        if(s.left) el->h_scroll((pixel_t) s.left);
    }
    p->scroll_state.clear();
}

/* 浜嬩欢鍥炶皟鍙兘鏀逛簡 DOM锛坱extContent / style / 灞炴€э級銆俵itehtml 鐨勬爲鐪嬩笉鍒拌繖浜涙敼鍔紝
 * 鍙兘鏁存５閲嶅缓鈥斺€斿拰闃舵3 鑴氭湰鎵ц鍚庣殑澶勭悊涓€鑷淬€傝繑鍥?1 琛ㄧず閲嶅缓杩囥€?*/
static int rebuild_if_dirty(page *p)
{
    if(!p || !p->js) return 0;
    if(!mini_ele::js_take_dirty(p->js)) return 0;

    /* 闃舵8锛?*涓嶈鍦ㄨ繖閲岄噸鎷嶅揩鐓?*銆侸S 宸茬粡鏀瑰畬 DOM 鎵嶈蛋鍒拌繖閲岋紝姝ゅ埢鎷嶄笅鏉ョ殑
     * 鎸囩汗鍜岄噸寤哄悗鐨勬寚绾归兘鏄?鏂?鐨勶紝姣斿嚭鏉ユ案杩滄槸 0锛堢涓€鐗堝氨鏄繖涔堟妸鑷繁缁曡繘鍘荤殑锛?     * 鐐瑰嚮鍚?backtround 鏄庢槑鍙樹簡锛岃剰鍖哄嵈绠楁垚"娌″彉鍖?锛夈€?     * 蹇収鍙湪涓婁竴娆?render 涔嬪悗鎷嶁€斺€旈偅鏃跺畠鎵嶄唬琛?灞忓箷涓婄幇鍦ㄧ敾鐫€鐨勯偅涓牱瀛?锛?     * 涔熸鏄噸寤哄悗瑕佹嬁鏉ュ姣旂殑鏃х姸鎬併€?*/

    /* 闃舵10锛氬厛鎶婃棫鏍戦噷鍚勫鍣ㄧ殑婊氬姩浣嶇疆璁颁笅鏉ワ紙涓嬮潰杩欒浼氭妸 p->map 鎹㈡垚鏂版爲鐨勶級 */
    scroll_state_save(p);

    document::ptr rebuilt =
        mini_ele::lexbor_build_document(p->lex, p->cont, litehtml::master_css, {}, &p->map,
                                        p->cont->base_dir);
    if(!rebuilt)
    {
        std::fprintf(stderr, "[page] 浜嬩欢鏀逛簡 DOM 浣嗛噸寤哄け璐ワ紝淇濈暀鏃ф覆鏌撴爲\n");
        return 0;
    }

    p->doc       = rebuilt;
    p->over_node = nullptr; /* 鏃х殑 litehtml 鍏冪礌鍏ㄩ儴浣滃簾锛屾偓鍋滅姸鎬佽閲嶆柊鍒ゅ畾锛?                             * down_node 鏄?Lexbor 鑺傜偣銆侀噸寤哄悗渚濇棫鏈夋晥锛屼繚鐣欏畠鎵嶈兘鍒ゅ畾 click */

    /* 闃舵17 绗崄涓冪墖锛?*涓嶅啀娓呯┖鍖呰瀵硅薄缂撳瓨**銆俁eact 鎶?fiber 鎸囬拡浠?`__reactFiber$鈥
     * 涔嬬被鐨勫睘鎬х洿鎺ユ寕鍦?DOM 鍖呰瀵硅薄涓婏紱姣忔閲嶅缓閮芥崲鏂板寘瑁呭璞★紝鐐瑰嚮鏃?React 鎵句笉鍒?     * 鐩爣 fiber锛屼簨浠跺氨闈欓粯涓嶈Е鍙戯紙Vue 涓嶅彈褰卞搷锛屽洜涓哄畠涓嶄緷璧栧寘瑁呭璞¤韩浠斤級銆?     * Lexbor 鍒犻櫎鑺傜偣鍙槸浠庣埗閾炬憳涓嬫潵锛岃妭鐐瑰唴瀛橀殢鏂囨。鐢熷懡鍛ㄦ湡鍥炴敹锛屽洜姝や繚鐣欐槧灏勬槸瀹夊叏鐨勩€?*/

    /* 椤哄簭寰堝叧閿細**鍏?render 鍐嶅す婊氬姩**銆傚垰寤哄嚭鏉ョ殑 document 楂樺害杩樻槸 0锛?     * 濡傛灉鍏堝す鍙栵紝max_scroll 浼氱畻鎴?0锛屾妸 JS 鍒氳鐨?scrollTop 鎵撳洖 0锛堥樁娈? 瀹炴祴韪╁埌锛夈€?     * 婊氬姩涓嶅奖鍝嶅竷灞€锛屾墍浠?render 涔嬪悗鍐嶅す涓嶇敤閲嶆柊鎺掍竴娆°€?*/
    p->doc->render((pixel_t) p->width);
    prune_dead_map(p);
    scroll_state_restore(p);
    /* 闃舵50锛欴OM 閲嶅缓鍚庡悓姝ュ瓙甯ф爲鈥斺€旀柊澧?鍒犻櫎 iframe銆佹敼 src/srcdoc/sandbox
     * 閮藉湪杩欓噷钀藉湴锛涘瓙甯х粨鏋勪笉鍙備笌鐖堕〉甯冨眬锛屾墍浠ユ斁鍦?render 涔嬪悗鍗冲彲銆?*/
    sync_iframes(p);

    int max_scroll = (int) p->doc->height() - p->height;
    if(max_scroll < 0) max_scroll = 0;
    if(p->scroll_y > max_scroll) p->scroll_y = max_scroll;
    p->cont->scroll_y = p->scroll_y;

    /* 閲嶅缓鎶婃偓鍋滅姸鎬佹竻鎺変簡銆傛寚閽堟病鍔ㄣ€佹病鏈夋柊鐨?motion锛屽氨寰楁寜鏈€鍚庝綅缃噸鏂板垽涓€娆★紝
     * 鍚﹀垯 :hover 涓庢墜鍨嬪厜鏍囧湪"瀹氭椂鍣ㄦ敼 DOM"鐨勯〉闈笂浼氫竴鐩存槸姝荤殑 */
    if(p->has_mouse)
    {
        p->doc->on_mouse_over((pixel_t) p->last_mx, (pixel_t) (p->last_my + p->scroll_y), (pixel_t) p->last_mx,
                              (pixel_t) p->last_my, [p](const position &box) { dirty_doc_box(p, box); });
        p->over_node = hit_node(p, p->last_mx, p->last_my, p->doc->get_over_element().get());
    }

    /* 鏁存５閲嶅缓 = 鎵€鏈夊厓绱犲潗鏍囬兘鍙兘鍙橈紝浣?*鐢婚潰涓婄湡鐨勫彉浜嗙殑鍦版柟**閫氬父鍙湁鍑犱釜鐩掑瓙銆?     * 闃舵8锛氭寜蹇収 diff 鍙爣閭ｅ潡鑴忓尯锛涙病鍙樺寲灏辫繛閲嶇粯閮界渷鎺夛紙杩斿洖 0锛夈€?*/
    int need = dirty_from_diff(p);
    snap_take(p); /* 鏂板竷灞€鎴愪负涓嬩竴娆℃瘮杈冪殑鍩虹嚎 */

    /* 闃舵15 绗簩鐗囷細婊氬姩涔嬪悗鍙堝彂鐢熶簡 DOM 鍙樺寲 鈥斺€?blit 鐨勫墠鎻愭病浜嗐€?     * 鍘熸潵鐨勫儚绱犳槸"婊氬姩涔嬪墠鐨勭敾闈?锛岄噷闈㈡病鏈夎繖娆″彉鍖栵紱鑰?dirty_from_diff 鏍囧嚭鐨勭洅瀛?     * 鍥犱负 dirty_full 宸茬粡绔嬭捣鏉ヨ涓㈡帀浜嗭紙鑰佹暣灞忚矾寰勪笉闇€瑕佸畠浠紝鐜板湪闇€瑕侊級銆?     * 杩欓噷鐩存帴閫€鍥炴暣灞忛噸缁橈紝鍒嬁"鎼儚绱?+ 琛ユ潯"鍘昏祵閭ｅ嚑鍗佷釜鍍忕礌閿欎綅銆?*/
    if(need && p->dirty_scroll)
    {
        p->dirty_scroll = 0;
        p->dirty_full   = 1;
    }
    return need;
}

/* ------------------------------ 闃舵10锛氬厓绱犵骇婊氬姩锛坥verflow 瀹瑰櫒锛?------------------------------ */

/* 涓€涓鍣ㄦ粴瀹屼箣鍚庤鍋氫笁浠朵簨锛氬彧鑴忓畠鑷繁鐨勭洅瀛愩€侀€氱煡 JS銆佽 JS 鏀圭殑 DOM 鐢熸晥銆? * 涓轰粈涔堣剰鐩掑瓙鐢?get_placement()锛氬鍣ㄨ嚜宸辩殑浣嶇疆涓嶄細鍥犱负"鑷繁鍐呴儴婊氬姩"鑰屽彉
 * 锛堝彉鐨勬槸瀹冮噷闈㈢殑瀛愬厓绱狅紝缁樺埗鏃舵寜 scroll_view 鐨勫亸绉昏鍓悗閲嶇敾锛夈€? * 涓轰粈涔?scroll 浜嬩欢涓嶅啋娉★細娴忚鍣ㄩ噷鍏冪礌鐨?scroll 涓嶄細鍐掑埌 document锛屽啋浜嗕細璁? * "鐩戝惉 document scroll"鐨勪唬鐮佷互涓烘暣椤靛湪婊氾紙瑙?R34锛夈€?*/
static void after_elem_scroll(page *p, const std::shared_ptr<element> &el, lxb_dom_node_t *node)
{
    if(!p || !el) return;

    position box = el->get_placement(); /* 鏂囨。鍧愭爣 */
    int x0 = (int) box.x, y0 = (int) box.y - p->scroll_y;
    int x1 = x0 + (int) box.width, y1 = y0 + (int) box.height;
    /* 杈圭紭鐣?2 px锛屼笌 R31 鍚屽彛寰勶紙瀹瑰櫒杈圭晫涓婂悓鏍锋湁鎶楅敮榻挎孩鍑猴級 */
    x0 -= 2;
    y0 -= 2;
    x1 += 2;
    y1 += 2;

    long area = (long) (x1 - x0) * (long) (y1 - y0);
    if(area > (long) p->width * (long) p->height * 6L / 10L)
    {
        dirty_all(p, "瀹瑰櫒婊氬姩锛堣寖鍥磋繃澶э級");
    } else
    {
        dirty_union_view(p, x0, y0, x1, y1);
    }

    ++p->scroll_count;
    if(p->scroll_count <= 3 || (p->scroll_count % 64) == 0)
    {
        std::fprintf(stderr, "[page] 瀹瑰櫒婊氬姩 #%d锛氳剰鍖?%d,%d %dx%d\n", p->scroll_count, x0, y0, x1 - x0,
                     y1 - y0);
    }

    /* 蹇収閲嶆媿锛氬鍣ㄩ噷鐨勫瓙鍏冪礌浣嶇疆宸茬粡鍙樹簡锛屼絾**鐢婚潰椹笂灏变細琚繖鍧楄剰鍖鸿ˉ涓?*锛?     * 鎵€浠ユ鍒荤殑鏍戝氨鏄?鍗冲皢鐢诲嚭鏉ョ殑鏍峰瓙"銆備笉閲嶆媿鐨勮瘽锛屼笅涓€娆★紙姣斿鐩戝惉鍣ㄦ敼鏂囧瓧瑙﹀彂鐨勶級
     * 閲嶅缓浼氭嬁婊氬姩鍓嶇殑鏃у潗鏍囧仛鍩虹嚎锛宒iff 浼氭姤"20 涓洅瀛愬叏鍔ㄤ簡"閫€鎴愭暣灞忛噸缁橈紙闃舵10 瀹炴祴锛夈€?*/
    snap_take(p);

    if(p->js && node && p->scroll_depth < 2)
    {
        p->scroll_depth++;
        mini_ele::js_dispatch_scroll(p->js, node);
        p->scroll_depth--;
        rebuild_if_dirty(p);
    }
}

/* JS 璇诲厓绱犳粴鍔ㄤ綅缃細0 = 绾靛悜锛涗笉鏄粴鍔ㄥ鍣?/ 鎵句笉鍒板厓绱犻兘杩斿洖 -1锛圝S 灞傛寜 0 浜ゅ洖锛夈€? * 娉ㄦ剰鍒敤 element::v_scroll(0) 褰撹鎺ュ彛鈥斺€斿畠鏄?婊氬灏?鐨勫姩浣滐紝涓嶆槸"婊氬埌鍝簡"鐨勭姸鎬侊紝
 * 浼?0 姘歌繙杩斿洖 0銆傜湡瀹炲亸绉诲湪 render_item 涓婏紙scroll_view::get_top / get_left锛夈€?*/
static int host_elem_scroll(void *user, lxb_dom_node_t *node, int horizontal)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc || !node) return -1;
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, node);
    if(!el) return -1;
    std::shared_ptr<render_item> ri = el->get_render_item();
    if(!ri) return -1;
    return horizontal ? (int) ri->get_scroll_left() : (int) ri->get_scroll_top();
}

/* JS 鍐欏厓绱犳粴鍔ㄤ綅缃細缁濆鍊?鈫?澧為噺浜ょ粰 v_scroll/h_scroll锛堝す鍙栧湪 litehtml 鐨?scroll_view 閲岋級锛? * 鐪熺殑鍔ㄤ簡鎵嶆爣鑴?+ 娲惧彂 scroll锛堝拰娴忚鍣ㄤ竴鑷达細璁惧埌鍚屼竴涓€间笉鍙戜簨浠讹級銆?*/
static void host_set_elem_scroll(void *user, lxb_dom_node_t *node, int horizontal, int value)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc || !node) return;
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, node);
    if(!el) return;

    int cur = host_elem_scroll(user, node, horizontal);
    if(cur < 0) cur = 0;
    int delta = value - cur;
    if(delta == 0) return;

    int moved = horizontal ? (int) el->h_scroll((pixel_t) delta) : (int) el->v_scroll((pixel_t) delta);
    if(moved == 0)
    {
        /* 鍒拌竟鐣岋紝鎴栬€呰繖涓厓绱犲帇鏍逛笉鏄?overflow 瀹瑰櫒銆傚拰娴忚鍣ㄤ竴鏍烽潤榛樺す鍙栵紝
         * 浣嗗ご鍑犳鎵撲竴鍙ワ紝鍏嶅緱 JS 浣滆€呬互涓?璁句簡娌″弽搴?鏄?bug */
        if(p->elem_scroll_warn < 3)
        {
            std::fprintf(stderr,
                         "[page] scroll%s 鍐欎笉鍔細鐩爣 %d锛屽綋鍓?%d锛堝厓绱犱笉鏄?overflow:auto/scroll 瀹瑰櫒锛屾垨宸插埌杈圭晫锛塡n",
                         horizontal ? "Left" : "Top", value, cur);
            ++p->elem_scroll_warn;
        }
        return;
    }
    after_elem_scroll(p, el->shared_from_this(), node);
}

/* 闃舵11锛氫竴涓鍣ㄧ殑**鏈€澶ф粴鍔ㄤ綅缃?*锛堝唴瀹瑰昂瀵?- 瑙嗗彛灏哄锛夈€? * litehtml 鐨?scroll_view 鏈?get_max_v_scroll/h_scroll锛屼絾 m_scroll_view 鏄?protected銆? * render_item 娌℃妸瀹冮湶鍑烘潵锛圧1 涓嶈兘鏀瑰簱婧愮爜锛夈€傚彲 v_scroll/h_scroll **鑷甫澶瑰彇骞惰繑鍥炲疄闄? * 绉诲姩閲?*锛屼簬鏄?婊氬埌鏋佽繙鍐嶆粴鍥炴潵"灏辫兘鎷垮埌绮剧‘涓婄晫锛氫袱娆¤皟鐢ㄤ弗鏍间簰閫嗭紙m_top 绮剧‘鍥炲埌鍘熷€硷級锛? * 鏈熼棿涓嶈Е鍙戦噸缁樸€佷笉鍙戜簨浠躲€佷笉鎷嶅揩鐓с€備笉鏄粴鍔ㄥ鍣ㄦ椂 v_scroll 鎭掕繑鍥?0锛屼笂鐣屽氨鏄?0銆?*/
static int scroll_max_of(render_item &ri, int horizontal)
{
    int     cur   = horizontal ? (int) ri.get_scroll_left() : (int) ri.get_scroll_top();
    pixel_t far   = (pixel_t) (1 << 24);
    int     moved = horizontal ? (int) ri.h_scroll(far) : (int) ri.v_scroll(far);
    if(moved != 0) horizontal ? ri.h_scroll((pixel_t) (-moved)) : ri.v_scroll((pixel_t) (-moved));
    return cur + moved;
}

/* offsetParent锛氭渶杩戠殑瀹氫綅绁栧厛锛坧osition != static锛夛紝鎴?body / table-cell銆? * fixed 鍏冪礌鍜?body/html 鑷繁娌℃湁 offsetParent銆?*/
static litehtml::element *offset_parent_of(litehtml::element *el)
{
    if(!el) return nullptr;
    if(el->css().get_position() == litehtml::element_position_fixed) return nullptr;
    if(el->is_root() || el->tag() == litehtml::_body_) return nullptr;
    for(litehtml::element::ptr p = el->parent(); p; p = p->parent())
    {
        if(p->is_root()) return nullptr;
        if(p->css().get_position() != litehtml::element_position_static) return p.get();
        if(p->tag() == litehtml::_body_ || p->tag() == litehtml::_td_ || p->tag() == litehtml::_th_ ||
           p->tag() == litehtml::_table_)
            return p.get();
    }
    return nullptr;
}

/* 闃舵11锛氬厓绱犲嚑浣曘€俢lient/offset 鐩存帴鍙栧竷灞€鐩掑瓙锛坙itehtml 鐨?m_pos 灏辨槸瀹冭嚜宸辩殑婊氬姩瑙嗗彛锛? * 鎵€浠?scrollHeight = clientHeight + 鏈€澶ф粴鍔?涓?v_scroll 鐨勫す鍙栧彛寰?*鑷唇**锛氭粴鍒板簳鏃? * scrollTop + clientHeight 涓€瀹氱瓑浜?scrollHeight锛夈€俹ffsetLeft/Top 鐩稿 offsetParent 鐨? * 澶栬竟妗嗭紙娴忚鍣ㄥ彛寰勶級锛実etBoundingClientRect 鍙﹁蛋鏂囨。鍧愭爣锛坖s_metric_doc_*锛夈€? * 宸茬煡杩戜技锛歰verflow:hidden / visible 鐨勫厓绱犳病鏈?scroll_view锛宻crollHeight 鍙兘浜ゅ洖鐩掑瓙楂樺害
 * 锛堟祻瑙堝櫒閭ｈ竟浼氱粰鍑哄唴瀹归珮搴︼紝鏈伐绋嬫病鏈?鍐呭灏哄"鐨勫叕寮€鎺ュ彛锛夈€?*/
static int host_elem_metric(void *user, lxb_dom_node_t *node, int which)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc || !node) return -1;
    /* React/Ant 鐨?portal 瀛愭爲鏄垰 append 杩涙潵鐨勶細姝ゅ埢 litehtml 杩樺仠鍦ㄤ笂涓€甯х殑鏍戯紝
     * getBoundingClientRect 浼氳鎴愬叏 0銆傛祻瑙堝櫒鏄悓姝ュ竷灞€锛岃繖閲屼篃鍏堟妸鑴忔爲閲嶅缓鎺夈€?*/
    rebuild_if_dirty(p);
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, node);
    if(!el) return -1;
    std::shared_ptr<render_item> ri = el->get_render_item();
    if(!ri) return -1;

    const int cw = (int) ri->pos().width;
    const int ch = (int) ri->pos().height;
    /* litehtml 鐨?pos() 鏄?content-box锛涙祻瑙堝櫒 getBoundingClientRect()/offsetWidth 鏄?border-box锛?     * clientWidth 鏄?padding-box銆備箣鍓嶄笁鑰呴兘鐩存帴浜?content-box锛屽甫 padding 鐨勫崱鐗?杈撳叆妗?     * 浣嶇疆浼氬亸銆侀珮搴︿細灏戜竴鎴紝缁勪欢搴撴嵁姝ょ畻寮瑰眰浣嶇疆灏变細閿欎綅銆?*/
    const margins &pad = ri->get_paddings();
    const margins &bor = ri->get_borders();
    const position placement = ri->get_placement();
    const int border_left = (int) placement.x - (int) pad.left - (int) bor.left;
    const int border_top  = (int) placement.y - (int) pad.top - (int) bor.top;
    const int border_w    = cw + (int) pad.width() + (int) bor.width();
    const int border_h    = ch + (int) pad.height() + (int) bor.height();
    const int padding_w   = cw + (int) pad.width();
    const int padding_h   = ch + (int) pad.height();
    /* canvas 鍏冪礌锛歭itehtml 涓嶆妸瀹冨綋鏇挎崲鍏冪礌鎺掞紝甯冨眬鐩掔粡甯告槸 0x0锛堥〉闈㈢殑 canvas
     * 鍙堟槸鑴氭湰 append 鐨勶紝娌℃湁 width/height 灞炴€э級锛屼簬鏄?canvas.clientWidth /
     * clientHeight 璇绘垚 0銆傛祻瑙堝櫒閲岃繖涓€姝ヤ竴瀹氶潪 0锛圕anvas 榛樿 300x150銆佹樉寮?     * width/height 鐩存帴鐢熸晥锛夛紝鑰?3D 绀轰緥鐢?clientWidth/clientHeight 绠?aspect锛?     * 璇诲埌 0 灏变細鎶婃姇褰辩煩闃电畻鎴?NaN銆佹暣甯т粈涔堥兘涓嶇敾銆傝繖閲岄€€鍥炵敾甯冧綅鍥惧昂瀵搞€?*/
    int client_w_fb = padding_w, client_h_fb = padding_h;
    if((padding_w <= 0 || padding_h <= 0))
    {
        /* 娴忚鍣ㄩ噷 canvas 鐨?clientWidth 鏉ヨ嚜 CSS 灏哄锛坅quarium 鏄?width/height:100%锛夛紝
         * 涔熷氨鏄埗瀹瑰櫒鐨?padding-box銆俵itehtml 涓嶇粰 canvas 鎺掔洅锛屼簬鏄厛鐪嬬埗鐩掞紝鏈€鍚庢墠閫€鍥炰綅鍥惧昂瀵搞€?*/
        int parent_w = 0, parent_h = 0;
        if(litehtml::element *par = el->parent().get())
        {
            if(std::shared_ptr<render_item> pri = par->get_render_item())
            {
                const position &pb = pri->get_placement();
                if((int) pb.width > 0 && (int) pb.height > 0)
                {
                    parent_w = (int) pb.width;
                    parent_h = (int) pb.height;
                }
            }
        }
        if(mini_ele::canvas_entry *ce = mini_ele::canvas_for(node))
        {
            if(padding_w <= 0) client_w_fb = parent_w > 0 ? parent_w : mini_ele::canvas_width(ce);
            if(padding_h <= 0) client_h_fb = parent_h > 0 ? parent_h : mini_ele::canvas_height(ce);
        }
        else
        {
            if(padding_w <= 0 && parent_w > 0) client_w_fb = parent_w;
            if(padding_h <= 0 && parent_h > 0) client_h_fb = parent_h;
        }
    }

    /* offsetLeft/Top 鏄浉瀵?offsetParent 鐨勫竷灞€浣嶇疆锛屼笉鏄枃妗ｅ潗鏍囷紝涔熶笉鍚?transform 鐨勮瑙変綅绉汇€?     * 缁勪欢搴撲細鐢?`selected.offsetLeft` 绠楁粦鍧?娓告爣浣嶇Щ锛涗箣鍓嶇洿鎺ョ粰鏂囨。 x锛岃缃潰鏉挎粦鍔ㄥ悗
     * 鎷垮埌鐨勮繕鏄睆骞曞潗鏍囷紙Element Plus 鐨?segmented 鍥犳鎶婃粦鍧?translate 鍒拌鍙ｅ锛夈€?*/
    int offset_left = border_left - (int) ri->transform_dx();
    int offset_top  = border_top - (int) ri->transform_dy();
    if(litehtml::element *op = offset_parent_of(el))
    {
        if(std::shared_ptr<render_item> pri = op->get_render_item())
        {
            const position parent_pos = pri->get_placement();
            const margins &op_pad     = pri->get_paddings();
            const margins &op_bor     = pri->get_borders();
            offset_left -= (int) parent_pos.x - (int) op_pad.left - (int) op_bor.left;
            offset_top -= (int) parent_pos.y - (int) op_pad.top - (int) op_bor.top;
        }
    }

    switch(which)
    {
    case mini_ele::js_metric_client_width: return client_w_fb;
    case mini_ele::js_metric_client_height: return client_h_fb;
    case mini_ele::js_metric_offset_width:  return border_w;
    case mini_ele::js_metric_scroll_width:  return padding_w + scroll_max_of(*ri, 1);
    case mini_ele::js_metric_offset_height: return border_h;
    case mini_ele::js_metric_scroll_height: return padding_h + scroll_max_of(*ri, 0);
    case mini_ele::js_metric_offset_left: return offset_left;
    case mini_ele::js_metric_offset_top:  return offset_top;
    case mini_ele::js_metric_doc_left:    return border_left;
    case mini_ele::js_metric_doc_top:     return border_top;
    }
    return -1;
}

/* offsetParent 鐨?DOM 鑺傜偣鐗堟湰锛岀粰 JS 灞傜殑 `element.offsetParent` 鐢ㄣ€?*/
static lxb_dom_node_t *host_offset_parent(void *user, lxb_dom_node_t *node)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc || !node) return nullptr;
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, node);
    if(!el) return nullptr;
    litehtml::element *op = offset_parent_of(el);
    if(!op) return nullptr;
    return mini_ele::lexbor_node_for_element(p->map, op);
}

/* 闃舵14锛歝anvas 鐢诲畬涓€涓?鈫?鍙妸杩欎釜鍏冪礌鐨勭洅瀛愭爣鑴忋€? * 杩欓噷**涓嶅缓鏍戙€佷笉缃?dirty**锛氱敾甯冩瘡甯ч兘鍦ㄥ彉锛岄噸寤烘覆鏌撴爲浼氭妸 60fps 鍙樻垚涓綅鏁般€? * 鐩掑瓙鍙栧竷灞€缁欏嚭鐨勬枃妗ｅ潗鏍囷紙pos()锛夛紝鍑忔粴鍔ㄥ亸绉绘崲鎴愯鍙ｅ潗鏍囷紱
 * 鐢诲竷杩樻病鏈?render_item锛堟瘮濡?CSS 閲?display:none锛夋椂浠€涔堥兘涓嶅仛鈥斺€斿弽姝ｄ篃鐪嬩笉瑙併€?*/
static void host_invalidate_node(void *user, lxb_dom_node_t *node)
{
    page *p = static_cast<page *>(user);
    if(!p || !p->doc || !node) return;

    p->canvas_pending = 1;

    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, node);
    if(!el) return;
    std::shared_ptr<render_item> ri = el->get_render_item();
    if(!ri) return;

    const position &box = ri->get_placement(); /* 鏂囨。鍧愭爣锛沺os() 瀵?canvas 涓嶅彲闈狅紝瑙?draw_canvases */
    if((float) box.width <= 0.0f || (float) box.height <= 0.0f)
    {
        /* 甯冨眬娌＄粰 canvas 鐩掑瓙锛堝昂瀵告槸鑴氭湰閲屽悗璁剧殑锛夋椂锛岀敤鐢诲竷鍍忕礌灏哄褰撳睆骞曠洅锛?         * 鍜?draw_canvases 鐨勫厹搴曚繚鎸佷竴鑷达紱鍚﹀垯杩欓噷鐩存帴杩斿洖锛岃剰鍖烘案杩滄爣涓嶄笂锛?         * 鍔ㄧ敾甯х収鐢诲嵈娌′汉閲嶇粯锛岀獥鍙ｅ氨鍋滃湪涓€寮犻粦鍥句笂銆?*/
        mini_ele::canvas_entry *ce = mini_ele::canvas_for(node);
        int                     cw = ce ? ce->w : 0, ch = ce ? ce->h : 0;
        if(cw <= 0 || ch <= 0) return;
        /* 浣嶇疆浠嶇劧鐢ㄥ厓绱犺嚜宸辩殑鏀剧疆鐐癸紙瀹藉害涓?0 鏃?x/y 鏄湁鏁堢殑琛屽唴浣嶇疆锛夛紝
         * 灏哄鐢ㄧ敾甯冨浐鏈夊昂瀵糕€斺€斿拰 draw_canvases 鐨?attr_size 鍒嗘敮淇濇寔涓€鑷淬€?*/
        int bx = (int) box.x;
        int by = (int) box.y - p->scroll_y;
        dirty_union_view(p, bx, by, bx + cw, by + ch);
        return;
    }

    int x0 = (int) box.x;
    int y0 = (int) box.y - p->scroll_y;
    dirty_union_view(p, x0, y0, x0 + (int) box.width, y0 + (int) box.height);
}

/* 闃舵15锛歚document.title = "鈥?` 鐨勮惤鐐广€? * 鍙妸鏂囧瓧瀛樿繘 page::title锛?*杩欓噷涓嶇 SDL**锛圧2锛氶〉闈㈠眰涓嶈璇嗙獥鍙ｏ級銆? * 涓诲惊鐜瘡甯ф嬁 page_title() 璺?涓婃璁捐繃鐨勬爣棰?姣斾竴娆★紝鍙樹簡鎵嶈皟 SDL_SetWindowTitle鈥斺€? * 姣?鏀逛竴娆″氨鍥炶皟涓€娆?SDL"鐪佷簨锛屼篃椤烘墜瑕嗙洊浜?鑴氭湰鍒氳窇瀹屾爣棰樺氨瀹氫笅鏉?鐨勮浇鍏ヨ矾寰勩€? * 鎴柇鏃惰鍒版渶鍚庝竴涓畬鏁?UTF-8 瀛楃锛堜笉鑳芥妸涓枃瀛楄妭鍔堜袱鍗婏紝绐楀彛鏍囬浼氬彉涔辩爜锛夈€?*/
static void host_set_title(void *user, const char *text)
{
    page *p = static_cast<page *>(user);
    if(!p) return;
    if(!text) text = "";

    size_t len = strlen(text);
    size_t cap = sizeof p->title - 1;
    if(len > cap)
    {
        len = cap;
        /* 寰€鍥為€€鍒板瓧绗﹁捣鐐癸細杩炵画瀛楄妭 10xxxxxx 涓嶇畻璧风偣 */
        while(len > 0 && (text[len] & 0xC0) == 0x80) len--;
    }
    memcpy(p->title, text, len);
    p->title[len] = '\0';
}

/* 闃舵35锛歠ile:/// URL 鈫?Windows 璺緞锛涜法鏂囨。瀵艰埅鍜屾枃妗ｇ骇鍥為€€鍏辩敤銆? * query/hash 涓嶅睘浜庢枃浠跺悕锛屼涪鎺夛紱%xx 杩樺師锛? 杞?\ 缁熶竴銆?*/
int page_url_to_path(const char *url, char *out, int cap)
{
    if(!url || !out || cap <= 0) return 0;
    std::string u(url);
    if(u.rfind("file:///", 0) != 0) return 0;

    std::string path = u.substr(8);
    size_t      cut  = path.find_first_of("?#");
    if(cut != std::string::npos) path.resize(cut);

    std::string dec;
    dec.reserve(path.size());
    for(size_t i = 0; i < path.size(); ++i)
    {
        if(path[i] == '%' && i + 2 < path.size() && isxdigit((unsigned char) path[i + 1]) &&
           isxdigit((unsigned char) path[i + 2]))
        {
            auto hex = [](char c) -> int {
                if(c >= '0' && c <= '9') return c - '0';
                if(c >= 'a' && c <= 'f') return c - 'a' + 10;
                if(c >= 'A' && c <= 'F') return c - 'A' + 10;
                return 0;
            };
            dec.push_back((char) ((hex(path[i + 1]) << 4) | hex(path[i + 2])));
            i += 2;
        }
        else
        {
            dec.push_back(path[i] == '/' ? '\\' : path[i]);
        }
    }
    if(dec.empty()) return 0;
    snprintf(out, (size_t) cap, "%s", dec.c_str());
    return 1;
}

int page_get_href(page_t *p, char *out, int cap)
{
    if(!p || !p->js) return 0;
    return js_engine_get_href(p->js, out, cap);
}

/* 闃舵34锛欽S 璺ㄦ枃妗ｅ鑸?鈫?鍙鎰忓浘锛屼笉閿€姣侀〉闈€?*/
static int host_request_navigation(void *user, const char *url, int replace)
{
    page *p = static_cast<page *>(user);
    if(!p || !url) return 0;
    std::string u(url);
    const bool http_url = u.compare(0, 7, "http://") == 0 || u.compare(0, 8, "https://") == 0;
    if(!http_url && u.rfind("file:///", 0) != 0) return 0;

    if(http_url)
    {
        /* 闃舵37锛欻TTP 鏂囨。娌℃湁鈥滄湰鍦拌矾寰勨€濊繖閬撳伐搴忥紝URL 鏈韩灏辨槸杞藉叆鐩爣銆?*/
        p->pending_nav         = u;
        p->pending_nav_url     = u;
        p->pending_nav_replace = replace ? 1 : 0;
        return 1;
    }

    char pathbuf[2048];
    if(!page_url_to_path(u.c_str(), pathbuf, (int) sizeof pathbuf)) return 0;
    std::string path(pathbuf);

    p->pending_nav         = path;
    p->pending_nav_url     = u;
    p->pending_nav_replace = replace ? 1 : 0;
    return 1;
}

static int host_request_reload(void *user)
{
    page *p = static_cast<page *>(user);
    if(!p) return 0;
    char href[2048];
    if(js_engine_get_href(p->js, href, (int) sizeof href)) p->pending_reload_url = href;
    else p->pending_reload_url.clear();
    p->pending_reload = 1;
    return 1;
}

/* 闃舵35锛歨istory 鏍堣蛋鍒版湰椤佃竟鐣?鈫?璁颁竴绗?delta锛屼富寰幆鎸夋爣绛剧殑鏂囨。鏍堥噸寤恒€?*/
static int host_request_history_go(void *user, int delta)
{
    page *p = static_cast<page *>(user);
    if(!p || delta == 0) return 0;
    p->pending_history       = 1;
    p->pending_history_delta = delta;
    return 1;
}

static int host_history_length(void *user)
{
    page *p = static_cast<page *>(user);
    return p ? p->doc_history_len : 0;
}

/* 闃舵36/37锛歚<a target="_blank">` 鎺ュ彈鏈湴鏂囦欢鍜?http(s)銆傝繖閲屽彧璁?URL锛? * 鎻掓爣绛?杞藉叆鐢变富寰幆鍋氾紱鏂囦欢璺緞瑙ｇ爜涔熷湪涓诲惊鐜紝閬垮厤椤甸潰灞傜淮鎶や袱濂楀垎鏀€?*/
static int host_request_new_tab(void *user, const char *url)
{
    page *p = static_cast<page *>(user);
    if(!p || !url || !url[0]) return 0;
    std::string u(url);
    const bool http_url = u.compare(0, 7, "http://") == 0 || u.compare(0, 8, "https://") == 0;
    if(!http_url)
    {
        if(u.rfind("file:///", 0) != 0) return 0;
        char pathbuf[2048];
        if(!page_url_to_path(u.c_str(), pathbuf, (int) sizeof pathbuf)) return 0;
    }
    p->pending_new_tab_url = u;
    p->pending_new_tab     = 1;
    return 1;
}

int page_take_history(page_t *p, int *delta)
{
    if(!p || !p->pending_history) return 0;
    if(delta) *delta = p->pending_history_delta;
    p->pending_history       = 0;
    p->pending_history_delta = 0;
    return 1;
}

void page_set_doc_history_len(page_t *p, int len)
{
    if(p) p->doc_history_len = len < 0 ? 0 : len;
}

int page_take_navigation(page_t *p, char *out, int cap, int *replace, char *url_out, int url_cap)
{
    if(!p || p->pending_nav.empty()) return 0;
    if(out && cap > 0) snprintf(out, (size_t) cap, "%s", p->pending_nav.c_str());
    if(url_out && url_cap > 0) snprintf(url_out, (size_t) url_cap, "%s", p->pending_nav_url.c_str());
    if(replace) *replace = p->pending_nav_replace;
    p->pending_nav.clear();
    p->pending_nav_url.clear();
    p->pending_nav_replace = 0;
    return 1;
}

int page_take_reload(page_t *p, char *url_out, int url_cap)
{
    if(!p || !p->pending_reload) return 0;
    if(url_out && url_cap > 0) snprintf(url_out, (size_t) url_cap, "%s", p->pending_reload_url.c_str());
    p->pending_reload     = 0;
    p->pending_reload_url.clear();
    return 1;
}

int page_take_new_tab(page_t *p, char *url_out, int url_cap)
{
    if(!p || !p->pending_new_tab) return 0;
    if(url_out && url_cap > 0) snprintf(url_out, (size_t) url_cap, "%s", p->pending_new_tab_url.c_str());
    p->pending_new_tab = 0;
    p->pending_new_tab_url.clear();
    return 1;
}

int page_mouse_move(page_t *p, int x, int y)
{
    if(!p || !p->doc) return 0;

    int             lx = 0, ly = 0;
    embedded_frame *f = frame_at(p, x, y, &lx, &ly);
    if(f && f->child)
    {
        p->last_mx   = x;
        p->last_my   = y;
        p->has_mouse = 1;
        if(p->hover_frame && p->hover_frame != f)
        {
            if(p->hover_frame->child) page_mouse_leave(p->hover_frame->child);
            dirty_frame(p, p->hover_frame);
        }
        p->hover_frame = f;
        if(p->over_node != f->node)
        {
            if(p->js && p->over_node) mini_ele::js_dispatch(p->js, p->over_node, "mouseout", x, y, 0);
            if(p->js) mini_ele::js_dispatch(p->js, f->node, "mouseover", x, y, 0);
            p->over_node = f->node;
        }
        page_mouse_move(f->child, lx, ly);
        dirty_frame(p, f);
        return 1;
    }
    if(p->hover_frame)
    {
        if(p->hover_frame->child) page_mouse_leave(p->hover_frame->child);
        dirty_frame(p, p->hover_frame);
        p->hover_frame = nullptr;
    }

    p->last_mx   = x;
    p->last_my   = y;
    p->has_mouse = 1;

    /* litehtml 鐨勫潗鏍囨槸鏂囨。鍧愭爣锛屽懡涓祴璇曡鍏堟妸婊氬姩鍋忕Щ鍔犲洖鏉?*/
    bool need = p->doc->on_mouse_over((pixel_t) x, (pixel_t) (y + p->scroll_y), (pixel_t) x, (pixel_t) y,
                                      [p](const position &box) { dirty_doc_box(p, box); });

    lxb_dom_node_t *node = hit_node(p, x, y, p->doc->get_over_element().get());
    if(node != p->over_node)
    {
        if(p->js)
        {
            if(p->over_node) mini_ele::js_dispatch(p->js, p->over_node, "mouseout", x, y, 0);
            if(node) mini_ele::js_dispatch(p->js, node, "mouseover", x, y, 0);
        }
        p->over_node = node;
        need         = true;
    }

    /* 闃舵68锛氳ˉ涓婇€氱敤 mousemove銆傛鍓嶅彧娲惧彂 mouseover/out锛岄〉闈㈤噷鐨勬嫋鎷?     * 锛坈anvas 鏃嬭浆銆佽嚜瀹氫箟婊戝潡锛夋敹涓嶅埌绉诲姩銆傚啋娉＄敱 js_dispatch 澶勭悊銆?*/
    if(p->js && node) mini_ele::js_dispatch(p->js, node, "mousemove", x, y, 0);

    if(rebuild_if_dirty(p)) need = true;
    return need ? 1 : 0;
}

int page_mouse_leave(page_t *p)
{
    if(!p || !p->doc) return 0;
    bool need = false;
    if(p->hover_frame && p->hover_frame->child)
    {
        need = page_mouse_leave(p->hover_frame->child) != 0;
        dirty_frame(p, p->hover_frame);
        p->hover_frame = nullptr;
    }
    need |= p->doc->on_mouse_leave([p](const position &box) { dirty_doc_box(p, box); });
    p->has_mouse = 0;
    if(p->over_node)
    {
        if(p->js) mini_ele::js_dispatch(p->js, p->over_node, "mouseout", 0, 0, 0);
        p->over_node = nullptr;
        need         = true;
    }
    if(rebuild_if_dirty(p)) need = true;
    return need ? 1 : 0;
}

/* 闃舵17 绗崄浜岀墖锛氳繖涓や釜杈呭姪瀹氫箟鍦ㄧ紪杈戝潡锛堟洿鍚庨潰锛夛紝鍙屽嚮閫夎瑕佸厛澹版槑銆?*/
static size_t line_start_of(const std::string &s, size_t caret);
static size_t line_end_of(const std::string &s, size_t caret);
static std::string input_value(lxb_dom_node_t *n);
static int         caret_clamp(int caret, size_t len);

int page_mouse_down(page_t *p, int x, int y, int button)
{
    if(!p || !p->doc) return 0;

    /* 闃舵50锛氬厛鐪嬫槸涓嶆槸鐐瑰湪瀛愬抚婊氬姩鏉′笂銆傚懡涓氨鐢辩埗椤垫帴绠℃嫋鍔紝涓嶆妸浜嬩欢
     * 鎶曠粰瀛愰〉锛堝瓙椤垫牴鏈笉鐭ラ亾杩欐潯 overlay 婊氬姩鏉＄殑瀛樺湪锛夈€?*/
    int local_sy = 0;
    embedded_frame *sb = frame_scrollbar_at(p, x, y, &local_sy);
    if(sb && sb->child && button == 0)
    {
        frame_box b;
        int ty = 0, th = 0;
        if(frame_box_for(p, sb, b))
        {
            frame_scrollbar_geom(p, sb, b, &ty, &th);
            if(local_sy >= ty && local_sy < ty + th)
                p->scroll_grab = local_sy - ty;
            else
            {
                p->scroll_grab = th / 2;
                frame_scrollbar_drag_to(p, sb, local_sy, p->scroll_grab);
            }
        }
        p->scroll_frame = sb;
        p->down_frame   = nullptr;
        return 1;
    }

    int             lx = 0, ly = 0;
    embedded_frame *f = frame_at(p, x, y, &lx, &ly);
    if(f && f->child)
    {
        p->active_frame = f;
        p->down_frame   = f;
        p->hover_frame  = f;
        if(p->edit_node) page_focus_set(p, nullptr);
        page_mouse_down(f->child, lx, ly, button);
        dirty_frame(p, f);
        return 1;
    }
    p->down_frame   = nullptr;
    p->active_frame = nullptr;

    bool need = p->doc->on_lbutton_down((pixel_t) x, (pixel_t) (y + p->scroll_y), (pixel_t) x, (pixel_t) y,
                                        [p](const position &box) { dirty_doc_box(p, box); });

    lxb_dom_node_t *node = hit_node(p, x, y, p->doc->get_over_element().get());
    p->down_node         = node;
    p->over_node         = node;

    if(p->js && node) mini_ele::js_dispatch(p->js, node, "mousedown", x, y, button);

    /* 闃舵16 绗簩鐗囷細娴忚鍣?鐐硅繘杈撳叆妗?鏄袱鏉￠粯璁ゅ姩浣溾€斺€旇仛鐒?+ 鎸夌偣鍑荤殑 x 瀹氬厜鏍囥€?     * 椤哄簭寰堥噸瑕侊細鍏堣仛鐒︼紙閲岄潰浼氳蛋 edit_begin锛屾妸鍏夋爣鏀惧埌鏈熬锛夛紝鍐嶆寜 x 瑕嗙洊鎺夛紝
     * 鍚﹀垯鐐硅繘涓€涓凡鏈夊唴瀹圭殑妗嗕細姘歌繙钀藉埌鏈熬锛堥樁娈?6 绗竴鐗囧氨鏄偅涓幇鍦猴級銆?     * 鐐瑰埌杈撳叆妗嗕互澶栧垯澶辩劍锛堟祻瑙堝櫒鍦?mousedown 闃舵灏?blur锛屼笉绛?mouseup锛夈€?*/
    lxb_dom_node_t *input = input_ancestor(node);
    if(input)
    {
        if(p->focus_node != input && page_focus_set(p, input)) need = true;
        int b = edit_byte_at_x(p, input, x);
        if(b >= 0 && (p->edit_caret != b || p->edit_sel_anchor >= 0))
        {
            p->edit_caret      = b;
            p->edit_sel_anchor = -1;
            dirty_edit_box(p);
            need = true;
        }
    } else if(p->edit_node)
    {
        if(page_focus_set(p, nullptr)) need = true;
    }

    if(rebuild_if_dirty(p)) need = true;
    return (need || node) ? 1 : 0;
}

/* 闃舵17 绗崄浜岀墖锛氬弻鍑婚€夎瘝 / 涓夊嚮閫夎銆傚彧鏈夌紪杈戞閲屾湁鎰忎箟锛涘叾浠栧湴鏂逛繚鎸佹櫘閫氱偣鍑汇€?*/
int page_mouse_down_clicks(page_t *p, int x, int y, int button, int clicks)
{
    if(!p || !p->doc) return 0;
    {
        int local_sy = 0;
        if(frame_scrollbar_at(p, x, y, &local_sy)) return page_mouse_down(p, x, y, button);
    }
    int             lx = 0, ly = 0;
    embedded_frame *f = frame_at(p, x, y, &lx, &ly);
    if(f && f->child)
    {
        p->active_frame = f;
        p->down_frame   = f;
        p->hover_frame  = f;
        if(p->edit_node) page_focus_set(p, nullptr);
        page_mouse_down_clicks(f->child, lx, ly, button, clicks);
        dirty_frame(p, f);
        return 1;
    }
    int need = page_mouse_down(p, x, y, button);
    if(!need || !p || !p->edit_node || p->edit_node != p->focus_node || button != 1 || clicks < 2) return need;

    std::string val = input_value(p->edit_node);
    size_t      caret = (size_t) caret_clamp(p->edit_caret, val.size());
    size_t      lo = caret, hi = caret;

    if(clicks >= 3)
    {
        lo = line_start_of(val, caret);
        hi = line_end_of(val, caret);
    } else
    {
        auto word = [](unsigned char c) {
            return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                   c == '_' || c >= 0x80;
        };
        if(caret > 0 && (caret == val.size() || !word((unsigned char) val[caret])) &&
           word((unsigned char) val[caret - 1]))
            caret--;
        while(lo > 0 && word((unsigned char) val[lo - 1])) lo--;
        while(hi < val.size() && word((unsigned char) val[hi])) hi++;
    }

    if(lo != hi)
    {
        p->edit_sel_anchor = (int) lo;
        p->edit_caret      = (int) hi;
        dirty_edit_box(p);
        p->edit_changed = 0;
        return 1;
    }
    return need;
}

int page_mouse_up(page_t *p, int x, int y, int button)
{
    if(!p || !p->doc) return 0;

    if(p->scroll_frame)
    {
        embedded_frame *f = p->scroll_frame;
        p->scroll_frame = nullptr;
        p->scroll_grab  = 0;
        dirty_frame(p, f);
        return 1;
    }

    if(p->down_frame && p->down_frame->child)
    {
        frame_box b;
        if(frame_box_for(p, p->down_frame, b))
        {
            page_mouse_up(p->down_frame->child, x - b.x, y - (b.y - p->scroll_y), button);
            dirty_frame(p, p->down_frame);
        }
        p->down_frame = nullptr;
        return 1;
    }
    p->down_frame = nullptr;

    bool need = p->doc->on_lbutton_up((pixel_t) x, (pixel_t) (y + p->scroll_y), (pixel_t) x, (pixel_t) y,
                                      [p](const position &box) { dirty_doc_box(p, box); });

    lxb_dom_node_t *node = hit_node(p, x, y, p->doc->get_over_element().get());
    if(p->js && node) mini_ele::js_dispatch(p->js, node, "mouseup", x, y, button);

    /* 鎸変笅涓庢姮璧疯惤鍦ㄥ悓涓€涓妭鐐逛笂鎵嶇畻 click锛堝拰娴忚鍣ㄤ竴鑷达紱鎷栧嚭鍘诲啀鏉炬墜涓嶇畻锛夈€?     * 闃舵16 绗簩鐗囪ˉ涓€鏉★細鐐硅繘 `<input>` 鏃舵寜涓?鎶捣鍙兘鍒嗗埆鍛戒腑"鍏冪礌"涓?瀹冨唴閮ㄧ殑鏂囨湰鑺傜偣"锛?     * 鑺傜偣鎸囬拡涓嶅悓浣嗕粛鏄悓涓€涓緭鍏ユ 鈥斺€?鐪熷疄娴忚鍣ㄦ寜"鏈€杩戠殑鍏叡绁栧厛"鍒ゅ畾锛岃繖閲屾瘮鍒?input 绁栧厛銆?*/
    bool same = (node && node == p->down_node);
    if(!same && node && p->down_node)
    {
        lxb_dom_node_t *a = input_ancestor(node);
        lxb_dom_node_t *b = input_ancestor(p->down_node);
        if(a && a == b) same = true;
    }
    if(getenv("WEBGLANCE_DIAG"))
        fprintf(stderr, "[diag] LUP %d,%d node=%p down=%p same=%d\n", x, y, (void *) node,
                (void *) p->down_node, (int) same);
    if(p->js && node && same)
    {
        mini_ele::js_dispatch(p->js, node, "click", x, y, button);
    }
    p->down_node = nullptr;

    if(rebuild_if_dirty(p)) need = true;
    return (need || node) ? 1 : 0;
}

int page_scroll(page_t *p, int delta_y)
{
    if(!p || !p->doc) return 0;

    int max_scroll = (int) p->doc->height() - p->height;
    if(max_scroll < 0) max_scroll = 0;

    int next = p->scroll_y + delta_y;
    if(next < 0) next = 0;
    if(next > max_scroll) next = max_scroll;
    if(next == p->scroll_y) return 0;

    p->scroll_y       = next;
    p->cont->scroll_y = next;
    /* 婊氬姩鍚庡師鏉ユ偓鍋滅殑鍏冪礌鍙兘宸茬粡涓嶅湪榧犳爣涓嬶紝浜ょ粰涓嬩竴娆?mouse_move 閲嶆柊鍒ゅ畾 */
    p->over_node = nullptr;
    /* 鏁村睆鍐呭閮藉钩绉讳簡锛岃剰鍖哄彧鑳界粰鍏ㄥ睆锛涗絾鏍囨垚"鍙惉"鈥斺€?     * 涓嬩竴甯?page_render_dirty 浼氬厛鎶婂儚绱犳寜浣嶇Щ鎼竴娆★紝鍐嶈ˉ闇插嚭鏉ョ殑閭ｄ竴鏉?*/
    dirty_all_scroll(p);

    /* 闃舵7锛氶€氱煡 JS锛坰croll 浜嬩欢鍦?document 涓婃槸鍐掓场缁堢偣锛屾墍浠?document.addEventListener("scroll")
     * 鑳芥敹鍒帮級銆傚洖璋冮噷鍙兘鏀?DOM锛屼篃鍙兘鍐嶆敼 scrollTop鈥斺€旀繁搴︽尅涓€灞傞槻浜掔浉瑙﹀彂 */
    if(p->js && p->lex && p->scroll_depth < 2)
    {
        p->scroll_depth++;
        mini_ele::js_dispatch_simple(p->js, mini_ele::lexbor_document_node(p->lex), "scroll");
        p->scroll_depth--;
        rebuild_if_dirty(p);
    }
    return 1;
}

int page_scroll_y(page_t *p)
{
    return p ? p->scroll_y : 0;
}

/* 闃舵15锛氭妸婊氬姩浣嶇疆璁炬垚缁濆鍊硷紙閲嶈浇/鍒囬〉鍚庢仮澶嶄綅缃敤锛夈€? * 璧?page_scroll 鐨勫閲忔帴鍙ｏ紝澶瑰彇銆佹爣鑴忋€佺粰 JS 娲惧彂 scroll 鍏ㄥ湪閭ｄ竴澶勶紝涓嶉噸澶嶅疄鐜扮浜屽銆?*/
void page_scroll_to(page_t *p, int y)
{
    if(!p || !p->doc) return;
    if(y < 0) y = 0;
    page_scroll(p, y - p->scroll_y); /* 宸茬粡鍦ㄧ洰鏍囦綅缃椂瀹冭嚜宸辫繑鍥?0锛屼笉鐧芥爣鑴?*/
}

/* 闃舵7锛氭粴杞€傚厛鎶?wheel 浜嬩欢鎶曠粰 JS锛堢洰鏍?= 褰撳墠鎮仠鍏冪礌锛屾病鏈夊氨鎶曠粰 document锛夛紝
 * 鍥炶皟閲?preventDefault 浜嗗氨涓嶆粴鈥斺€斿拰娴忚鍣ㄤ竴鑷淬€? * 鐩爣涓轰粈涔堢敤 over_node锛氭粴杞嚜甯﹀潗鏍囷紝浣?杩欎釜鍧愭爣涓嬫槸鍝釜鍏冪礌"瑕侀潬 litehtml 鍛戒腑涓€娆★紱
 * 娌℃湁 motion 鐨勬粴杞紙鑷姩鍖栬剼鏈級娌℃湁 over_node锛屾鏃堕€€鍖栨垚婊?document锛堜笉鍋氬懡涓祴璇曪紝
 * 鍏嶅緱鎶婃偓鍋滅姸鎬佹悶鑴忥紝R24 鐨勫彧璇荤簿绁烇級銆?*/
int page_wheel(page_t *p, int x, int y, int delta_y)
{
    if(!p || !p->doc || delta_y == 0) return 0;

    int             lx = 0, ly = 0;
    embedded_frame *f = frame_at(p, x, y, &lx, &ly);
    if(f && f->child)
    {
        page_wheel(f->child, lx, ly, delta_y);
        dirty_frame(p, f);
        return 1;
    }

    int need = 0;
    bool prevented = false;

    if(p->js && p->lex)
    {
        lxb_dom_node_t *target = p->over_node;
        if(!target) target = mini_ele::lexbor_document_node(p->lex);
        mini_ele::js_dispatch_wheel(p->js, target, x, y, delta_y, &prevented);
        if(rebuild_if_dirty(p)) need = 1;
    }

    if(prevented) return need;

    /* 闃舵9/10锛氬厛闂?litehtml鈥斺€旀寚閽堜笅鏈夋病鏈?鑳藉悆鎺夎繖娆℃粴鍔?鐨?overflow 瀹瑰櫒銆?     * 鍛戒腑瑙勫垯鍜?litehtml 鐨?document::on_scroll() 涓€瀛椾笉宸細浠庢寚閽堢偣鍑哄彂鎵炬渶鍐呭眰
     * is_v_scrollable(dy) 鐨勭洅瀛愩€?*杩欓噷娌＄敤 on_scroll() 鐨勫師鍥?*锛氬畠鍙洖琚粴鐩掑瓙鐨?     * placement锛屼笉鍥炲厓绱狅紱闃舵10 瑕佺粰 JS 娲惧彂 scroll 浜嬩欢锛屽繀椤绘嬁鍒板厓绱犳湰韬?     * 锛堟墠鑳藉弽鏌ヨ妭鐐癸級銆傛墍浠ヨ嚜宸辫皟涓€娆″懡涓祴璇?+ v_scroll锛岃涓轰笌 on_scroll 绛変环銆?*/
    {
        std::shared_ptr<render_item> root = p->doc->root_render();
        element::ptr                  hit_el;
        if(root)
        {
            hit_el = root->get_element_by_point(
                (pixel_t) x, (pixel_t) (y + p->scroll_y), (pixel_t) x, (pixel_t) y,
                [delta_y](const std::shared_ptr<render_item> &ri) -> bool {
                    return ri->is_v_scrollable((pixel_t) delta_y);
                });
        }
        if(hit_el)
        {
            pixel_t moved = hit_el->v_scroll((pixel_t) delta_y);
            if(moved != 0_px)
            {
                /* 婊氬姩鍚庡鍣ㄩ噷鐨勫唴瀹规暣浣撲綅绉伙紝鎮仠鍏冪礌瑕侀噸鍒わ紙涓庢暣椤垫粴鍔ㄥ悓涓€鏉¤鐭╋級 */
                p->over_node = nullptr;
                lxb_dom_node_t *node = mini_ele::lexbor_node_for_element(p->map, hit_el.get());
                after_elem_scroll(p, hit_el, node);
                return 1;
            }
        }
    }

    if(page_scroll(p, delta_y)) need = 1;
    return need;
}

/* ---------------- 闃舵12 绗笁鐗囷細鍗曡杈撳叆妗嗭紙鍊?/ 鍏夋爣 / 缂栬緫锛?----------------
 * litehtml **娌℃湁浠讳綍琛ㄥ崟鍏冪礌绫?*锛坉eps 涓?input/textarea/select 鐩稿叧鐨?.cpp 涓€涓兘娌℃湁锛夛紝
 * `<input>` 鍦ㄥ畠鐪奸噷灏辨槸涓櫘閫氬潡鐩掋€傛墍浠ヨ繖閲岀殑鍙栬垗鏄細
 *   路 value 鍙瓨鍦?DOM 鐨勯偅涓枃鏈瓙鑺傜偣閲?鈥斺€?鎺掔増銆佹崲琛屻€佽鍓叏浜ょ粰 litehtml锛屽紩鎿庝笉鑷繁鐢诲瓧锛? *   路 鍏夋爣涓嬫爣瀛樺湪 page::edit_caret锛屽厜鏍囩嚎鐢卞紩鎿庡湪缁樺埗闃舵琛ヤ竴鏉?2px 绔栫嚎锛坉raw_edit_caret锛夛紱
 *   路 `input` 浜嬩欢鍦ㄨ繖閲屾淳鍙戯紙鍐掓场锛夛紝`change` 鍦?绂诲紑杈撳叆妗嗕笖鍊煎彉杩?鏃舵淳鍙戯紱
 *   路 涓嶅仛閫夊尯銆佷笉鍋?IME銆佷笉鍋氬琛屻€佷笉鍋氬瘑鐮佹鐨勫渾鐐癸紙閮芥槑纭垝鍒板悗闈級銆? * 鍏夋爣**涓嶉棯**锛氶棯鐑佽闈犲畾鏃跺櫒姣?500ms 閲嶇敾涓€娆★紝涓?绌洪棽涓嶉噸缁?鐨勭渷鐢靛彛寰勫啿绐侊紝
 * 鑰屼笖鑷閲屼細鍙樻垚涓€鍫嗗亣鑴忓尯銆傜湡闂暀缁欓樁娈?5銆?*/
static bool node_is_input(lxb_dom_node_t *n)
{
    return n && (mini_ele::lexbor_node_tag_is(n, "input") || mini_ele::lexbor_node_tag_is(n, "textarea"));
}

/* 闃舵17 绗崄浜岀墖锛歚contenteditable` 涔熻繘缂栬緫閾俱€俙contenteditable=""` / `true` / `plaintext-only`
 * 閮界畻鍙紪杈戯紙涓庢祻瑙堝櫒涓€鑷达級锛沗false` 涓嶇畻銆傛淳鐢熺殑 `isContentEditable` 杩樻病鍋氥€?*/
static bool node_is_contenteditable(lxb_dom_node_t *n)
{
    if(!n || !mini_ele::lexbor_node_is_element(n)) return false;
    std::string v;
    if(!mini_ele::lexbor_node_attr(n, "contenteditable", v)) return false;
    return v.empty() || v == "true" || v == "plaintext-only";
}

static bool node_is_editable(lxb_dom_node_t *n)
{
    return node_is_input(n) || node_is_contenteditable(n);
}

/* 鍚戜笂鎵炬渶杩戠殑缂栬緫鍏冪礌锛氬懡涓殑鍙兘鏄厓绱犺嚜宸憋紝涔熷彲鑳芥槸瀹冨唴閮ㄧ殑鏂囨湰鑺傜偣/鍚庝唬銆? * 闄?12 灞傞槻鐜紙DOM 鏍戞槸鏍戯紝姝ｅ父 3~4 灞傚氨鍒伴《浜嗭級銆?*/
static lxb_dom_node_t *input_ancestor(lxb_dom_node_t *n)
{
    int guard = 0;
    for(lxb_dom_node_t *it = n; it && guard < 12; it = mini_ele::lexbor_node_parent(it), guard++)
        if(node_is_editable(it)) return it;
    return nullptr;
}

/* 缂栬緫妗嗗綋鍓嶇殑鍊硷紙== DOM 鏂囨湰锛夈€傞潪缂栬緫鍏冪礌杩斿洖绌轰覆锛屽拰娴忚鍣?element.value 涓€鑷淬€?*/
static std::string input_value(lxb_dom_node_t *n)
{
    std::string v;
    if(n && node_is_editable(n)) mini_ele::lexbor_node_text(n, v);
    return v;
}

static int caret_clamp(int caret, size_t len)
{
    if(caret < 0) return 0;
    if((size_t) caret > len) return (int) len;
    return caret;
}

/* ---------------- 闃舵16 绗竴鐗囷細UTF-8 鐮佺偣涓嬫爣 ----------------
 * 鍏夋爣涓嬫爣鏄?*瀛楄妭鍋忕Щ**锛堟彃鍏?鍒犻櫎閮界洿鎺ョ敤 std::string 鐨勫瓧鑺傚亸绉伙紝鏈€鐪佷簨锛夛紝
 * 浣?鎸竴鏍?"鍒犱竴涓瓧绗?蹇呴』鎸?*鐮佺偣**璧帮紝鍚﹀垯涓枃鎸変竴涓嬮€€鏍煎彧鍒犳帀涓夊垎涔嬩竴涓瓧銆? * JS 閭ｈ竟锛坰electionStart/setSelectionRange锛夌湅鍒扮殑鏄?*鐮佺偣涓嬫爣**鈥斺€旀祻瑙堝櫒缁欑殑鏄?UTF-16 鐮佸厓锛? * 鍙湁澧炶ˉ骞抽潰锛坋moji 杩欑被锛変袱鑰呮墠涓嶅悓锛岃繖涓€鐗堜笉澶勭悊锛屽啓杩?R47銆?*/
static int u8_len(unsigned char c)
{
    if(c < 0x80) return 1;
    if((c & 0xE0) == 0xC0) return 2;
    if((c & 0xF0) == 0xE0) return 3;
    if((c & 0xF8) == 0xF0) return 4;
    return 1; /* 闈炴硶璧峰ご瀛楄妭鎸?1 璧帮紝瀹佸彲澶氬垹涓€涓瓧鑺備篃涓嶆寰幆 */
}

static size_t u8_next(const std::string &s, size_t i)
{
    if(i >= s.size()) return s.size();
    size_t n = i + (size_t) u8_len((unsigned char) s[i]);
    return n < s.size() ? n : s.size();
}

static size_t u8_prev(const std::string &s, size_t i)
{
    if(i == 0) return 0;
    size_t j = i - 1;
    while(j > 0 && ((unsigned char) s[j] & 0xC0) == 0x80) j--;
    return j;
}

static int u8_count(const std::string &s)
{
    int    n = 0;
    size_t i = 0;
    while(i < s.size())
    {
        i = u8_next(s, i);
        n++;
    }
    return n;
}

static size_t u8_byte_of_cp(const std::string &s, int cp)
{
    if(cp <= 0) return 0;
    size_t i = 0;
    while(i < s.size() && cp > 0)
    {
        i = u8_next(s, i);
        cp--;
    }
    return i;
}

static int u8_cp_of_byte(const std::string &s, size_t byte)
{
    if(byte > s.size()) byte = s.size();
    int    n = 0;
    size_t i = 0;
    while(i < byte)
    {
        i = u8_next(s, i);
        n++;
    }
    return n;
}

/* 闃舵17 绗崄浜岀墖锛氬琛岀殑琛屽垪鎹㈢畻锛堝彧鎸?'\n' 鍒囷紝涓嶅仛杞崲琛屸€斺€攍itehtml 鐨勬崲琛屼綅缃繖閲屾嬁涓嶅埌锛夈€?*/
static size_t line_start_of(const std::string &s, size_t caret)
{
    if(caret > s.size()) caret = s.size();
    size_t p = s.rfind('\n', caret ? caret - 1 : 0);
    if(caret == 0) return 0;
    return (p == std::string::npos) ? 0 : p + 1;
}

static size_t line_end_of(const std::string &s, size_t caret)
{
    size_t p = s.find('\n', caret);
    return (p == std::string::npos) ? s.size() : p;
}

/* 鏈鍐呬粠琛岄鍒?caret 鏈夊灏戜釜鐮佺偣锛堝垪鍙凤級銆?*/
static int line_column_of(const std::string &s, size_t caret)
{
    size_t start = line_start_of(s, caret);
    return u8_cp_of_byte(s, caret - start);
}

static size_t line_at_column(const std::string &s, size_t line_start, int col)
{
    size_t end = line_end_of(s, line_start);
    size_t i   = line_start;
    int    c   = 0;
    while(i < end && c < col)
    {
        i = u8_next(s, i);
        c++;
    }
    return i;
}

/* 涓婁竴涓?涓嬩竴涓‖鎹㈣鐨勫悓鍒椾綅缃€傛病鏈変笂涓€琛?涓嬩竴琛屽氨杩斿洖鍘?caret锛堟祻瑙堝櫒涔熸槸杩欎釜琛屼负锛夈€?*/
static size_t line_move_vertical(const std::string &s, size_t caret, int dir)
{
    int    col   = line_column_of(s, caret);
    size_t start = line_start_of(s, caret);
    if(dir < 0)
    {
        if(start == 0) return caret;
        size_t prev_start = line_start_of(s, start - 1);
        return line_at_column(s, prev_start, col);
    }
    size_t end = line_end_of(s, caret);
    if(end >= s.size()) return caret;
    return line_at_column(s, end + 1, col);
}

/* ---------------- 闃舵16 绗簩鐗囷細閫夊尯锛堥敋鐐?+ 娲诲姩绔級 ----------------
 * 鍙瓨涓€涓敋鐐癸紙瀛楄妭涓嬫爣锛夛紝娲诲姩绔鐢?edit_caret 鈥斺€?"Shift 鎵╅€夊悗缂╁洖鍘熷"灏辫嚜鐒堕€€鍖栥€? * 璧锋閮芥寜**瀛楄妭**锛屽澶栫殑鐮佺偣鎹㈢畻鍙湪 JS 閽╁瓙涓庢祴璇曞彧璇绘帴鍙ｉ噷鍋氥€?*/
static bool edit_sel_range(page *p, const std::string &val, size_t *lo, size_t *hi)
{
    if(!p || p->edit_sel_anchor < 0) return false;
    size_t caret  = (size_t) caret_clamp(p->edit_caret, val.size());
    size_t anchor = (size_t) caret_clamp(p->edit_sel_anchor, val.size());
    if(anchor == caret) return false;
    *lo = anchor < caret ? anchor : caret;
    *hi = anchor < caret ? caret : anchor;
    return true;
}

/* 鎶婅緭鍏ユ鐨勭洅瀛愭暣鍧楁爣鑴忥紙鏂囨。鍧愭爣 鈫?瑙嗗彛鍧愭爣锛夈€傛寰堝皬锛屾瘮绠椾袱娆″厜鏍囦綅缃究瀹溿€?*/
static void dirty_edit_box(page *p)
{
    if(!p || !p->edit_node || !p->doc) return;
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, p->edit_node);
    if(!el) return;
    position box = el->get_placement();
    dirty_union_view(p, (int) box.x, (int) box.y - p->scroll_y, (int) (box.x + box.width),
                     (int) (box.y + box.height) - p->scroll_y);
}

/* 鐒︾偣杩涘叆杈撳叆妗嗭細鎶婂€艰杩涘壇鏈€佸厜鏍囨斁鍒版湯灏撅紙娴忚鍣ㄧ偣杩涚┖妗嗘槸杩欐牱锛涚偣杩涙湁鍊肩殑妗嗘寜鐐瑰嚮浣嶇疆锛? * 閭ｆ潯璺緞鍦?page_mouse_down 閲岀洿鎺ユ敼 edit_caret锛屼笉璧拌繖閲岋級銆?*/
static void edit_begin(page *p, lxb_dom_node_t *node)
{
    if(!p || !node_is_editable(node)) return;
    p->edit_node    = node;
    p->edit_value   = input_value(node);
    p->edit_caret   = (int) p->edit_value.size();
    p->edit_changed = 0;
    p->edit_sel_anchor = -1;
    p->edit_preedit.clear();
    p->preedit_sel_start = p->preedit_sel_len = -1;
}

/* 鐒︾偣绂诲紑杈撳叆妗嗭細鍊煎彉杩囧氨娲?change锛堟祻瑙堝櫒鍦?blur 涔嬪墠鍙?change锛夈€?*/
static void edit_end(page *p, lxb_dom_node_t *node)
{
    if(!p || !node || node != p->edit_node) return;
    if(p->edit_changed && p->js && node_is_input(node)) mini_ele::js_dispatch_simple(p->js, node, "change");
    /* 鍏夋爣绾挎槸"寮曟搸琛ョ敾"鐨勫儚绱狅紝绂诲紑鏃跺鏋滀笉鎶婃棫妗嗘爣鑴忥紝閭ｆ潯 2px 绔栫嚎浼氱暀鍦ㄥ睆骞曚笂
     * 锛堢獥鍙ｆ€佸疄娴嬫挒鍒帮細Tab 宸插垏鍒颁笅涓€涓锛屾棫妗嗘湯灏捐繕鎸傜潃鍏夋爣锛夈€?*/
    dirty_edit_box(p);
    p->edit_node    = nullptr;
    p->edit_changed = 0;
    p->edit_sel_anchor = -1;
    p->edit_preedit.clear();
    p->preedit_sel_start = p->preedit_sel_len = -1;

}

/* 闃舵17 绗崄浜岀墖锛氳緭鍏ョ害鏉熴€俙disabled` / `readonly` 闃绘浠讳綍淇敼锛堝厜鏍囦粛鍙繘銆佸彲閫変腑锛夛紱
 * `maxlength` 鎸?*鐮佺偣**璁℃暟锛堟祻瑙堝櫒鎸?UTF-16 鐮佸厓锛宔moji 浼氬樊 1锛屼笌 selectionStart 鍚屼竴鏉¤竟鐣岋級銆?*/
static bool edit_has_attr(lxb_dom_node_t *n, const char *name)
{
    std::string v;
    return n && mini_ele::lexbor_node_attr(n, name, v);
}

static bool edit_readonly(lxb_dom_node_t *n)
{
    return edit_has_attr(n, "disabled") || edit_has_attr(n, "readonly");
}

static int edit_maxlength(lxb_dom_node_t *n)
{
    std::string v;
    if(!n || !mini_ele::lexbor_node_attr(n, "maxlength", v) || v.empty()) return -1;
    int n2 = std::atoi(v.c_str());
    return n2 >= 0 ? n2 : -1;
}

/* 杩欐鎻掑叆 / 鏇挎崲涔嬪悗浼氫笉浼氳秴杩?maxlength銆俛dd 鏄?鏂板鐨勭爜鐐规暟"锛宒el 鏄?鍏堣鍒犳帀鐨勭爜鐐规暟"銆?*/
static bool edit_over_max(lxb_dom_node_t *n, const std::string &val, size_t del, int add)
{
    int max = edit_maxlength(n);
    if(max < 0) return false;
    int after = u8_count(val) - (int) del + add;
    return after > max;
}

/* 鏂囨湰搴﹂噺锛歝ontent box 宸﹁竟銆侀琛屾枃瀛楃殑椤躲€佸瓧浣撹楂樸€佸瓧浣撳彞鏌勩€? * 鍏夋爣銆侀€夊尯銆佺偣鍑昏惤鐐广€両ME 缁勫悎涓?*鍥涘閮借鍚屼竴濂楁暟**锛屾墍浠ユ娊鎴愪竴涓粨鏋勶紝
 * 鍏嶅緱姣忓閮芥妱涓€閬?padding/border/font_metrics锛堟妱閿欎竴澶勫氨鏄?2px 鐨勯敊浣嶏級銆?*/
struct edit_metrics
{
    bool               ok      = false;
    litehtml::uint_ptr font    = 0;
    int                content_x = 0;
    int                text_y    = 0;
    int                font_h    = 14;
};

static edit_metrics edit_box_metrics(page *p)
{
    edit_metrics m;
    if(!p || !p->doc || !p->edit_node || p->edit_node != p->focus_node) return m;
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, p->edit_node);
    if(!el || !p->cont) return m;

    const litehtml::css_properties &css = el->css();
    position                        box = el->get_placement();

    /* get_placement() 缁欑殑鏄?*鍐呭鐩?*锛坙itehtml 鐨?element::m_pos 鍦ㄥ竷灞€缁撴潫鏃跺凡缁忔槸鍐呭
     * 浣嶇疆锛夛紝杈规涓庡唴杈硅窛閮藉湪澶栭潰銆傝繖閲屼竴搴﹀張鍔犱簡涓€閬?border + padding锛岀粨鏋滃厜鏍囨暣浣?     * 鍙冲亸 8px銆侀€夊尯鍧楄惤鍦ㄦ枃瀛楁湯灏惧彸杈圭殑绌虹櫧閲屸€斺€斿鐫€ stage16b_mark 鐨勬爣灏烘墠鐪嬪嚭鏉ャ€?     * 鍐呭鏄?鍐呭鐩?锛屾墍浠ヤ笅闈笁琛岀洿鎺ョ敤 box锛屼笉鍐嶈ˉ border/padding銆?*/

    int content_h = (int) box.height;
    int fh        = (int) css.get_font_metrics().height;
    if(fh <= 0) fh = (int) css.get_font_size();
    if(fh <= 0) fh = 14;

    m.font      = css.get_font();
    m.content_x = (int) box.x;
    std::string cur = input_value(p->edit_node);
    if(cur.find('\n') != std::string::npos)
        m.text_y = (int) box.y; /* 澶氳锛氱涓€琛岃创鍐呭鐩掗《閮紝涓嶆寜鍗曡鍨傜洿灞呬腑 */
    else
        m.text_y = (int) box.y + (content_h > fh ? (content_h - fh) / 2 : 0);
    m.font_h    = fh;
    m.ok        = true;
    return m;
}

static int edit_text_w(page *p, litehtml::uint_ptr font, const std::string &s)
{
    return (font && p) ? (int) p->cont->text_width(s.c_str(), font) : 0;
}

/* 鍏夋爣绾跨殑浣嶇疆锛?*鏂囨。鍧愭爣**锛夛細content box 宸﹁竟 + 鍓嶇紑鏂囨湰瀹藉害锛屽瀭鐩村眳涓€? * 瀛椾綋鍙ユ焺涓庡害閲忛兘鏄?litehtml 鑷繁绠楀ソ鐨勶紙element::css() 鏄叕寮€鐨勶紝R1 涓嶇婧愮爜锛夈€?*/
static bool edit_caret_rect(page *p, int *x, int *y, int *height)
{
    edit_metrics m = edit_box_metrics(p);
    if(!m.ok) return false;

    std::string val   = input_value(p->edit_node);
    int         caret = caret_clamp(p->edit_caret, val.size());

    size_t      line_start = line_start_of(val, (size_t) caret);
    int         line_no    = 0;
    for(size_t i = 0; i < line_start; i++) if(val[i] == '\n') line_no++;

    *x      = m.content_x + edit_text_w(p, m.font, val.substr(line_start, (size_t) caret - line_start));
    *y      = m.text_y + line_no * m.font_h;
    *height = m.font_h;
    return true;
}

/* 鐐瑰嚮 x 鈫?鏈€杩戠殑鐮佺偣杈圭晫锛堝瓧鑺備笅鏍囷級銆傚仛娉曟槸閲忔瘡涓墠缂€鐨勫搴︺€佸彇 |x - 杈圭晫x| 鏈€灏忕殑閭ｄ釜銆? * 鍗曡杈撳叆妗嗘渶澶氬嚑鍗佷釜瀛楃锛孫(n虏) 娆?text_width 鍦ㄨ繖涓噺绾т笂涓嶅€煎緱浼樺寲锛? * 鎹㈡垚"鎸夊钩鍧囧瓧瀹戒及涓€涓瓧绗?鍙嶈€屼細鍦ㄤ腑鑻辨贩鎺掓椂鍋忎竴涓や釜瀛椼€?*/
static int edit_byte_at_x(page *p, lxb_dom_node_t *node, int doc_x)
{
    if(!p || !p->doc || !p->cont || !node) return -1;
    litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, node);
    if(!el) return -1;

    const litehtml::css_properties &css = el->css();
    litehtml::uint_ptr              font = css.get_font();
    position                        box  = el->get_placement();
    int content_x = (int) box.x + (int) css.get_borders().left.width.val() + (int) css.get_padding().left.val();

    std::string val    = input_value(node);
    int         best   = 0;
    int         best_d = 0x7FFFFFFF;

    size_t i = 0;
    while(true)
    {
        std::string prefix = val.substr(0, i);
        int         wx     = content_x + (font ? (int) p->cont->text_width(prefix.c_str(), font) : 0);
        int         d      = doc_x > wx ? doc_x - wx : wx - doc_x;
        if(d < best_d)
        {
            best_d = d;
            best   = (int) i;
        }
        if(i >= val.size()) break;
        i = u8_next(val, i);
    }
    return best;
}

/* 閫夊尯搴曡壊銆傚儚绱犳牸寮?0xAABBGGRR锛堜綆瀛楄妭 R锛夛紝鍙?#A8D4FF 閭ｇ娴呰摑锛氭瘮娴忚鍣ㄩ粯璁ょ殑
 * 绯荤粺楂樹寒娣′竴妗ｏ紝鍘嬩綇鐧藉簳鍙堜笉浼氱洊鎺夐粦瀛楋紙鏈伐绋嬩笉鍋?alpha 娣峰悎锛屽彧鑳芥寫涓腑闂磋壊锛夈€?*/
static void draw_edit_selection(page *p, render_ctx_t *ctx)
{
    edit_metrics m = edit_box_metrics(p);
    if(!ctx || !m.ok) return;

    std::string val = input_value(p->edit_node);
    size_t      lo = 0, hi = 0;
    if(!edit_sel_range(p, val, &lo, &hi)) return;

    int vy = m.text_y - p->scroll_y;
    if(vy + m.font_h < 0 || vy > p->height) return;

    int x1 = m.content_x + edit_text_w(p, m.font, val.substr(0, lo));
    int x2 = m.content_x + edit_text_w(p, m.font, val.substr(0, hi));
    if(x2 <= x1) return;
    render_fill_rect(ctx, x1, vy, x2 - x1, m.font_h, 0xFFFFD4A8u);

    /* 搴曡壊閾哄湪**鏂囧瓧涔嬩笂**锛堣繖涓€鐗堟病鏈?alpha 娣峰悎锛屼篃娌℃硶鍦ㄦ枃瀛椾箣鍓嶆彃涓€灞傦級锛?     * 鎵€浠ラ摵瀹屽繀椤绘妸琚洊浣忕殑杩欎竴娈甸噸鏂扮敾涓€閬嶏紝鍚﹀垯閫変腑鐨勫瓧浼氭暣娈垫秷澶便€?     * 娴忚鍣?楂樹寒鍦ㄥ瓧鍚庨潰"鐨勮鎰熼潬鐨勫氨鏄繖涓€姝ワ細搴曡壊 + 涓€娆″悓鑹查噸缁樸€?*/
    if(m.font)
    {
        render_font_metrics fm{};
        render_font_get_metrics((render_font_t *) m.font, &fm);
        std::string sel = val.substr(lo, hi - lo);
        render_draw_text(ctx, (render_font_t *) m.font, sel.c_str(), x1, vy + fm.ascent, 0xFF37291Fu);
    }
}
/* 缁樺埗闃舵琛ュ厜鏍囷細2px 绔栫嚎銆傚彧鍦?鐒︾偣姝ｈ惤鍦ㄨ繖涓緭鍏ユ"鏃剁敾銆? * 闃舵16锛欼ME 缁勫悎涓蹭篃鐢诲湪杩欓噷鈥斺€斿厜鏍囧閾轰竴灞傜櫧搴曠洊浣忓悗闈㈢殑姝ｆ枃锛堣繖涓€鐗堜笉鍋?鏂囧瓧鍙崇Щ"锛夛紝
 * 缁勫悎涓插甫涓嬪垝绾匡紝鍏夋爣钀藉湪缁勫悎涓插唴鐨勯€夊尯璧风偣涓娿€傝繖鏍锋嫾闊?鍊欓€夊瓧鐪嬪緱瑙侊紝浣嶇疆涔熻创鐫€鐪熷疄瀛楃銆? * 闃舵16 绗簩鐗囷細鍏堥摵閫夊尯搴曡壊鍐嶇敾鍏夋爣锛屼袱娈靛儚绱犻兘鍦ㄥ悓涓€濂楀害閲忛噷绠椼€?*/
static void draw_edit_caret(page *p, render_ctx_t *ctx)
{
    if(!ctx) return;
    draw_edit_selection(p, ctx);

    int x = 0, y = 0, h = 0;
    if(!edit_caret_rect(p, &x, &y, &h)) return;
    int vy = y - p->scroll_y;
    if(vy + h < 0 || vy > p->height) return;

    if(!p->edit_preedit.empty())
    {
        render_font_t *f = nullptr;
        if(p->doc)
        {
            litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, p->edit_node);
            if(el) f = (render_font_t *) el->css().get_font();
        }
        int w = f ? (int) render_text_width(f, p->edit_preedit.c_str()) : 0;
        if(w <= 0) w = (int) p->edit_preedit.size() * 8; /* 娌″瓧浣撳彞鏌勬椂鐨勫厹搴曞搴?*/

        render_fill_rect(ctx, x, vy, w + 4, h, 0xFFFFFFFFu);
        if(f)
        {
            render_font_metrics m{};
            render_font_get_metrics(f, &m);
            render_draw_text(ctx, f, p->edit_preedit.c_str(), x + 1, vy + m.ascent, 0xFF37291Fu);
        }
        render_fill_rect(ctx, x, vy + h - 1, w + 4, 1, 0xFFE2904Au); /* 涓嬪垝绾?#4A90E2 */

        int cx = x;
        if(f && p->preedit_sel_start > 0 && (size_t) p->preedit_sel_start <= p->edit_preedit.size())
        {
            std::string pre = p->edit_preedit.substr(0, (size_t) p->preedit_sel_start);
            cx += (int) render_text_width(f, pre.c_str());
        }
        render_fill_rect(ctx, cx, vy, 2, h, 0xFF000000u);
        return;
    }

    render_fill_rect(ctx, x, vy, 2, h, 0xFF000000u);
}

/* 涓€涓寜閿杈撳叆妗嗙殑**榛樿鍔ㄤ綔**锛堟祻瑙堝櫒閲岃繖灞傚湪 keydown 娲惧彂瀹屼箣鍚庢墠鍋氾級锛? * Backspace/Delete 鍒?*涓€涓爜鐐?*銆佹柟鍚戦敭涓?Home/End 鎸夌爜鐐圭Щ鍏夋爣銆? * 鍙墦鍗板瓧绗︿粛鐒朵粠杩欓噷鎻掍竴娆★紝浣?*鐪熸鐨勫瓧绗︿互 TEXT_INPUT 涓哄噯**锛堣 page_text_input 鐨勫幓閲嶏級鈥斺€? * 鎸夐敭閭ｈ竟鍙湁"灏忓啓鍚嶅瓧"锛圫DLK_Z 涓€寰嬬粰 "z"锛夛紝Shift 鎵撳ぇ鍐欒闈?TEXT_INPUT 绾犳銆? * 杩斿洖 1 琛ㄧず鍊煎彉浜嗭紙璋冪敤鏂规嵁姝ら噸寤烘覆鏌撴爲锛夈€侰trl/Alt/Meta 缁勫悎涓嶆彃瀛楋紙鐣欑粰澶栧３蹇嵎閿級銆?*/
static int edit_apply_key(page *p, const char *key, int mods)
{
    if(!p || !p->edit_node || p->edit_node != p->focus_node || !key) return 0;

    std::string val   = input_value(p->edit_node);
    size_t      caret = (size_t) caret_clamp(p->edit_caret, val.size());
    bool        changed = false, moved = false;
    bool        shift   = (mods & 1) != 0;

    /* Ctrl+A = 鍏ㄩ€夈€傚畠涓嶆槸"鎻掑瓧"锛屾墍浠ヨ鍦?Ctrl 缁勫悎涓€寰嬫斁琛岀粰澶栧３"閭ｉ亾闂镐箣鍓嶅鐞嗭紱
     * 澶栧３鑷繁鐨?Ctrl+A 娌＄敤锛堥€変腑鍏ㄩ儴鏂囨湰鏄紪杈戞鐨勫湴鐩橈紝鍜屾祻瑙堝櫒涓€鑷达級銆?*/
    if((mods & 2) && !(mods & (4 | 8)) && (key[0] == 'a' || key[0] == 'A') && key[1] == '\0')
    {
        if(!val.empty() && (p->edit_sel_anchor != 0 || p->edit_caret != (int) val.size()))
        {
            p->edit_sel_anchor = 0;
            p->edit_caret      = (int) val.size();
            dirty_edit_box(p);
            return 1; /* 鍊兼病鍙橈紝浣嗙敾闈㈠彉浜嗭紙閫夊尯瑕佺敾鍑烘潵锛?*/
        }
        return 0;
    }

    /* 鍏朵綑 Ctrl/Alt/Meta 缁勫悎鐣欑粰澶栧３蹇嵎閿紙R28 鍙ｅ緞锛?*/
    if(mods & (2 | 4 | 8)) return 0;

    size_t sel_lo = 0, sel_hi = 0;
    bool   has_sel = edit_sel_range(p, val, &sel_lo, &sel_hi);
    bool   can_edit = !edit_readonly(p->edit_node);
    bool   multiline = mini_ele::lexbor_node_tag_is(p->edit_node, "textarea") ||
                       node_is_contenteditable(p->edit_node);

    /* Shift+绉诲姩 = 鎵╅€夛細绗竴娆℃寜涓嬫椂鎶婇敋鐐归拤鍦ㄥ綋鍓嶅厜鏍囦笂锛屼箣鍚庢椿鍔ㄧ璺熸墜璧般€?     * 涓嶆寜 Shift 绉诲姩鍒欐竻鎺夐敋鐐癸紙鍜屾祻瑙堝櫒"鏉炬墜鍚庡啀鐐规柟鍚戦敭灏卞彇娑堥€夊尯"涓€鑷达級銆?*/
    if(shift && !has_sel && p->edit_sel_anchor < 0) p->edit_sel_anchor = (int) caret;

    if(std::strcmp(key, "Backspace") == 0)
    {
        if(!can_edit) return 0;
        if(has_sel)
        {
            val.erase(sel_lo, sel_hi - sel_lo);
            caret   = sel_lo;
            changed = true;
        } else if(caret > 0)
        {
            size_t prev = u8_prev(val, caret);
            val.erase(prev, caret - prev);
            caret   = prev;
            changed = true;
        }
    } else if(std::strcmp(key, "Delete") == 0)
    {
        if(!can_edit) return 0;
        if(has_sel)
        {
            val.erase(sel_lo, sel_hi - sel_lo);
            caret   = sel_lo;
            changed = true;
        } else if(caret < val.size())
        {
            size_t next = u8_next(val, caret);
            val.erase(caret, next - caret);
            changed = true;
        }
    } else if(std::strcmp(key, "ArrowLeft") == 0)
    {
        if(has_sel && !shift)
        {
            /* 鏈夐€夊尯鏃舵寜涓€涓嬪乏閿細鍏夋爣钀藉埌閫夊尯**宸︾**锛堟祻瑙堝櫒鍙ｅ緞锛夛紝涓嶆槸宸︾Щ涓€鏍?*/
            caret = sel_lo;
            moved = true;
        } else if(caret > 0)
        {
            caret = u8_prev(val, caret);
            moved = true;
        }
    } else if(std::strcmp(key, "ArrowRight") == 0)
    {
        if(has_sel && !shift)
        {
            caret = sel_hi;
            moved = true;
        } else if(caret < val.size())
        {
            caret = u8_next(val, caret);
            moved = true;
        }
    } else if(std::strcmp(key, "ArrowUp") == 0 || std::strcmp(key, "ArrowDown") == 0)
    {
        if(multiline)
        {
            size_t target = line_move_vertical(val, caret, key[5] == 'U' ? -1 : 1);
            if(target != caret)
            {
                caret = target;
                moved = true;
            }
        }
    } else if(std::strcmp(key, "Home") == 0)
    {
        size_t target = multiline ? line_start_of(val, caret) : 0;
        if(caret != target)
        {
            caret = target;
            moved = true;
        }
    } else if(std::strcmp(key, "End") == 0)
    {
        size_t target = multiline ? line_end_of(val, caret) : val.size();
        if(caret != target)
        {
            caret = target;
            moved = true;
        }
    } else if(std::strcmp(key, "Enter") == 0)
    {
        if(multiline && can_edit)
        {
            size_t del = has_sel ? sel_hi - sel_lo : 0;
            if(!edit_over_max(p->edit_node, val, del, 1))
            {
                if(has_sel)
                {
                    val.erase(sel_lo, sel_hi - sel_lo);
                    caret = sel_lo;
                }
                val.insert(caret, 1, '\n');
                caret++;
                changed = true;
            }
        }
    } else if(std::strlen(key) == 1 && key[0] >= 0x20 && key[0] <= 0x7E)
    {
        if(!can_edit) return 0;
        size_t del = has_sel ? sel_hi - sel_lo : 0;
        if(edit_over_max(p->edit_node, val, del, 1)) return 0;
        if(has_sel)
        {
            val.erase(sel_lo, sel_hi - sel_lo); /* 鏈夐€夊尯鏃舵墦瀛?鏇挎崲鏁存 */
            caret = sel_lo;
        }
        val.insert(caret, 1, key[0]);
        caret++;
        p->edit_key_char = (int) (unsigned char) key[0]; /* 缁?TEXT_INPUT 鍘婚噸鐢?*/
        changed          = true;
    }

    if(!changed && !moved) return 0;

    p->edit_caret = (int) caret;
    if(!shift) p->edit_sel_anchor = -1;
    dirty_edit_box(p); /* 鏃у厜鏍?鏃ч€夊尯閭ｄ竴鍧椾篃寰楅噸鐢伙紝鏁存鏍囪剰鏈€鐪佷簨 */

    if(!changed) return 0;

    p->edit_sel_anchor = -1;
    mini_ele::lexbor_node_set_text(p->edit_node, val.c_str(), val.size());
    p->edit_changed = 1;
    p->edit_preedit.clear(); /* 鏈夊瓧杩涙潵 = 缁勫悎宸茬粨鏉?*/
    p->preedit_sel_start = p->preedit_sel_len = -1;
    if(p->js)
    {
        js_mark_dirty(p->js);
        mini_ele::js_dispatch_simple(p->js, p->edit_node, "input");
    }
    return 1;
}

/* 闃舵16 绗竴鐗囷細鎶婁竴娈靛凡鎻愪氦鐨勬枃鏈彃鍒板厜鏍囧锛圫DL_EVENT_TEXT_INPUT 鐨勮惤鐐癸級銆? * 杩欐槸**鍞竴**鑳芥彃闈?ASCII 鐨勯€氶亾锛氫腑鏂?emoji/甯﹂煶鏍囩殑瀛楁瘝閮戒粠杩欓噷杩?DOM銆? * 鍘婚噸瑙勫垯瑙佷笂闈?edit_apply_key 鐨勬敞閲婏細鍚屼竴娆℃寜閿細鍚屾椂鏉?keydown 鍜?TEXT_INPUT锛? * 鎸夐敭璺緞宸茬粡鎻掕繃鍚屼竴涓瓧绗︽椂锛岃繖閲屽彧璐熻矗"鎶婂ぇ灏忓啓绾犳鎴?TEXT_INPUT 缁欑殑瀛楃"銆?*/
int page_text_input(page_t *p, const char *utf8)
{
    if(!p || !utf8 || !utf8[0]) return 0;
    if(p->active_frame && p->active_frame->child)
        return page_text_input(p->active_frame->child, utf8);
    if(!p->edit_node || p->edit_node != p->focus_node) return 0; /* 娌℃湁鍙紪杈戞帶浠讹細涓嶆帴 */
    if(edit_readonly(p->edit_node)) return 0;

    std::string val   = input_value(p->edit_node);
    size_t      caret = (size_t) caret_clamp(p->edit_caret, val.size());
    std::string ins(utf8);
    bool        multiline = mini_ele::lexbor_node_tag_is(p->edit_node, "textarea") ||
                            node_is_contenteditable(p->edit_node);
    if(!multiline)
    {
        /* 鍗曡杈撳叆妗嗙矘璐村琛屾枃鏈椂锛屾祻瑙堝櫒鎶婃崲琛屼涪鎺夛紙涓嶆槸鎻掕繘鍘伙級 */
        std::string flat;
        flat.reserve(ins.size());
        for(char ch : ins) if(ch != '\r' && ch != '\n') flat.push_back(ch);
        ins.swap(flat);
        if(ins.empty()) return 0;
    }

    int key_char = p->edit_key_char;
    p->edit_key_char = 0;
    if(key_char && ins.size() == 1 && key_char >= 0x20 && key_char <= 0x7E)
    {
        unsigned char kc = (unsigned char) key_char;
        unsigned char tc = (unsigned char) ins[0];
        unsigned char kl = (kc >= 'A' && kc <= 'Z') ? (unsigned char) (kc + 32) : kc;
        unsigned char tl = (tc >= 'A' && tc <= 'Z') ? (unsigned char) (tc + 32) : tc;
        if(kl == tl && caret > 0 && caret <= val.size() && (unsigned char) val[caret - 1] == kc)
        {
            if(kc == tc)
            {
                return 0; /* 鍚屼竴涓瓧绗︼細鎸夐敭閭ｈ竟宸茬粡鎻掑ソ浜嗭紝鍒啀鎻掍竴閬?*/
            }
            /* 鍙槸澶у皬鍐欎笉鍚岋細灏卞湴鎹㈡垚 TEXT_INPUT 鐨勫瓧绗︼紝鍚屼竴娆℃寜閿笉鍙︽淳 input */
            std::fprintf(stderr, "[ime] 鎸夐敭缁欑殑鏄?'%c'锛孴EXT_INPUT 缁欑殑鏄?'%c' 鈫?鎸夊悗鑰呯籂姝ｅぇ灏忓啓\n", kc, tc);
            val[caret - 1] = (char) tc;
            mini_ele::lexbor_node_set_text(p->edit_node, val.c_str(), val.size());
            dirty_edit_box(p);
            if(p->js) js_mark_dirty(p->js);
            return 1;
        }
    }

    /* 闃舵16 绗簩鐗囷細鏈夐€夊尯鏃讹紝杈撳叆鐨勭涓€浠朵簨鏄?鎶婇€変腑鐨勯偅涓€娈垫崲鎺?锛堟祻瑙堝櫒鍗宠繖鏍凤級銆?     * 鍏堝仛杩欎竴姝ュ啀鎻掞紝insert 钀藉湪鍒犲畬涔嬪悗鐨勭┖妗ｄ笂锛屽拰"鏈夐€夊尯鏃舵寜閿墦瀛?鍚屼竴鏉¤矾瀛愩€?*/
    size_t sel_lo = 0, sel_hi = 0;
    if(edit_sel_range(p, val, &sel_lo, &sel_hi))
    {
        val.erase(sel_lo, sel_hi - sel_lo);
        caret = sel_lo;
        p->edit_sel_anchor = -1;
    }

    if(edit_over_max(p->edit_node, val, 0, u8_count(ins))) return 0;
    val.insert(caret, ins);
    p->edit_caret = (int) (caret + ins.size());
    p->edit_sel_anchor = -1;
    p->edit_preedit.clear(); /* 鎻愪氦鍚庣粍鍚堜覆蹇呴』娑堝け锛屽惁鍒欐嫾闊充細涓€鐩存寕鍦ㄥ瓧娈甸噷 */
    p->preedit_sel_start = p->preedit_sel_len = -1;
    mini_ele::lexbor_node_set_text(p->edit_node, val.c_str(), val.size());
    dirty_edit_box(p);
    p->edit_changed = 1;
    if(p->js)
    {
        js_mark_dirty(p->js);
        mini_ele::js_dispatch_simple(p->js, p->edit_node, "input");
    }
    rebuild_if_dirty(p);
    return 1;
}

/* IME 缁勫悎鎬侊細鍙涓嬫潵鐢ㄤ簬鏄剧ず锛?*涓嶅啓 DOM**锛堝啓杩涘幓 JS 鐨?input 閲屽氨浼氳鍒版嫾闊筹級銆? * SDL 姣忔缁勫悎鍐呭鍙樺寲閮戒細鏉ヤ竴鏉★紱鎻愪氦鏃剁郴缁熷厛鍙戜竴鏉＄┖涓诧紝鍐嶅彂 TEXT_INPUT銆?*/
int page_text_editing(page_t *p, const char *utf8, int sel_start, int sel_len)
{
    if(!p) return 0;
    if(p->active_frame && p->active_frame->child)
        return page_text_editing(p->active_frame->child, utf8, sel_start, sel_len);
    if(!p->edit_node || p->edit_node != p->focus_node) return 0;
    std::string t = utf8 ? utf8 : "";
    if(t == p->edit_preedit && sel_start == p->preedit_sel_start && sel_len == p->preedit_sel_len) return 0;

    p->edit_preedit       = t;
    p->preedit_sel_start  = sel_start;
    p->preedit_sel_len    = sel_len;
    if(!t.empty())
        std::fprintf(stderr, "[ime] 缁勫悎涓?\"%s\"锛堥€変腑 %d,%d锛夆啋 鐢诲湪鍏夋爣澶勶紝涓嶅啓 DOM\n", t.c_str(),
                     sel_start, sel_len);
    dirty_edit_box(p);
    return 1;
}

int page_editing(page_t *p)
{
    if(!p) return 0;
    if(p->active_frame && p->active_frame->child) return page_editing(p->active_frame->child);
    return (p->edit_node && p->edit_node == p->focus_node) ? 1 : 0;
}

int page_caret_rect(page_t *p, int *x, int *y, int *w, int *h)
{
    if(!p) return 0;
    if(p->active_frame && p->active_frame->child)
    {
        int cx = 0, cy = 0, cw = 0, ch = 0;
        if(!page_caret_rect(p->active_frame->child, &cx, &cy, &cw, &ch)) return 0;
        frame_box b;
        if(frame_box_for(p, p->active_frame, b))
        {
            cx += b.x;
            cy += b.y - p->scroll_y;
        }
        if(x) *x = cx;
        if(y) *y = cy;
        if(w) *w = cw;
        if(h) *h = ch;
        return 1;
    }
    int cx = 0, cy = 0, ch = 0;
    if(!edit_caret_rect(p, &cx, &cy, &ch)) return 0;
    if(x) *x = cx;
    if(y) *y = cy - p->scroll_y; /* 鏂囨。鍧愭爣 鈫?瑙嗗彛鍧愭爣锛圫DL 瑕佺殑鏄獥鍙ｅ潗鏍囷級 */
    if(w) *w = 2;
    if(h) *h = ch;
    return 1;
}

/* 闃舵16 绗簩鐗囷細宸﹂敭鎸変綇鎷栧姩 = 绉诲姩閫夊尯鐨?*娲诲姩绔?*锛堥敋鐐逛笉鍔級銆? * 涓诲惊鐜湪"宸﹂敭杩樺帇鐫€"鐨勬瘡娆￠紶鏍囩Щ鍔ㄩ噷璋冨畠锛圫DL_EVENT_MOTION 鐨?state 甯﹀乏閿綅锛夈€? * 绗竴娆℃嫋杩涙潵鏃堕敋鐐硅繕绌虹潃锛屽氨閽夊湪褰撳墠鍏夋爣涓娾€斺€斿拰娴忚鍣?鎸変笅閭ｄ竴鍒诲氨鏄敋鐐?鍚屼箟锛? * 鍥犱负鎸変笅閭ｄ竴涓嬪凡缁忔妸鍏夋爣瀹氬埌钀界偣浜嗐€?*/
int page_mouse_drag(page_t *p, int x, int y)
{
    if(!p || !p->doc) return 0;
    if(p->scroll_frame)
    {
        frame_box b;
        if(!frame_box_for(p, p->scroll_frame, b)) return 0;
        return frame_scrollbar_drag_to(p, p->scroll_frame, y - (b.y - p->scroll_y), p->scroll_grab);
    }
    if(p->down_frame && p->down_frame->child)
    {
        frame_box b;
        if(!frame_box_for(p, p->down_frame, b)) return 0;
        int need = page_mouse_drag(p->down_frame->child, x - b.x, y - (b.y - p->scroll_y));
        dirty_frame(p, p->down_frame);
        return need;
    }
    (void) y;
    /* 闃舵68锛氭嫋鍔ㄤ腑涔熸淳鍙?mousemove銆備紭鍏堟姇缁欐寜涓嬫椂鐨勮妭鐐癸紝妯℃嫙娴忚鍣ㄧ殑
     * 闅愬紡鎸囬拡鎹曡幏鈥斺€攃anvas 涓婃寜浣忔嫋鍑虹敾甯冧篃鑳界户缁敹鍒颁簨浠躲€?*/
    lxb_dom_node_t *node = p->down_node ? p->down_node : hit_node(p, x, y, p->doc->get_over_element().get());
    bool moved = false;
    if(p->js && node) moved = mini_ele::js_dispatch(p->js, node, "mousemove", x, y, 0);

    if(!p->edit_node || p->edit_node != p->focus_node) return moved ? 1 : 0;

    int b = edit_byte_at_x(p, p->edit_node, x);
    if(b < 0) return moved ? 1 : 0;

    if(p->edit_sel_anchor < 0) p->edit_sel_anchor = p->edit_caret;
    if(b == p->edit_caret) return moved ? 1 : 0;

    p->edit_caret = b;
    dirty_edit_box(p);
    return 1;
}

/* 娴嬭瘯鐢ㄥ彧璇伙細褰撳墠閫夊尯鐨勭爜鐐瑰尯闂达紙璧?<= 姝級銆傛病鏈夐€夊尯/涓嶅湪缂栬緫鎬佽繑鍥?0銆?*/
int page_sel_cp(page_t *p, int *start, int *end)
{
    if(start) *start = 0;
    if(end) *end = 0;
    if(!p || !p->edit_node) return 0;

    std::string val = input_value(p->edit_node);
    size_t      lo = 0, hi = 0;
    if(!edit_sel_range(p, val, &lo, &hi)) return 0;

    if(start) *start = u8_cp_of_byte(val, lo);
    if(end) *end = u8_cp_of_byte(val, hi);
    return 1;
}

/* 娴嬭瘯鐢ㄥ彧璇伙細鎶婇€夊尯鍘熸枃鎷疯繘 out锛圲TF-8锛夛紝杩斿洖瀛楄妭鏁般€傛病鏈夐€夊尯杩斿洖 0銆?*/
int page_sel_text(page_t *p, char *out, int cap)
{
    if(!p || !p->edit_node) return 0;

    std::string val = input_value(p->edit_node);
    size_t      lo = 0, hi = 0;
    if(!edit_sel_range(p, val, &lo, &hi)) return 0;

    int n = (int) (hi - lo);
    if(out && cap > 0)
    {
        int k = n > cap - 1 ? cap - 1 : n;
        std::memcpy(out, val.c_str() + lo, (size_t) k);
        out[k] = '\0';
    }
    return n;
}

/* 闃舵17 绗崄浜旂墖锛氶〉闈㈢骇 Selection 鐨勭函鏂囨湰銆傜紪杈戞娌℃湁閫夊尯鏃舵墠杞埌瀹冦€?*/
int page_selection_text(page_t *p, char *out, int cap)
{
    if(!p || !p->js) return 0;
    return mini_ele::js_selection_text(p->js, out, cap);
}

/* ---------------- 闃舵12 绗簩鐗囷細鐒︾偣閾?----------------
 * 鐒︾偣鍙瓨涓€涓寚閽堬紙page::focus_node锛夛紝娌℃湁鏍堛€佹病鏈夐『搴忕粍銆佹病鏈?inert銆? * 鎹㈢劍鐐规椂娲惧彂 blur锛堟棫鐨勶級/ focus锛堟柊鐨勶級锛?*閮戒笉鍐掓场**銆? * 鐩戝惉鍣ㄩ噷鍐嶈皟 focus() 浼氶€犳垚鍚屾閲嶅叆锛氭祻瑙堝櫒鎶婅繖绫昏皟鐢ㄦ帓鍒颁簨浠跺惊鐜噷锛岃繖閲岀敤 g_focus_depth
 * 鎸′綇鈥斺€旈噸鍏ラ偅娆″彧鏀规寚閽堛€佷笉鍐嶅彂浜嬩欢锛岄伩鍏?blur 閲?focus 鍒殑鍏冪礌"鏃朵簨浠跺濞冦€? * 鎹㈢劍鐐规湰韬笉浜х敓鑴忓尯锛堝紩鎿庝笉鐢?focus 鐜級锛岃剰鍖哄彧鏉ヨ嚜鐩戝惉鍣ㄨ嚜宸辨敼鐨勬牱寮?DOM銆?*/
static int g_focus_depth = 0;

static int page_focus_set(page *p, lxb_dom_node_t *node)
{
    if(!p || node == p->focus_node) return 0;

    lxb_dom_node_t *old = p->focus_node;
    p->focus_node       = node;

    /* 闃舵12 绗笁鐗囷細缂栬緫鎬佽窡鐫€鐒︾偣璧般€俢hange 鍦?blur 涔嬪墠鍙戯紙娴忚鍣ㄩ『搴忥級锛?     * 鑰屼笖**閲嶅叆鏃朵篃瑕佹崲缂栬緫鎬?*鈥斺€旇櫧鐒跺彂涓嶄簡浜嬩欢锛屾寚閽堜笉鑳界暀鍦ㄦ棫杈撳叆妗嗕笂銆?*/
    if(g_focus_depth > 0)
    {
        p->edit_node    = node_is_editable(node) ? node : nullptr;
        p->edit_changed = 0;
        if(p->edit_node)
        {
            p->edit_value = input_value(node);
            p->edit_caret = (int) p->edit_value.size();
        }
        return 1;
    }

    g_focus_depth++;
    edit_end(p, old);
    if(old && p->js) mini_ele::js_dispatch_focus(p->js, old, "blur");
    edit_begin(p, node);
    if(node && p->js) mini_ele::js_dispatch_focus(p->js, node, "focus");
    g_focus_depth--;
    return 1;
}

static lxb_dom_node_t *host_get_focus(void *user)
{
    page *p = static_cast<page *>(user);
    return p ? p->focus_node : nullptr;
}

static int host_set_focus(void *user, lxb_dom_node_t *node)
{
    return page_focus_set(static_cast<page *>(user), node);
}

/* 闃舵12 绗笁鐗囷細JS 渚?element.value / selectionStart 鐨勪袱涓挬瀛愩€? * 鍊肩殑鐪熸簮姘歌繙鏄?DOM 鏂囨湰瀛愯妭鐐癸紝鎵€浠?set_value 瑕佸悓鏃舵敼 DOM銆佺疆鑴忋€佸す鍏夋爣銆?*/
static size_t host_get_value(void *user, lxb_dom_node_t *node, char *out, int cap)
{
    (void) user;
    if(!node || !node_is_input(node)) return 0;
    std::string v = input_value(node);
    if(cap <= 0) return v.size(); /* 涓ゆ寮忚鍙栫殑绗竴姝ワ細鍙闀垮害 */
    if(!out) return 0;
    int n = (int) v.size();
    if(n > cap - 1) n = cap - 1;
    std::memcpy(out, v.c_str(), (size_t) n);
    out[n] = '\0';
    return (size_t) n;
}

static void host_set_value(void *user, lxb_dom_node_t *node, const char *text)
{
    page *p = static_cast<page *>(user);
    if(!p || !node || !node_is_input(node) || !text) return;

    std::string old = input_value(node);
    if(old == text) return; /* 娌″彉灏变笉鍔?DOM锛屽厤寰楃櫧閲嶅缓涓€鏁存５娓叉煋鏍?*/

    mini_ele::lexbor_node_set_text(node, text, std::strlen(text));
    int len = (int) std::strlen(text);
    if(node == p->edit_node)
    {
        /* 绋嬪簭鍖栬祴鍊兼椂鎶婂厜鏍囦笌缁勫悎鎬佷竴璧锋敹鎷惧共鍑€锛氬€奸兘鎹簡锛屾棫鍏夋爣/鏃ф嫾闊虫病鏈夋剰涔?*/
        p->edit_caret = caret_clamp(p->edit_caret, (size_t) len);
        p->edit_preedit.clear();
        p->preedit_sel_start = p->preedit_sel_len = -1;
        p->edit_key_char = 0;
        dirty_edit_box(p);
    }
    /* 绋嬪簭鍖栬祴鍊间篃瑕侀噸寤猴紝鍚﹀垯鐢婚潰鍋滃湪鏃ф枃瀛椾笂锛涗絾**涓嶆淳 input 浜嬩欢**锛堟祻瑙堝櫒鍚屽彛寰勶級銆?*/
    if(p->js) js_mark_dirty(p->js);
}

static int host_get_caret(void *user, lxb_dom_node_t *node)
{
    page *p = static_cast<page *>(user);
    if(!p || !node) return -1;
    /* 闃舵16锛氬澶栫粰**鐮佺偣涓嬫爣**锛堝唴閮ㄥ瓨鐨勬槸瀛楄妭涓嬫爣锛夈€備腑鏂囦竴涓瓧绗﹀崰 3 瀛楄妭锛?     * 鐩存帴婕忓瓧鑺備細璁?JS 渚х殑"杩樿兘鎵撳嚑涓瓧"涔嬬被缁熺粺瀵逛笉涓娿€?*/
    if(node == p->edit_node) return u8_cp_of_byte(input_value(node), (size_t) caret_clamp(p->edit_caret, input_value(node).size()));
    return -1; /* 涓嶅湪缂栬緫鎬侊細JS 灞傛寜"鍊兼湯灏?澶勭悊 */
}

static void host_set_caret(void *user, lxb_dom_node_t *node, int caret)
{
    page *p = static_cast<page *>(user);
    if(!p || !node) return;
    if(node != p->edit_node)
    {
        /* 娌″湪缂栬緫杩欎釜妗嗭細鎸夋祻瑙堝櫒鍙ｅ緞鍏堜笉鎶㈢劍鐐癸紝鍙妸鍏夋爣璁颁笅鏉ユ槸鍋氫笉鍒扮殑锛堟病鏈夋Ы浣嶏級鈥斺€?         * 杩欓噷鐩存帴蹇界暐锛孞S 渚т細璇诲洖"鍊兼湯灏?锛屼笉浼氶潤榛樻敼鍧忓埆鐨勪笢瑗裤€?*/
        return;
    }
    std::string v = input_value(node);
    int         old       = p->edit_caret;
    p->edit_caret = (int) u8_byte_of_cp(v, caret < 0 ? 0 : caret);
    if(old != p->edit_caret) dirty_edit_box(p);
}

/* 闃舵16 绗簩鐗囷細閫夊尯閽╁瓙銆備袱绔兘鎹㈢畻鎴愮爜鐐逛氦缁?JS锛坰electionStart/selectionEnd 鐨勫彛寰勶級锛? * 鍐欏洖鏃舵寜鐮佺偣鎵惧瓧鑺傝竟鐣屻€?*涓嶅湪缂栬緫鎬佺殑鑺傜偣杩斿洖 -1**锛欽S 灞備細鎶婁袱绔兘褰撴垚"鍊兼湯灏?锛? * 涓?娌＄偣杩涙潵鏃惰 selectionStart"鐨勬祻瑙堝櫒瑙傛劅涓€鑷达紙鐪熷疄娴忚鍣ㄧ粰 0锛岃繖閲屾部鐢ㄧ涓€鐗囩殑鍙栬垗锛夈€?*/
static int host_get_sel(void *user, lxb_dom_node_t *node, int *start, int *end)
{
    page *p = static_cast<page *>(user);
    if(!p || !node) return -1;
    if(node != p->edit_node)
    {
        /* 涓嶅湪缂栬緫鎬侊細涓ょ閮藉啓 -1锛岃 JS 灞傜煡閬?杩欎笉鏄竴鏉￠€夊尯璇绘暟"锛堝啓 0 浼氳褰撴垚
         * "鍏夋爣鍦?0" 鈥斺€?闃舵16 绗簩鐗囧氨鏄繖涔堟妸 t2.selectionStart 璇绘垚 0 鐨勶級銆?*/
        if(start) *start = -1;
        if(end) *end = -1;
        return -1;
    }

    std::string val = input_value(node);
    size_t      lo = 0, hi = 0;
    if(!edit_sel_range(p, val, &lo, &hi))
    {
        int cp = u8_cp_of_byte(val, (size_t) caret_clamp(p->edit_caret, val.size()));
        if(start) *start = cp;
        if(end) *end = cp;
        return 0;
    }
    if(start) *start = u8_cp_of_byte(val, lo);
    if(end) *end = u8_cp_of_byte(val, hi);
    return 1;
}

static void host_set_sel(void *user, lxb_dom_node_t *node, int start, int end)
{
    page *p = static_cast<page *>(user);
    if(!p || !node || node != p->edit_node) return;

    std::string val = input_value(node);
    if(start < 0) start = 0;
    if(end < 0) end = 0;

    size_t lo = u8_byte_of_cp(val, start);
    size_t hi = u8_byte_of_cp(val, end);
    if(lo > hi)
    {
        size_t t = lo;
        lo       = hi;
        hi       = t;
    }

    p->edit_caret      = (int) hi;
    p->edit_sel_anchor = (lo == hi) ? -1 : (int) lo;
    dirty_edit_box(p);
}

/* Tab / Shift+Tab 璧颁竴鏍笺€傞『搴忓彇 DOM 鏂囨。椤哄簭閲?鍙?Tab"鐨勫厓绱狅紙瑙佹ˉ鎺ュ眰鐨?collect_tabbables锛夛紝
 * 鍒板ご鍥炵粫锛堟祻瑙堝櫒鍦ㄥ湴鍧€鏍?UI 涓婂洖缁曪紝杩欓噷鍙湪椤甸潰鍐呭洖缁曗€斺€斿澹虫病鏈夊彲鑱氱劍鎺т欢锛屼笉鍐茬獊锛夈€? * 褰撳墠鐒︾偣涓嶅湪鍒楄〃閲岋紙姣斿鐐逛簡绌虹櫧銆佹垨鐒︾偣鍏冪礌琚垹浜嗭級鏃讹細姝ｅ悜浠庣涓€涓紑濮嬨€佸弽鍚戜粠鏈€鍚庝竴涓紑濮嬨€?*/
int page_focus_step(page_t *p, int backwards)
{
    if(!p || !p->lex) return 0;
    if(p->active_frame && p->active_frame->child)
        return page_focus_step(p->active_frame->child, backwards);

    std::vector<lxb_dom_node_t *> list;
    mini_ele::lexbor_collect_tabbables(mini_ele::lexbor_document_node(p->lex), list);
    const size_t n = list.size();
    if(n == 0) return 0;

    size_t idx = n;
    for(size_t i = 0; i < n; i++)
        if(list[i] == p->focus_node)
        {
            idx = i;
            break;
        }

    size_t next = 0;
    if(idx == n)
        next = backwards ? n - 1 : 0;
    else
        next = backwards ? (idx + n - 1) % n : (idx + 1) % n;

    return page_focus_set(p, list[next]);
}

/* 娴嬭瘯鐢ㄥ彧璇伙細褰撳墠鐒︾偣鍏冪礌鐨?id锛坄--selftest-js` 鐢ㄥ畠鏍稿 Tab 鐪熺殑鎸簡锛夈€?*/
int page_focus_id(page_t *p, char *out, int cap)
{
    if(!p || !out || cap <= 0) return 0;
    out[0] = 0;
    if(!p->focus_node) return 0;

    std::string id;
    if(!mini_ele::lexbor_node_attr(p->focus_node, "id", id)) return 0;
    std::snprintf(out, (size_t) cap, "%s", id.c_str());
    return 1;
}

/* 闃舵12锛氶敭鐩樸€備簨浠剁洰鏍囧彇 `p->focus_node`锛堢浜岀墖璧风敱鐒︾偣閾剧淮鎶わ級锛屾病鏈夊氨鎶曠粰 document 鏍? * 鈥斺€攄ocument 涓婄殑鐩戝惉鍣ㄤ竴瀹氫細鏀跺埌锛屽厓绱犱笂鐨勭洃鍚櫒闈犲啋娉℃敹鍒般€傚洖璋冩敼浜?DOM 灏遍噸寤猴紙鑴忓尯鐢?diff 鍐冲畾锛夛紝
 * 杩斿洖 1 琛ㄧず闇€瑕侀噸缁樸€俆ab 娌¤ preventDefault 鏃跺湪杩欓噷璧颁竴鏍肩劍鐐癸紙瑙佷笅锛夈€? * 娉ㄦ剰锛氬澹宠嚜宸辩殑蹇嵎閿紙F5 / Ctrl+O / Ctrl+Q锛夊湪 main.c 閲?*鍏堜簬**椤甸潰澶勭悊锛? * 椤甸潰 preventDefault 鎷︿笉浣忓畠浠紙涓庢祻瑙堝櫒閲?缃戦〉鎷︿笉浣忔祻瑙堝櫒蹇嵎閿?鍚屼晶锛夈€?*/
int page_key(page_t *p, int down, const char *key, int key_code, int mods, int repeat, int *prevented_out)
{
    if(!p || !key) return 0;
    if(p->active_frame && p->active_frame->child)
        return page_key(p->active_frame->child, down, key, key_code, mods, repeat, prevented_out);
    if(!p->js || !p->lex) return 0;

    lxb_dom_node_t *target = p->focus_node;
    if(!target) target = mini_ele::lexbor_document_node(p->lex);

    mini_ele::js_key_event info;
    info.key      = key;
    info.key_code = key_code;
    info.mods     = mods;
    info.repeat   = repeat;

    bool prevented = false;
    mini_ele::js_dispatch_key(p->js, target, down, &info, &prevented);
    if(prevented_out) *prevented_out = prevented ? 1 : 0;

    /* 闃舵12 绗簩鐗囷細Tab 璧扮劍鐐广€傛祻瑙堝櫒璇箟鈥斺€旈〉闈?preventDefault 浜嗗氨涓嶈蛋銆?     * 鍙 keydown锛坘eyup 涓婄殑 Tab 涓嶆尓鐒︾偣锛夈€係hift 浣?= 1 鏃跺弽鍚戙€?*/
    int stepped = 0;
    if(down && !prevented && std::strcmp(key, "Tab") == 0) stepped = page_focus_step(p, (mods & 1) ? 1 : 0);

    /* 闃舵12 绗笁鐗囷細鐒︾偣钀藉湪 `<input>` 涓婃椂锛宬eydown 娲惧彂瀹屼箣鍚庢墽琛?鎻掑叆/鍒犻櫎/绉诲厜鏍?鐨勯粯璁ゅ姩浣?     * 鈥斺€旈『搴忎笌娴忚鍣ㄤ竴鑷达紙椤甸潰鑳藉厛 preventDefault 鎷︽帀锛夈€俴eyup 涓嶅仛鍔ㄤ綔锛屽惁鍒欎竴娆℃寜閿垹涓や釜瀛椼€?*/
    int edited = 0;
    if(down && !prevented && p->edit_node) edited = edit_apply_key(p, key, mods);

    int need = 0;
    if(rebuild_if_dirty(p)) need = 1;
    return (need > 0 || edited > 0) ? 1 : stepped;
}

/* 闃舵7锛氭瘡甯ф帹涓€娆″畾鏃跺櫒锛坰etTimeout / requestAnimationFrame锛夈€? * 杩斿洖 1 琛ㄧず鍥炶皟鏀逛簡 DOM銆佸凡缁忛噸寤烘覆鏌撴爲锛涢樁娈? 璧疯剰鍖虹敱 diff 鍐冲畾锛屼笉鍐嶆槸鏁村睆銆?*/
int page_tick(page_t *p, double now_ms)
{
    if(!p) return 0;
    int need = 0;
    bool msg  = false;

    /* 闃舵49锛氬厛鎺掔┖鏈〉鐨勮法甯ф秷鎭紝鍐嶆帹鏈〉瀹氭椂鍣紝鏈€鍚庨€掑綊瀛愬抚銆?     * 娑堟伅闃熷垪鍙湪椤甸潰灞傦紝JS 灞備笉鐩存帴鏀瑰彟涓€涓?realm銆?*/
    for(int i = 0; i < 64 && !p->inbox.empty(); ++i)
    {
        frame_message m = std::move(p->inbox.front());
        p->inbox.erase(p->inbox.begin());
        if(p->js)
        {
            mini_ele::js_deliver_frame_message(p->js, m.json.c_str(), m.origin.c_str(), m.source_id.c_str());
            /* 涓嶈兘鍦ㄨ繖閲?js_take_dirty锛氬畠浼氭妸鑴忔爣璁版竻鎺夛紝绋嶅悗 rebuild_if_dirty 鍐嶅彇灏?             * 鎷夸笉鍒帮紝璺ㄥ抚娑堟伅閲屾敼鐨?DOM 姘歌繙涓嶄細閲嶅缓锛堥樁娈?9 瀹炴祴锛夈€備氦缁?rebuild 鍘绘秷璐广€?*/
            p->dirty = 1;
            need = 1;
            msg  = true;
        }
    }

    if(p->js)
    {
        /* 闃舵16锛氭寜閿幓閲嶆爣璁板彧鍦?涓€娆℃寜閿?鍐呮湁鎰忎箟銆俆EXT_INPUT 涓?keydown 鎬诲湪鍚屼竴鎵逛簨浠堕噷锛?         * 鍒颁笅涓€甯ц繕娌¤娑堣垂鎺夊氨鏄繃鏈熺殑鈥斺€旂暀鐫€浼氳鍚炴帀鍚庨潰鐨勮緭鍏ユ硶瀛楃銆?*/
        p->edit_key_char = 0;
        /* 闃舵24 璇婃柇锛氫竴娆?tick 閲岀殑鑴氭湰鎵ц鏈€澶氱粰 6 绉掞紝瓒呬簡鐢?QuickJS 鎶涘紓甯镐腑鏂紝
         * 鍏嶅緱鏁磋繘绋嬫寕姝诲彧鑳界瓑澶栭儴鏉€锛圵EBGLANCE_DIAG 娌″紑鏃惰繖琛屾槸绌烘搷浣滐級銆?*/
        mini_ele::js_diag_arm(6000.0);
        auto tick_t0 = std::chrono::steady_clock::now();
        bool ran = mini_ele::js_tick(p->js, now_ms) > 0;
        auto tick_t1 = std::chrono::steady_clock::now();
        /* 闃舵14锛氳剼鏈病璺戜篃瑕佺湅鐢诲竷鈥斺€旈〉闈㈠彲鑳藉湪鍒锛堟瘮濡?load 涔嬪悗鐨勪竴娆＄粯鍒躲€?         * 鎴栬€呬笂涓€甯ц创鍥炬椂鐢诲竷鍙堝彉浜嗭級鐣欎笅 canvas_pending銆傝繖鏃惰繑鍥?1 璁╄皟鐢ㄦ柟閲嶇粯锛?         * 鐪熸瑕佷笉瑕侀噸寤烘覆鏌撴爲浠嶇敱 dirty 璇翠簡绠楋紙rebuild_if_dirty 閲岃嚜宸卞垽鏂級銆?*/
        if(ran || msg || p->canvas_pending)
        {
            /* 鐢诲竷鍐呭姣忓抚閮藉湪鍙橈紝鑰岃剰鍖虹煩褰㈡槸鎸夊厓绱犵洅瀛愮畻鐨勶紱鐢诲竷鐩掑瓙鎷夸笉鍒版椂
             * 灞€閮ㄩ噸缁樼殑瑁佸壀浼氭妸璐村浘瑁佹帀銆傛湁鐢诲竷寰呰创灏辩洿鎺ヨ蛋鏁村睆璺緞銆?*/
            if(p->canvas_pending) p->dirty_full = 1;
            /* 闃舵17 绗崄涓冪墖锛氫笉瑕佸啀鎷?p->dirty锛堥噸缁樿剰鍖猴級褰撻噸寤哄墠鎻愩€俁eact/Ant 鐨?DOM
             * 鎻愪氦鍙戠敓鍦ㄥ井浠诲姟/瀹氭椂鍣ㄩ噷锛宍js_tick` 璺戝畬鏃?p->dirty 鍙兘杩樻槸 0锛岃€?JS 渚?             * dirty 宸茬粡绔嬭捣鏉ヤ簡锛涚敤 p->dirty 鎸′竴閬撳氨浼氭妸杩欐閲嶅缓楗挎帀锛岄〉闈㈠仠鍦ㄦ棫娓叉煋鏍戯紝
             * 涔嬪悗閲忓埌鐨勬寜閽?鍗＄墖鍑犱綍鍏ㄦ槸 0銆佺偣鍑讳篃鍛戒腑涓嶅埌銆傚璺戝嚑杞槸涓轰簡璁┿€岄噸寤烘湰韬?             * 鍙堣Е鍙戜簡涓嬩竴鎵瑰井浠诲姟銆嶄篃鑳借惤鍦帮紝涓婇檺闃叉椤甸潰鑷縺銆?*/
            for(int i = 0; i < 4 && rebuild_if_dirty(p); i++) need = 1;
            if(p->canvas_pending) need = 1;
        }
        if(std::getenv("WEBGLANCE_FRAME_STATS"))
        {
            auto tick_t2 = std::chrono::steady_clock::now();
            std::fprintf(stderr, "[tick-split] js=%.1fms rebuild=%.1fms\n",
                         std::chrono::duration<double, std::milli>(tick_t1 - tick_t0).count(),
                         std::chrono::duration<double, std::milli>(tick_t2 - tick_t1).count());
            if(std::getenv("WEBGLANCE_JS_SPLIT"))
                mini_ele::webgl_api_stats_report(
                    std::chrono::duration<double, std::milli>(tick_t1 - tick_t0).count());
        }
        else
        {
            /* 闃舵50锛氬涓?`webglance_eval` 鐩存帴鏀?DOM 鏃?JS 渚ц剰鏍囪宸茬粡绔嬭捣鏉ワ紝
             * 浣嗚繖涓€鍒讳笉涓€瀹氭湁瀹氭椂鍣ㄥ湪璺戯紝`js_tick` 鍙兘杩斿洖 0銆備笉鑳借鍔ㄦ€佸鍒?             * iframe 绛夊埌涓嬩竴娆¤剼鏈椿鍔ㄦ墠鐢熸晥锛屾墍浠ヨ繖閲屽啀鎺竴娆★紱鏃犺剰鏍囪鏃堕浂鎴愭湰銆?*/
            if(rebuild_if_dirty(p)) need = 1;
        }
    }

    for(auto &f : p->frames)
        if(f->child && page_tick(f->child, now_ms))
        {
            dirty_frame(p, f.get());
            need = 1;
        }
    return need;
}

/* 闃舵7锛氭祴璇曠敤鍙鎺ュ彛鈥斺€斿彇鏌愪釜 id 鍏冪礌鐨?textContent銆? * 鍙粰鑷鐢紙`--selftest-js`锛夛紝浜у搧璺緞涓嶄緷璧栧畠銆?*/
int page_element_text(page_t *p, const char *id, char *out, int cap)
{
    if(!p || !p->js || !id || !out || cap <= 0) return 0;
    return mini_ele::js_text_of(p->js, id, out, cap) ? 1 : 0;
}

int page_cursor(page_t *p)
{
    if(!p || !p->cont) return 0;
    const std::string &c = p->cont->cursor;
    if(c == "pointer") return 1;
    if(c == "text") return 2;
    return 0;
}

/* 璇婃柇鐢細QuickJS 鍒嗛厤鍣ㄥ綋鍓嶅崰鐢紙--churn 閲屾瘡 200 甯ф墦涓€琛岋級銆? * 浜у搧璺緞涓嶈皟锛屽瓨鍦ㄧ殑鍞竴鐞嗙敱鏄?鎶婂唴瀛樺闀垮垎鎴?JS 鍫嗕笌 C++ 渚т袱鍗?銆?*/
size_t page_js_memory(page_t *p)
{
    if(!p || !p->js) return 0;
    return mini_ele::js_memory_bytes(p->js);
}

int page_eval(page_t *p, const char *code, char *out, int out_cap, char *err, int err_cap)
{
    if(!p || !p->js || !code || !code[0])
    {
        if(err && err_cap > 0) std::snprintf(err, (size_t) err_cap, "page or script is empty");
        return -1;
    }
    return mini_ele::js_eval_global_capture(p->js, code, std::strlen(code), "host-eval", out, out_cap, err, err_cap)
           ? 0
           : -1;
}

int page_console_count(page_t *p)
{
    if(!p || !p->js) return 0;
    return mini_ele::js_console_count(p->js);
}

int page_console_line(page_t *p, int idx, char *out, int cap, int *level)
{
    if(!p || !p->js) return 0;
    return mini_ele::js_console_line(p->js, idx, out, cap, level);
}

void page_console_clear(page_t *p)
{
    if(p && p->js) mini_ele::js_console_clear(p->js);
}

void page_console_push(page_t *p, const char *text, int level)
{
    if(p && p->js) mini_ele::js_console_push(p->js, level, text);
}

unsigned page_console_version(page_t *p)
{
    return (p && p->js) ? mini_ele::js_console_version(p->js) : 0;
}

/* ---------------------------------------------------------------- 闃舵24锛欵ruda DevTools
 *
 * 褰㈡€侊細**鎯版€ф敞鍏?*銆傞〉闈㈠姞杞芥椂涓嶇瀹冿紝绗竴娆℃寜 F12锛堟垨 --devtools锛夋墠鎶婂唴宓岀殑 eruda.js
 * 姹傚€艰繘椤甸潰鍏ㄥ眬锛岀劧鍚?init锛涗箣鍚庡啀鎸?F12 鍙皟 show()/hide()銆? * 涓轰粈涔堟儼鎬э細eruda 鑷韩瑕佸缓涓€妫靛嚑鐧捐妭鐐圭殑闈㈡澘鏍戯紝杩樿璺?MutationObserver锛? * 娌′汉瑕?DevTools 鐨勯〉闈笉璇ヤ粯杩欑瑪閽憋紙鎵撳紑閫熷害銆佸唴瀛樸€佷互鍙婄粰寮曟搸澶氬帇涓€澶勫吋瀹归潰锛夈€? *
 * 宸茬煡杈圭晫锛堝啓杩?ADMISSION锛夛細eruda 渚濊禆鐨?API 閲?CSS.supports 涓€寰?false銆? * screen 浠ヨ鍙ｈ繎浼笺€乄ebSocket 杩炴帴鍗冲け璐モ€斺€旈兘鏄瘹瀹為檷绾э紝闈㈡澘鏈韩鍙敤銆? */
static bool devtools_eval(page_t *p, const char *code, const char *name)
{
    return mini_ele::js_eval_global(p->js, code, std::strlen(code), name);
}

/* 鎶?eruda.js 娉ㄥ叆椤甸潰骞?init銆傛垚鍔熻繑鍥?true锛堟鏃堕潰鏉垮凡 show锛夈€?*/
static bool devtools_inject(page_t *p)
{
    if(!p || !p->js || p->degraded) return false;
    size_t               len = 0;
    const unsigned char *src = mini_ele::eruda_js_bytes(&len);
    if(!src || len == 0)
    {
        std::fprintf(stderr, "[devtools] 鍐呭祵 eruda.js 涓虹┖锛孌evTools 涓嶅彲鐢╘n");
        return false;
    }
    if(!mini_ele::js_eval_global(p->js, reinterpret_cast<const char *>(src), len, "vendor/eruda.js"))
    {
        std::fprintf(stderr, "[devtools] eruda.js 姹傚€煎け璐ワ紝DevTools 涓嶅彲鐢╘n");
        return false;
    }
    /* displaySize 鏄惧紡缁?80锛歟ruda 鐨勯厤缃細浠?localStorage['eruda-dev-tools'] 璇诲洖鏃у€硷紝
     * 鏃╂湡鎺㈤拡寰€閲屽啓杩?displaySize:0锛岃剰鍊间細璁╅潰鏉块珮搴︾畻鎴?0锛堥樁娈?4 鎺掗殰韪╄繃锛夈€?*/
    static const char kInit[] =
        "(function(){"
        "if(typeof eruda==='undefined'||!eruda)return;"
        "try{eruda.init({defaults:{displaySize:80}});eruda.show();}catch(e){console.error('[devtools] '+e);}"
        "})();";
    if(!devtools_eval(p, kInit, "<devtools-init>"))
    {
        std::fprintf(stderr, "[devtools] eruda.init 澶辫触锛孌evTools 涓嶅彲鐢╘n");
        return false;
    }
    p->devtools_injected = 1;
    p->devtools_visible  = 1;
    /* init 浼氫竴鍙ｆ皵寤烘爲锛岃繖閲屽厛鎶婇噸寤鸿窇鎺夛紝鍏嶅緱璋冪敤鏂规嬁鍒?闈㈡澘杩樻病杩涙覆鏌撴爲"鐨勪竴甯с€?*/
    for(int i = 0; i < 4 && rebuild_if_dirty(p); i++) { }
    page_invalidate(p);
    std::fprintf(stderr, "[devtools] eruda 宸叉敞鍏ワ紙%zu 瀛楄妭锛塡n", len);
    return true;
}

int page_devtools_toggle(page_t *p)
{
    if(!p) return 0;
    /* 绗竴娆℃寜 F12 鍙礋璐ｆ敞鍏ワ細inject 鍐呴儴宸茬粡 init + show 杩囦簡锛?     * 杩欓噷涓嶈兘鍐嶇炕涓€娆＄姸鎬侊紙鍚﹀垯"鎸?F12 鎵撳紑"瀹為檯鎵ц鎴?show 鍐?hide锛岄潰鏉夸竴闂氨鏀惰捣鏉ワ級銆?*/
    if(!p->devtools_injected)
    {
        if(!devtools_inject(p)) return 0;
        return p->devtools_visible;
    }
    p->devtools_visible = !p->devtools_visible;
    static const char kShow[] = "(function(){if(window.eruda){eruda.show();}})();";
    static const char kHide[] = "(function(){if(window.eruda){eruda.hide();}})();";
    devtools_eval(p, p->devtools_visible ? kShow : kHide, "<devtools-toggle>");
    for(int i = 0; i < 4 && rebuild_if_dirty(p); i++) { }
    page_invalidate(p);
    std::fprintf(stderr, "[devtools] Eruda 闈㈡澘 %s\n", p->devtools_visible ? "鎵撳紑" : "鍏抽棴");
    return p->devtools_visible;
}

int page_devtools_show(page_t *p)
{
    if(!p) return 0;
    if(!p->devtools_injected && !devtools_inject(p)) return 0;
    if(!p->devtools_visible)
    {
        p->devtools_visible = 1;
        devtools_eval(p, "(function(){if(window.eruda){eruda.show();}})();", "<devtools-show>");
        for(int i = 0; i < 4 && rebuild_if_dirty(p); i++) { }
        page_invalidate(p);
    }
    return p->devtools_visible;
}

int page_devtools_hide(page_t *p)
{
    if(!p || !p->devtools_injected || !p->devtools_visible) return 0;
    p->devtools_visible = 0;
    devtools_eval(p, "(function(){if(window.eruda){eruda.hide();}})();", "<devtools-hide>");
    for(int i = 0; i < 4 && rebuild_if_dirty(p); i++) { }
    page_invalidate(p);
    return p->devtools_visible;
}

/* 璇婃柇鐢細涓嶅仛浠讳綍 JS/浜嬩欢锛岀函绮?寤烘爲 + render + 涓㈡棫鏍?閲嶅 N 娆°€? * 鐢ㄦ潵鎶婇噸寤洪摼鐨勬垚鏈拰 JS銆乨iff銆佺粯鍒跺交搴曞垎寮€閲忋€?*/
int page_rebuild_bench(page_t *p, int n)
{
    if(!p || !p->lex || !p->cont) return 0;
    for(int i = 0; i < n; ++i)
    {
        litehtml::document::ptr d =
            mini_ele::lexbor_build_document(p->lex, p->cont, litehtml::master_css, {}, &p->map,
                                            p->cont->base_dir);
        if(!d) return i;
        p->doc = d; /* 鏃х殑鍦ㄨ繖閲屾帀 refcount */
        p->doc->render((pixel_t) p->width);
    }
    return n;
}

/* 璇婃柇鐢細鍙缓鏍戜笉 render锛岀増鏈悓涓?*/
int page_build_only_bench(page_t *p, int n)
{
    if(!p || !p->lex || !p->cont) return 0;
    for(int i = 0; i < n; ++i)
    {
        litehtml::document::ptr d =
            mini_ele::lexbor_build_document(p->lex, p->cont, litehtml::master_css, {}, &p->map,
                                            p->cont->base_dir);
        if(!d) return i;
        p->doc = d;
    }
    return n;
}

size_t page_element_count(page_t *p)
{
    if(!p) return 0;
    return p->map.size();
}

/* R18锛歀exbor 瑙ｆ瀽澶辫触鍥為€€ gumbo 鍚庯紝鑴氭湰涓庝簨浠堕兘涓嶅彲鐢ㄣ€傜敾闈㈤《閮ㄧ敾涓€鏉℃彁绀烘潯锛? * 璁╀汉涓€鐪肩湅鍑?杩欐槸闄嶇骇妯″紡"锛岃€屼笉鏄妸"鐐逛笉鍔?褰撴垚浜嬩欢绯荤粺鐨?bug銆? * 鎻愮ず鏉＄敾鍦ㄦ枃妗ｄ箣涓娿€佷笉鍙備笌甯冨眬涓庡懡涓祴璇曪紙浣嶇疆鍥哄畾锛屼笉闅忔粴鍔ㄧЩ鍔級銆?*/
static void draw_degraded_banner(page *p, render_ctx_t *ctx, int width)
{
    if(!p || !p->degraded || !ctx || !p->cont) return;

    const int h = 30;
    render_fill_rect(ctx, 0, 0, width, h, MKE_RGB(0xB0, 0x4A, 0x00));

    render_font_t *f = p->cont->font_for("Microsoft YaHei", 13, 0);
    if(!f) return;

    render_font_metrics m;
    render_font_get_metrics(f, &m);
    int baseline = (h - m.height) / 2 + m.ascent;
    if(baseline < m.ascent) baseline = m.ascent;
    render_draw_text(ctx, f, "闄嶇骇妯″紡锛歀exbor 瑙ｆ瀽澶辫触锛屽凡鍥為€€ gumbo 瑙ｆ瀽鍣紝鑴氭湰涓庝簨浠朵笉鍙敤", 10, baseline,
                     0xFFFFFFFFu);
}

/* 闃舵14锛氭妸姣忎釜 canvas 鐨勫綋鍓嶄綅鍥捐创鍥為〉闈€? * 椤哄簭鏀惧湪 doc->draw 涔嬪悗銆佺紪杈戝厜鏍囦笌闄嶇骇鏉′箣鍓嶏細鐢诲竷鏄唴瀹圭殑涓€閮ㄥ垎锛? * 鍏夋爣鍜屾彁绀烘潯蹇呴』鍘嬪湪瀹冧笂闈€傚潗鏍囨槸鏂囨。鍧愭爣鍑忔粴鍔ㄥ亸绉伙紙鍜?draw_edit_caret 鍚屽彛寰勶級銆? * 浣嶅浘鎸?version 鎳掕锛坈anvas_pixels 鍐呴儴缂撳瓨锛夛紝鎵€浠ユ病鏈夊彉鍖栫殑鐢诲竷涓嶄細閲嶅 get_image_data銆?*/
static void draw_canvases(page *p, render_ctx_t *ctx, std::vector<litehtml::position> *out_boxes = nullptr)
{
    if(!p || !p->doc || !ctx || !p->lex) return;
    if(std::getenv("WEBGLANCE_NO_CANVAS_BLIT")) return;

    const int n = mini_ele::canvas_count();
    const bool dbg = std::getenv("WEBGLANCE_DEBUG_CANVAS") != nullptr;
    if(dbg) std::fprintf(stderr, "[canvas-box] count=%d\n", n);
    /* canvas 鏄暣鍧椾綅鍥撅紝涓嶈琚笂涓€娆＄粯鍒舵畫鐣欑殑瑁佸壀灞傞檺鍒讹紱鍏堝浣嶅埌鏁村潡鐢诲竷銆?*/
    render_reset_clip(ctx);
    if(n)    for(int i = 0; i < n; ++i)
    {
        lxb_dom_node_t        *cnode = nullptr;
        mini_ele::canvas_entry *e     = mini_ele::canvas_at((size_t) i, &cnode);
        if(!e || !cnode)
        {
            continue;
        }
        if(e->doc != p->lex)
        {
            continue;
        }
        if(false)
        {
            /* WebGL canvas 褰?GL 鍚堟垚灞傜敾锛堥〉闈笂璐寸殑閭ｅ紶鏄┖鐨?2D 鑳屾澘锛?             * 璐翠笂鍘荤瓑浜庣敤涓€鍧椾笉閫忔槑鐨勯粦鐩栦綇鏁村睆锛夈€傝繖閲屼粛鐒剁櫥璁板畠鐨勫睆骞曠洅锛?             * 濂借涓婂眰鎶婂帇鍦ㄧ敾甯冧笂鐨勬诞鍔ㄩ潰鏉胯ˉ鐢诲洖鏉ャ€?*/
            if(dbg) std::fprintf(stderr, "[canvas-box] %d webgl canvas, skip blit\n", i);
            if(out_boxes)
            {
                litehtml::position   gb((litehtml::pixel_t) 0, (litehtml::pixel_t) 0,
                                        (litehtml::pixel_t) 0, (litehtml::pixel_t) 0);
                litehtml::element   *gel = mini_ele::lexbor_element_for_node(p->map, cnode);
                std::shared_ptr<render_item> gri = gel ? gel->get_render_item() : nullptr;
                if(gri) gb = gri->get_placement();
                if((float) gb.width <= 0.0f || (float) gb.height <= 0.0f)
                {
                    gb.x      = 0;
                    gb.y      = 0;
                    gb.width  = (litehtml::pixel_t) e->w;
                    gb.height = (litehtml::pixel_t) e->h;
                }
                gb.y -= (litehtml::pixel_t) p->scroll_y;
                out_boxes->push_back(gb);
            }
            continue;
        }

        litehtml::element *el = mini_ele::lexbor_element_for_node(p->map, cnode);
        if(!el)
        {
            if(dbg) std::fprintf(stderr, "[canvas-box] %d no element\n", i);
            continue;
        }
        std::shared_ptr<render_item> ri = el->get_render_item();
        if(!ri)
        {
            if(dbg) std::fprintf(stderr, "[canvas-box] %d no render item\n", i);
            continue;
        }

        /* 鐢?get_placement()锛堟枃妗ｅ潗鏍囷級鑰屼笉鏄?pos()锛歭itehtml 瀵规病鏈夊唴閮ㄧ洅瀛愮殑鍏冪礌
         * 锛坈anvas 閫€鍖栨垚鏅€氬潡鐩掞級pos() 浜ゅ洖鐨勬槸"涓婁竴涓洅瀛愮殑浣嶇疆"锛屼笁鍧楃敾甯冧細鎷垮埌鍚屼竴缁?         * 鍧愭爣锛堝疄娴?1,23锛夈€俫et_placement() 鏄粷瀵逛綅缃紝鍜屽厓绱犲嚑浣?API 閲?offsetLeft/Top 鍚屾簮銆?*/
        const position &box = ri->get_placement();
        int box_x = (int) box.x, box_y = (int) box.y - p->scroll_y;
        int box_w = (int) box.width, box_h = (int) box.height;
        bool zero_box = (float) box.width <= 0.0f || (float) box.height <= 0.0f;
        if(zero_box && dbg) std::fprintf(stderr, "[canvas-box] %d zero box %d,%d %dx%d\n", i,
                                         (int) box.x, (int) box.y, (int) box.width, (int) box.height);
        int                  sw = 0, sh = 0;
        const unsigned char *sp = mini_ele::canvas_pixels(e, &sw, &sh);
        if(!sp)
        {
            if(dbg) std::fprintf(stderr, "[canvas-box] %d no pixels\n", i);
            continue;
        }
        if(zero_box)
        {
            /* 甯冨眬娌＄粰 canvas 鐩掑瓙鏃讹紙litehtml 涓嶆妸 canvas 褰撴浛鎹㈠厓绱犳帓锛屽疄娴?hello-webgl
             * 杩欑被椤甸潰鎷垮埌 0x0锛夛紝娴忚鍣ㄨ涔夋槸"canvas 鏄浐鏈夊昂瀵哥殑鏇挎崲鍏冪礌"鈥斺€斿昂瀵稿氨鏄?             * width/height 灞炴€с€備箣鍓嶈繖閲屾棤鏉′欢閫€鍥炵埗瀹瑰櫒鐩掞紝浜庢槸 500脳500 鐨勭敾甯冭鍘嬫垚
             * 684脳48 鐨勪竴鏉℃í甯︼紙鏁村睆鍐呭鍙墿鏈€涓婇潰涓€鏉★級銆?             * 浣嗙埗鐩掓湁鏃舵墠绗﹀悎娴忚鍣ㄧ粨鏋滐紙aquarium 鏄?width/height:100%锛岀埗鐩?684脳528 鎵嶅锛?             * 鐢?400脳300 鐨勫睘鎬у€煎弽鑰屾妸鐢诲竷缂╁皬锛夈€傚垽鎹細鐖剁洅闈㈢Н涓嶅埌灞炴€ч潰绉叚鎴愭椂鎵嶇畻
             * "瑁呬笉涓?锛屾敼鐢ㄥ浐鏈夊昂瀵革紱鍚﹀垯浠嶆寜鐖剁洅璐淬€傚睘鎬т笉鏄函鏁板瓧锛坵idth:100%锛夋椂鍚岀悊鎸夌埗鐩掋€?*/
            int  aw = 0, ah = 0;
            bool attr_size = false;
            {
                std::string ws = frame_attr(cnode, "width");
                std::string hs = frame_attr(cnode, "height");
                if(!ws.empty() && !hs.empty() && ws.find('%') == std::string::npos &&
                   hs.find('%') == std::string::npos)
                {
                    aw = std::atoi(ws.c_str());
                    ah = std::atoi(hs.c_str());
                    attr_size = (aw > 0 && ah > 0);
                }
            }
            int px = 0, py = 0, pw = 0, phh = 0;
            if(litehtml::element *par = el->parent().get())
            {
                if(std::shared_ptr<render_item> pri = par->get_render_item())
                {
                    const position &pb = pri->get_placement();
                    if((int) pb.width > 0 && (int) pb.height > 0)
                    {
                        px  = (int) pb.x;
                        py  = (int) pb.y - p->scroll_y;
                        pw  = (int) pb.width;
                        phh = (int) pb.height;
                    }
                }
            }
            bool use_attr = false;
            /* If the canvas declares CSS width/height (typically style="width:100%;height:100%"),
             * the browser scales the drawing buffer into the CSS box instead of blitting it 1:1
             * at attribute size. fishtank's 1024x1024 canvas was being laid out at attribute size,
             * so only the top-left 700x560 slice was visible (sand fell outside the viewport). */
            bool css_sized = !el->css().get_width().is_predefined() ||
                             !el->css().get_height().is_predefined();
            if(attr_size && css_sized && pw > 0 && phh > 0)
            {
                box_w = pw;
                box_h = phh;
            }
            else if(attr_size)
            {
                if(pw <= 0 || phh <= 0) use_attr = true;
                else if((long long) pw * phh * 10 < (long long) aw * ah * 6) use_attr = true;
            }
            if(use_attr)
            {
                box_w = aw;
                box_h = ah;
            }
            else if(pw > 0 && phh > 0)
            {
                box_x = px;
                box_y = py;
                box_w = pw;
                box_h = phh;
            }
            else
            {
                box_x = 0;
                box_y = -p->scroll_y;
                box_w = sw;
                box_h = sh;
            }
        }
        if(dbg) std::fprintf(stderr, "[canvas-box] %d blit %d,%d %dx%d src %dx%d op=%.2f\n", i, box_x,
                             box_y, box_w, box_h, sw, sh, (double) el->css().get_effective_opacity());

        if(dbg)
        {
            const unsigned char *mid = sp + ((size_t) (sh / 2) * sw + sw / 2) * 4;
            std::fprintf(stderr, "[canvas-box] %d src mid=%d,%d,%d,%d\n", i, (int) mid[0], (int) mid[1],
                         (int) mid[2], (int) mid[3]);
            /* sample a few extra spots: lower-left quadrant shows up as a black hole on some pages */
            const size_t probes[4][2] = {
                {(size_t) sw / 4, (size_t) sh * 3 / 4},
                {(size_t) sw * 3 / 4, (size_t) sh / 4},
                {(size_t) sw / 4, (size_t) sh / 4},
                {(size_t) sw * 3 / 4, (size_t) sh * 3 / 4}};
            for(int pi = 0; pi < 4; ++pi)
            {
                size_t at = (probes[pi][1] * (size_t) sw + probes[pi][0]) * 4;
                if(at + 3 >= (size_t) sw * (size_t) sh * 4) continue;
                std::fprintf(stderr, "[canvas-box] %d probe@%zu,%zu=%d,%d,%d,%d\n", i, probes[pi][0],
                             probes[pi][1], (int) sp[at], (int) sp[at + 1], (int) sp[at + 2],
                             (int) sp[at + 3]);
            }
        }

        render_blit_rgba(ctx, sp, sw, sh, box_x, box_y, box_w, box_h,
                         el->css().get_effective_opacity());
        if(dbg)
        {
            unsigned char q[4] = {0, 0, 0, 0};
            render_debug_get_px(ctx, box_x + box_w / 2, box_y + box_h / 2, q);
            std::fprintf(stderr, "[canvas-box] %d after blit px=%d,%d,%d,%d\n", i, (int) q[0],
                         (int) q[1], (int) q[2], (int) q[3]);
        }
        if(out_boxes)
        {
            litehtml::position vb;
            vb.x      = (litehtml::pixel_t) box_x;
            vb.y      = (litehtml::pixel_t) box_y;
            vb.width  = (litehtml::pixel_t) box_w;
            vb.height = (litehtml::pixel_t) box_h;
            out_boxes->push_back(vb);
        }
    }
}

/* litehtml 瀵逛竴閮ㄥ垎缁濆瀹氫綅瀹瑰櫒锛堝吀鍨嬩緥瀛愶細鐖剁骇鍐欐垚 display:table 鐨勯偅绫婚〉闈級
 * 鏍规湰涓嶇粰鐩掞細render item 鐨?placement 涓€鐩?0x0锛屼簬鏄鍣ㄧ殑 background / border-radius
 * 姘歌繙涓嶄細琚敾锛屽鍣ㄤ篃娌℃硶鍏呭綋鈥滈噸缁樿鍓尯鈥濄€傝繖閲岀敤瀹冪殑瀛愭爲鐩掑苟闆嗚ˉ鍑哄鍣ㄧ洅锛? * 鍙ˉ鍑犱綍銆佷笉鏀归〉闈㈢殑鏍峰紡璇箟銆?*/
static void panel_union_box(litehtml::element *el, litehtml::position &acc, bool &has, int depth)
{
    if(!el || depth > 4) return;
    for(const auto &child : el->children())
    {
        litehtml::element *ce = child.get();
        if(!ce || ce->css().get_display() == litehtml::display_none) continue;
        std::shared_ptr<litehtml::render_item> ri = ce->get_render_item();
        if(ri)
        {
            litehtml::position b = ri->get_placement();
            if(b.width > (litehtml::pixel_t) 0 && b.height > (litehtml::pixel_t) 0)
            {
                if(!has) { acc = b; has = true; }
                else
                {
                    litehtml::pixel_t x0 = std::min(acc.x, b.x);
                    litehtml::pixel_t y0 = std::min(acc.y, b.y);
                    litehtml::pixel_t x1 = std::max(acc.x + acc.width, b.x + b.width);
                    litehtml::pixel_t y1 = std::max(acc.y + acc.height, b.y + b.height);
                    acc.x      = x0;
                    acc.y      = y0;
                    acc.width  = x1 - x0;
                    acc.height = y1 - y0;
                }
            }
        }
        panel_union_box(ce, acc, has, depth + 1);
    }
}

/* canvas 浣嶅浘鏄湪 doc->draw 涔嬪悗鏁村潡璐翠笂鍘荤殑锛屼簬鏄彔鍦ㄧ敾甯冧笂鏂圭殑娴姩闈㈡澘
 * 锛堥〉闈㈠父瑙佺殑鈥滃彸涓婅鎺у埗闈㈡澘 / 宸︿笂瑙掔姸鎬佹潯鈥濓級浼氳鏁村潡鐩栨帀銆? * 杩欓噷鎶婁笌鐢诲竷鐩镐氦鐨勫畾浣嶅厓绱狅紙absolute/fixed 鎴栧甫 z-index锛夋寜鏂囨。椤哄簭鍐嶇敾涓€閬嶏紝
 * 浠嶇劧浜ょ粰 litehtml 鑷繁鐢伙紝鍙妸瑁佸壀缂╁埌杩欎簺鐩掑瓙鍐咃紝闈㈡澘鐨勫簳鑹层€佹枃瀛椼€佸渾瑙掗兘鍥炴潵浜嗐€?*/
static void redraw_canvas_overlays(page *p, render_ctx_t *ctx,
                                   const std::vector<litehtml::position> &canvas_boxes)
{
    if(!p || !p->doc || !ctx || canvas_boxes.empty()) return;
    if(std::getenv("WEBGLANCE_NO_OVERLAY")) return;
    std::vector<litehtml::position> picked;
    for(const auto &kv : p->map)
    {
        litehtml::element *el = kv.first;
        if(!el) continue;
        litehtml::element_position epos = el->css().get_position();
        int z = el->css().get_z_index();
        if(std::getenv("WEBGLANCE_DEBUG_PANEL") && std::strcmp(el->get_attr("id", ""), "uiContainer") == 0)
        {
            static int s_disp = -1, s_bw = -1;
            std::shared_ptr<litehtml::render_item> ri0 = el->get_render_item();
            litehtml::position b0 = ri0 ? ri0->get_placement() : litehtml::position();
            int disp0 = (int) el->css().get_display();
            if(disp0 != s_disp || (int) b0.width != s_bw)
            {
                s_disp = disp0;
                s_bw = (int) b0.width;
                litehtml::position p0 = ri0 ? ri0->pos() : litehtml::position();
                std::fprintf(stderr, "[uic0] pos=%d z=%d box=%.0f,%.0f %.0fx%.0f cbox=%.0f,%.0f %.0fx%.0f\n",
                             (int) epos, z, (double) b0.x, (double) b0.y, (double) b0.width,
                             (double) b0.height, (double) p0.x, (double) p0.y, (double) p0.width,
                             (double) p0.height);
                litehtml::element *par = el->parent().get();
                litehtml::position pb;
                if(par && par->get_render_item()) pb = par->get_render_item()->get_placement();
                std::fprintf(stderr, "[uic1] parent=%s cls=%s pbox=%.0f,%.0f %.0fx%.0f ppos=%d pdisp=%d "
                                     "css_w=%d css_right=%d css_top=%d disp=%d\n",
                             par ? par->get_attr("id", "") : "(null)",
                             par ? par->get_attr("class", "") : "",
                             (double) pb.x, (double) pb.y, (double) pb.width, (double) pb.height,
                             par ? (int) par->css().get_position() : -1,
                             par ? (int) par->css().get_display() : -1,
                             (int) el->css().get_width().is_predefined(),
                             (int) el->css().get_offsets().right.is_predefined(),
                             (int) el->css().get_offsets().top.is_predefined(),
                             (int) el->css().get_display());
            }
        }
        if(epos != litehtml::element_position_absolute &&
           epos != litehtml::element_position_fixed && z <= 0)
            continue;
        std::shared_ptr<litehtml::render_item> ri = el->get_render_item();
        if(!ri) continue;
        litehtml::position box = ri->get_placement();
        box.y -= (litehtml::pixel_t) p->scroll_y;
        if(std::getenv("WEBGLANCE_DEBUG_PANEL") && std::strcmp(el->get_attr("id", ""), "uiContainer") == 0)
        {
            static int s_uic = 0;
            if(s_uic++ < 12)
                std::fprintf(stderr, "[uic] pos=%d z=%d box=%.0f,%.0f %.0fx%.0f pad=%.0f,%.0f\n",
                             (int) epos, z, (double) box.x, (double) box.y, (double) box.width,
                             (double) box.height, (double) ri->get_paddings().left,
                             (double) ri->get_paddings().top);
        }
        if(box.width <= (litehtml::pixel_t) 0 || box.height <= (litehtml::pixel_t) 0) continue;
        bool overlap = false;
        for(const auto &cb : canvas_boxes)
        {
            if(box.x >= cb.x + cb.width || box.x + box.width <= cb.x ||
               box.y >= cb.y + cb.height || box.y + box.height <= cb.y)
                continue;
            overlap = true;
            break;
        }
        if(!overlap) continue;
        bool contained = false;
        for(const auto &q : picked)
            if(box.x >= q.x && box.y >= q.y && box.x + box.width <= q.x + q.width &&
               box.y + box.height <= q.y + q.height)
            {
                contained = true;
                break;
            }
        if(std::getenv("WEBGLANCE_DEBUG_PANEL"))
        {
            static int s_p = 0;
            if(s_p++ < 24)
                std::fprintf(stderr, "[panel] el=%p pos=%d z=%d box=%.0f,%.0f %.0fx%.0f id=%s cls=%s\n",
                             (void *) el, (int) epos, z, (double) box.x, (double) box.y,
                             (double) box.width, (double) box.height,
                             el->get_attr("id", ""), el->get_attr("class", ""));
        }
        if(!contained) picked.push_back(box);
    }
    for(auto &r : picked)
    {
        if(std::getenv("WEBGLANCE_DEBUG_OVERLAY"))
            std::fprintf(stderr, "[overlay] rect=%d,%d %dx%d canvas=%d,%d %dx%d\n",
                         (int) r.x, (int) r.y, (int) r.width, (int) r.height,
                         (int) canvas_boxes[0].x, (int) canvas_boxes[0].y,
                         (int) canvas_boxes[0].width, (int) canvas_boxes[0].height);
        /* litehtml 鐨?doc->draw 鍙敤 rect 鍓旈櫎鍏冪礌銆佷笉璁剧疆缁樺埗瑁佸壀锛屾墍浠ヨ繖閲屽繀椤昏嚜宸?         * 鎶婅鍓缉鍒伴潰鏉跨洅瀛愬唴锛屽惁鍒欓噸缁樹細鍦ㄦ暣鍧楃敾甯冧笂鎶婇〉闈㈣儗鏅啀鍒蜂竴閬嶏紙鐢婚潰鍏ㄩ粦锛夈€?*/
        render_push_clip(ctx, (int) r.x, (int) r.y, (int) r.width, (int) r.height);
        p->doc->draw((uint_ptr) ctx, 0, 0, &r);
        render_pop_clip(ctx);
    }
}
/* 闃舵17 绗簩鍗佸叚鐗囷細鍐呰仈 SVG 鍥炬爣銆? *
 * litehtml 涓嶇敾 `<svg>`锛孍lement Plus / pure-admin 鐨勮彍鍗曘€佸脊绐楀叧闂€佷笅鎷夌澶撮兘鏄? * 鍐呰仈 path銆傝繖閲屾妸 DOM 瀛愭爲閲嶆柊搴忓垪鍖栨垚涓€娈电嫭绔?SVG锛屼氦缁?nanosvg 鍏夋爡鍖栵紝鍐嶆寜
 * 鍏冪礌鑷繁鐨?placement 璐村洖鐢诲竷銆傚彧鎵胯鍥炬爣瀛愰泦锛歱ath 濉厖 / viewBox / transform /
 * currentColor锛涙笎鍙樸€乧lipPath銆乵ask銆丼VG 鏂囨湰涓嶅湪鎵胯鍐呫€?*/
static void svg_append_escaped(std::string &out, const char *s, size_t n)
{
    for(size_t i = 0; i < n; ++i)
    {
        switch(s[i])
        {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out += s[i];
        }
    }
}

static bool svg_skip_attr(const std::string &name)
{
    if(name == "class" || name == "id" || name == "style" || name == "role" || name == "tabindex" ||
       name == "focusable" || name == "xmlns" || name == "version" || name == "href" || name == "xlink:href")
        return true;
    return name.size() >= 5 && (name.compare(0, 5, "aria-") == 0 || name.compare(0, 5, "data-") == 0);
}

static void svg_serialize_node(page *p, lxb_dom_node_t *node, std::string &out, const std::string &color,
                               int depth);

static void svg_serialize_children(page *p, lxb_dom_node_t *node, std::string &out, const std::string &color,
                                   int depth)
{
    for(lxb_dom_node_t *child = node ? node->first_child : nullptr; child && depth < 12; child = child->next)
        svg_serialize_node(p, child, out, color, depth + 1);
}

static void svg_serialize_node(page *p, lxb_dom_node_t *node, std::string &out, const std::string &color,
                               int depth)
{
    if(!node || depth > 12) return;
    if(node->type == LXB_DOM_NODE_TYPE_TEXT || node->type == LXB_DOM_NODE_TYPE_CDATA_SECTION)
    {
        lxb_dom_character_data_t *d = lxb_dom_interface_character_data(node);
        return; /* 鍥炬爣涓嶅惈鏈夋剰涔夌殑鏂囨湰鑺傜偣锛岃烦杩囧厤杞箟寮€閿€ */
    }
    if(node->type != LXB_DOM_NODE_TYPE_ELEMENT) return;

    lxb_dom_element_t *element = lxb_dom_interface_element(node);
    size_t             name_len = 0;
    const unsigned char        *name     = lxb_dom_element_local_name(element, &name_len);
    if(!name || name_len == 0) return;
    std::string tag((const char *) name, name_len);
    if(tag == "script" || tag == "style" || tag == "defs" || tag == "symbol" || tag == "clipPath" || tag == "mask")
        return;

    /* `<use href="#id">`锛氭寜 DOM 閲岀殑 id 鎵剧洰鏍囷紝灞曞紑鐩爣瀛愭爲銆傚浘鏍囩簿鐏靛父瑙佽繖绉嶅啓娉曘€?*/
    if(tag == "use")
    {
        const char *href = nullptr;
        for(lxb_dom_attr_t *attr = lxb_dom_element_first_attribute(element); attr && !href;
            attr                = lxb_dom_element_next_attribute(attr))
        {
            size_t            an = 0, av = 0;
            const unsigned char *n = lxb_dom_attr_qualified_name(attr, &an);
            const unsigned char *v = lxb_dom_attr_value(attr, &av);
            if(n && av && (std::strcmp((const char *) n, "href") == 0 || std::strcmp((const char *) n, "xlink:href") == 0))
                href = (const char *) v;
        }
        if(!href || href[0] != '#') return;
        std::string want = href + 1;
        for(const auto &kv : p->map)
        {
            lxb_dom_node_t *cand = kv.second;
            if(!cand || cand->type != LXB_DOM_NODE_TYPE_ELEMENT) continue;
            const unsigned char *id = lxb_dom_element_get_attribute(lxb_dom_interface_element(cand),
                                                                     (const unsigned char *) "id", 2, nullptr);
            if(id && want == (const char *) id)
            {
                svg_serialize_children(p, cand, out, color, depth + 1);
                break;
            }
        }
        return;
    }

    out += '<';
    out += tag;
    for(lxb_dom_attr_t *attr = lxb_dom_element_first_attribute(element); attr;
        attr                = lxb_dom_element_next_attribute(attr))
    {
        size_t            an = 0, av = 0;
        const unsigned char *n = lxb_dom_attr_qualified_name(attr, &an);
        const unsigned char *v = lxb_dom_attr_value(attr, &av);
        if(!n || an == 0) continue;
        std::string aname((const char *) n, an);
        if(svg_skip_attr(aname)) continue;

        out += ' ';
        out += aname;
        out += "=\"";
        if(av)
        {
            std::string value((const char *) v, av);
            size_t      at = 0;
            while((at = value.find("currentColor", at)) != std::string::npos)
            {
                value.replace(at, 12, color);
                at += color.size();
            }
            svg_append_escaped(out, value.data(), value.size());
        }
        out += '"';
    }

    if(tag == "path" || tag == "rect" || tag == "circle" || tag == "ellipse" || tag == "line" || tag == "polygon" ||
       tag == "polyline")
    {
        out += "/>";
        return;
    }
    out += '>';
    svg_serialize_children(p, node, out, color, depth);
    out += "</";
    out += tag;
    out += '>';
}

static litehtml::element *svg_menu_item(litehtml::element *el)
{
    for(int i = 0; el && i < 6; ++i, el = el->parent().get())
    {
        const char *cls = el->get_attr("class");
        if(cls && std::strstr(cls, "el-menu-item")) return el;
    }
    return nullptr;
}

static void compat_draw_svg_icons(page *p, render_ctx_t *ctx, const position &clip)
{
    if(!p || !p->doc) return;
    int drawn = 0, failed = 0;
    for(const auto &kv : p->map)
    {
        lxb_dom_node_t *node = kv.second;
        if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) continue;
        size_t            name_len = 0;
        const unsigned char *name = lxb_dom_element_local_name(lxb_dom_interface_element(node), &name_len);
        if(!name || name_len != 3 || std::strncmp((const char *) name, "svg", 3) != 0) continue;

        litehtml::element *el = kv.first;
        if(!el) continue;
        if(el->css().get_display() == litehtml::display_none ||
           el->css().get_visibility() != litehtml::visibility_visible)
            continue;

        /* 涓ょ被涓嶆槸"椤甸潰鍥炬爣"鐨?SVG锛?         *  - iconify 鐨?sprite 瀹瑰櫒锛氱洿鎺ユ寕鍦?body 涓娿€?,0銆佷笉鍙锛?         *  - `<img>` 閲岀殑 fallback SVG锛氬浘鐗囨湰韬敱瀹夸富缁樺埗锛岄噷闈㈢殑 svg 涓嶈兘鍐嶆寜鍥炬爣璐翠竴娆°€?*/
        litehtml::element *par0 = el->parent().get();
        const char       *ptag = par0 ? par0->get_tagName() : nullptr;
        const char       *pcls = par0 ? par0->get_attr("class") : nullptr;
        if((ptag && (_stricmp(ptag, "body") == 0 || _stricmp(ptag, "img") == 0)) ||
           (pcls && std::strstr(pcls, "img")))
            continue;
        std::shared_ptr<litehtml::render_item> ri = el->get_render_item();
        position                                pos;
        if(ri)
            pos = ri->get_placement();
        else if(el->parent() && el->parent()->get_render_item())
            pos = el->parent()->get_render_item()->get_placement();
        else
            continue;

        int w = ri ? (int) ri->width() : (int) pos.width;
        int h = ri ? (int) ri->height() : (int) pos.height;
        if(w <= 0 || h <= 0)
        {
            w = h = 16;
        }
        int x = (int) pos.x;
        int y = (int) pos.y - p->scroll_y;

        /* 鑿滃崟椤规槸 `el-icon + span` 鐨?flex 琛岋紱涓婃父 flex 甯冨眬鎶婂浘鏍囨帓鍒颁簡鏂囧瓧鍙宠竟
         * 锛堝疄娴?x鈮?00锛岃€屾枃瀛椾粠 pos.x+40 璧凤級銆傚吋瀹圭粯鍒跺凡缁忔寜"宸﹀浘鏍?+ 鍙虫枃瀛?
         * 瀹氫簡鍙ｅ緞锛岃繖閲屾妸鍥炬爣缁熶竴鏀惧洖宸︿晶 12px 鐨勫浘鏍囨Ы锛?6px 灞呬腑銆?*/
        litehtml::element *menu = svg_menu_item(el);
        bool               menu_active = false;
        if(menu)
        {
            if(std::shared_ptr<litehtml::render_item> mri = menu->get_render_item())
            {
                position mp = mri->get_placement();
                w = h = 16;
                x     = (int) mp.x + 12;
                y     = (int) mp.y + ((int) mp.height - h) / 2 - p->scroll_y;
            }
            const char *mcls = menu->get_attr("class");
            menu_active      = mcls && std::strstr(mcls, "is-active") != nullptr;
        }
        if(x >= (int) clip.x + (int) clip.width || x + w <= (int) clip.x || y >= (int) clip.y + (int) clip.height ||
           y + h <= (int) clip.y)
            continue;

        /* currentColor 鍙栧厓绱犺嚜宸辩殑 color锛涘浘鏍囦竴鑸户鎵跨埗绾с€?*/
        litehtml::web_color col = el->css().get_color();
        if(menu_active) col = litehtml::web_color(64, 158, 255, 255);
        if(col.alpha == 0) col = litehtml::web_color(0, 0, 0, 255);
        char color[16];
        std::snprintf(color, sizeof(color), "#%02x%02x%02x", col.red, col.green, col.blue);

        const char *vb = el->get_attr("viewBox");
        if(!vb) vb = el->get_attr("viewbox");

        std::string svg;
        svg.reserve(1024);
        svg += "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"";
        svg += std::to_string(w);
        svg += "\" height=\"";
        svg += std::to_string(h);
        svg += "\"";
        if(vb && *vb)
        {
            svg += " viewBox=\"";
            svg_append_escaped(svg, vb, std::strlen(vb));
            svg += "\"";
        } else
        {
            svg += " viewBox=\"0 0 ";
            svg += std::to_string(w);
            svg += " ";
            svg += std::to_string(h);
            svg += "\"";
        }
        svg += ">";
        svg_serialize_children(p, node, svg, color, 0);
        svg += "</svg>";

        std::vector<unsigned char> rgba;
        if(!mini_ele::svg_rasterize(svg, w, h, rgba))
        {
            failed++;
            continue;
        }
        render_blit_rgba(ctx, rgba.data(), w, h, x, y, w, h, el->css().get_effective_opacity());
        drawn++;
    }
    if(drawn || failed)
        std::fprintf(stderr, "[svg] 鍥炬爣 %d 涓凡缁樺埗锛?d 涓厜鏍呭寲澶辫触\n", drawn, failed);
}

/* Element Plus 鐨?`.el-menu-item` 鏄?`<a><li>` 缁撴瀯閲岀殑鍧楋細litehtml 浼氱粰瀹冨缓鍑? * render_item锛屼絾 `document::draw` 璧颁笉鍒拌繖涓€鏀紙鑿滃崟椤规暣鍧椾笉杩涚粯鍒讹紝鑳屾櫙鑹叉祴璇? * 涔熻瘉鏄庝笉鏄鐖剁骇鐩栦綇锛夈€傝繖閲屾寜**鏄庣‘鏀寔鐨勫瓙闆?*鍏滃簳锛氬彧瀵瑰甫 `el-menu-item`
 * 绫荤殑鍏冪礌琛ヤ竴娆¤儗鏅?+ 鏂囨湰锛屽嚑浣曚粛鍙?litehtml 鑷繁绠楀嚭鐨?placement锛屼笉鍔ㄧ涓夋柟婧愮爜銆?*/
static void compat_draw_menu_items(page *p, render_ctx_t *ctx, const position &clip)
{
    if(!p || !p->doc) return;
    for(const auto &kv : p->map)
    {
        litehtml::element *el = kv.first;
        if(!el) continue;
        const char *cls = el->get_attr("class");
        if(!cls || !std::strstr(cls, "el-menu-item")) continue;
        std::shared_ptr<litehtml::render_item> ri = el->get_render_item();
        if(!ri) continue;

        position pos = ri->get_placement();
        if(pos.y >= clip.y + clip.height || pos.y + ri->height() <= clip.y || pos.x >= clip.x + clip.width ||
           pos.x + ri->width() <= clip.x)
            continue;

        const litehtml::css_properties &css = el->css();
        /* 閫変腑鎬佷篃蹇呴』璧?CSS 璁＄畻鍊硷細浠ュ墠杩欓噷纭紪鐮?#ecf5ff/#409eff锛屾繁鑹蹭富棰樹笅
         * 浼氭妸棣栭」鐢绘垚娴呰摑搴曪紝鍜屼晶鏍忓涓嶄笂銆侰SS 鍙橀噺鐜板湪鑳藉姩鎬佽В鏋愶紝灏变笉鍐嶅厹搴曡壊銆?*/
        litehtml::web_color bg = css.get_bg().m_color;
        float               opacity = css.get_effective_opacity();
        if(bg.alpha != 0)
        {
            uint32_t alpha = (uint32_t) (bg.alpha * opacity);
            render_fill_rect(ctx, (int) pos.x, (int) pos.y, (int) ri->width(), (int) ri->height(),
                             (alpha << 24) | ((unsigned) bg.blue << 16) | ((unsigned) bg.green << 8) | bg.red);
        }

        std::string text;
        el->get_text(text);
        size_t b = text.find_first_not_of(" \t\r\n");
        size_t e = text.find_last_not_of(" \t\r\n");
        if(b != std::string::npos) text = text.substr(b, e - b + 1);

        const litehtml::font_metrics &fm = css.get_font_metrics();
        litehtml::web_color fg = css.get_color();
        uint32_t fg_alpha = (uint32_t) (fg.alpha * opacity);
        int baseline = (int) pos.y + ((int) ri->height() - (int) fm.height) / 2 + (int) fm.ascent;
        render_draw_text(ctx, (render_font_t *) css.get_font(), text.c_str(), (int) pos.x + 40, baseline,
                         (fg_alpha << 24) | ((unsigned) fg.blue << 16) | ((unsigned) fg.green << 8) | fg.red);
    }
}

/* 鏍圭骇 filter 鐨勬槑纭瓙闆嗭細grayscale() / invert()銆? * pure-admin 鐨勨€滅伆鑹叉ā寮?鑹插急妯″紡鈥濆彧缁?<html> 鍔?filter锛宭itehtml 涓嶅鐞嗭紝
 * 杩欓噷鍦ㄩ〉闈㈠唴瀹圭敾瀹屽悗鎸?0xAABBGGRR 鍍忕礌鍋氫竴娆″悗澶勭悊锛涘師鐢熸í骞呬笉鍙備笌銆?*/
static float compat_filter_amount(const std::string &filter, const char *name)
{
    std::string lower = filter;
    for(char &c : lower) c = (char) std::tolower((unsigned char) c);
    std::string key = std::string(name) + "(";
    size_t at = lower.find(key);
    if(at == std::string::npos) return -1.0f;
    const char *p = filter.c_str() + at + key.size();
    while(*p == ' ') ++p;
    char *end = nullptr;
    float v = std::strtof(p, &end);
    if(end == p) return 1.0f;
    if(end && *end == '%') v /= 100.0f;
    if(v < 0) v = 0;
    if(v > 1) v = 1;
    return v;
}

static void compat_apply_filter_rect(uint32_t *pixels, int width, int height, int stride_px, int x0, int y0, int x1,
                                     int y1, float gray, float invert)
{
    if(x0 < 0) x0 = 0;
    if(y0 < 0) y0 = 0;
    if(x1 > width) x1 = width;
    if(y1 > height) y1 = height;
    for(int y = y0; y < y1; ++y)
    {
        uint32_t *row = pixels + (size_t) y * stride_px;
        for(int x = x0; x < x1; ++x)
        {
            uint32_t c = row[x];
            float r = (float) (c & 0xFF);
            float g = (float) ((c >> 8) & 0xFF);
            float b = (float) ((c >> 16) & 0xFF);
            if(gray > 0.0f)
            {
                float lum = 0.2126f * r + 0.7152f * g + 0.0722f * b;
                r += (lum - r) * gray;
                g += (lum - g) * gray;
                b += (lum - b) * gray;
            }
            if(invert > 0.0f)
            {
                r += (255.0f - 2.0f * r) * invert;
                g += (255.0f - 2.0f * g) * invert;
                b += (255.0f - 2.0f * b) * invert;
            }
            uint32_t nr = (uint32_t) (r < 0 ? 0 : r > 255 ? 255 : r + 0.5f);
            uint32_t ng = (uint32_t) (g < 0 ? 0 : g > 255 ? 255 : g + 0.5f);
            uint32_t nb = (uint32_t) (b < 0 ? 0 : b > 255 ? 255 : b + 0.5f);
            row[x] = (c & 0xFF000000u) | (nb << 16) | (ng << 8) | nr;
        }
    }
}

static void compat_collect_filters(const std::shared_ptr<litehtml::element> &el, int depth,
                                   std::vector<std::pair<int, std::shared_ptr<litehtml::element>>> &out)
{
    if(!el) return;
    const std::string &filter = el->css().get_filter();
    if(!filter.empty() && filter != "none") out.emplace_back(depth, el);
    for(const auto &child : el->children())
    {
        compat_collect_filters(child, depth + 1, out);
    }
}

static void compat_apply_element_filters(page *p, uint32_t *pixels, int width, int height, int stride_px)
{
    if(!p || !p->doc || !pixels) return;
    std::shared_ptr<litehtml::element> root = p->doc->root();
    if(!root) return;

    std::vector<std::pair<int, std::shared_ptr<litehtml::element>>> filters;
    compat_collect_filters(root, 0, filters);
    if(filters.empty()) return;

    /* 娣辩殑瀛╁瓙鍏堝鐞嗭紝鐖跺鍣ㄥ悗澶勭悊鈥斺€斿祵濂?filter 鎵嶈兘鎸?CSS 缁勫悎鐢熸晥銆?*/
    std::stable_sort(filters.begin(), filters.end(),
                     [](const std::pair<int, std::shared_ptr<litehtml::element>> &a,
                        const std::pair<int, std::shared_ptr<litehtml::element>> &b) { return a.first > b.first; });

    for(const auto &item : filters)
    {
        const std::string &filter = item.second->css().get_filter();
        float gray   = compat_filter_amount(filter, "grayscale");
        float invert = compat_filter_amount(filter, "invert");
        if(gray <= 0.0f && invert <= 0.0f) continue;

        litehtml::position box = item.second->get_placement();
        if(box.width <= 0_px || box.height <= 0_px) continue;
        int x0 = (int) box.x;
        int y0 = (int) box.y - p->scroll_y;
        int x1 = (int) (box.x + box.width);
        int y1 = (int) (box.y + box.height) - p->scroll_y;
        compat_apply_filter_rect(pixels, width, height, stride_px, x0, y0, x1, y1, gray, invert);
    }
}

/* 闃舵61锛歱osition:sticky 鐨勯《閮ㄥ瓙闆嗐€? * litehtml 鐜板湪鑳借瘑鍒?sticky锛屼絾瀹冨彧鎶婂厓绱犵暀鍦ㄦ枃妗ｆ祦閲岋紝涓嶇煡閬撻〉闈㈡粴鍔ㄣ€? * 姣忔缁樺埗鍓嶆寜鈥滄枃妗?y - scroll_y鈥濈畻瀹冩槸鍚﹀凡缁忛《鍒拌鍙ｄ笂娌匡紝鎶婂樊鍊煎啓杩? * render_item锛沴itehtml 鍦?draw_positioned 鍒嗘敮缁欐暣妫靛瓙鏍戠粺涓€鍔犺繖涓亸绉汇€? * 鍙敮鎸?top:0锛堟垨 top:Npx锛夛紱宸﹀彸 / bottom / 宓屽婊氬姩瀹瑰櫒鏆備笉澶勭悊銆?*/
static void sticky_apply_offset(const std::shared_ptr<litehtml::render_item> &ri, page_t *p)
{
    if(!ri || !p) return;
    if(ri->src_el()->css().get_position() == litehtml::element_position_sticky)
    {
        int top = 0;
        litehtml::css_length off = ri->src_el()->css().get_offsets().top;
        if(!off.is_predefined() && off.units() == litehtml::css_units_px && off.val() > 0.0f)
            top = (int) off.val();

        litehtml::position box = ri->get_placement();
        int screen_top = (int) box.y - p->scroll_y;
        ri->set_sticky_dy(screen_top < top ? (litehtml::pixel_t) (top - screen_top) : 0_px);
    }
    for(const auto &child : ri->children())
        sticky_apply_offset(child, p);
}

static void sticky_apply(page_t *p)
{
    if(!p || !p->doc) return;
    std::shared_ptr<litehtml::render_item> root = p->doc->root_render();
    if(root) sticky_apply_offset(root, p);
}

/* 椤甸潰鍖哄煙鍦ㄧ獥鍙ｉ噷鐨勯《杈癸細椤舵爮锛坆ar锛夊崰鎺夌殑閭ｅ嚑琛屼笉灞炰簬椤甸潰銆? * 鑿滃崟闈㈡澘灞曞紑鏃?main 浼氭妸 inset 璁炬垚鏁村睆锛岄偅鍙槸"鍒惉鍍忕礌"鐨勪俊鍙凤紝
 * 椤甸潰鏈韩浠嶈鐢伙紝鎵€浠ヨ秴杩囧崐灞忕殑 inset 涓€寰嬪綋 0 澶勭悊銆?*/
static int page_layout_inset(const page_t *p, int height)
{
    int inset = p ? p->top_inset : 0;
    if(inset < 0) inset = 0;
    if(inset > height / 2) inset = 0;
    if(inset >= height) inset = 0;
    return inset;
}

int page_render(page_t *p, uint32_t *pixels, int width, int height, int stride_px)
{
    if(!p || !p->doc || !pixels) return -1;

    /* ctx 鐨?(0,0) 灏辨槸椤甸潰宸︿笂瑙掞細鎶婄紦鍐插尯鎸囬拡涓嬬Щ inset 琛屻€侀珮搴﹀噺 inset锛?     * 椤甸潰鍐呭锛堝惈 canvas / 娴姩闈㈡澘 / iframe / 鍏夋爣锛夊叏閮ㄨ嚜鍔ㄨ惤鍒伴《鏍忎笅闈紝
     * 椤舵爮閭ｅ嚑琛岀暀缁欏澹冲幓鐢汇€?*/
    int inset = page_layout_inset(p, height);
    int ctx_h = height - inset;
    if(ctx_h < 1) ctx_h = 1;
    render_ctx_t *ctx = render_create(pixels + (size_t) inset * (size_t) stride_px, width, ctx_h, stride_px);
    if(!ctx)
    {
        std::fprintf(stderr, "[page] 娓叉煋涓婁笅鏂囧垱寤哄け璐n");
        return -1;
    }

    p->cont->ctx = ctx;
    render_clear(ctx, p->background);
    if(std::getenv("WEBGLANCE_PROBE_PIX"))
    {
        static int n1 = 0;
        if(n1++ < 2) std::fprintf(stderr, "[probe-pix] render %dx%d stride=%d\n", width, height, stride_px);
        for(int y = 0; y < 60 && y < height; ++y)
            for(int x = 0; x < 120 && x < width; ++x) pixels[(size_t) y * (size_t) stride_px + x] = 0xFFFF00FFu;
    }

    /* clip 鏄?*鏂囨。鍧愭爣**锛歭itehtml 鐢ㄥ畠鍓旈櫎鐢讳笉鍒扮殑鍏冪礌銆傛粴鍔ㄥ悗鍙绐楀彛鍦ㄦ枃妗ｉ噷
     * 灏辨槸 [scroll_y, scroll_y+height)锛屼紶 (0,0) 浼氭妸涓嬮潰鏁寸墖鍐呭鍓旀帀銆?*/
    position clip((pixel_t) 0, (pixel_t) p->scroll_y, (pixel_t) width, (pixel_t) ctx_h);
    sticky_apply(p);
    p->doc->draw((uint_ptr) ctx, 0, 0, &clip);

    compat_draw_menu_items(p, ctx, clip);
    compat_draw_svg_icons(p, ctx, clip);

    std::vector<litehtml::position> canvas_boxes;
    draw_canvases(p, ctx, &canvas_boxes);
    redraw_canvas_overlays(p, ctx, canvas_boxes);
    draw_edit_caret(p, ctx);
    compat_apply_element_filters(p, pixels, width, height, stride_px);
    /* 闃舵49锛氬瓙椤电敾鍦ㄧ埗椤靛唴瀹逛箣涓婏紱鐖堕〉鐨?filter 涓嶅簲浣滅敤鍒?iframe 鍐呴儴銆?*/
    draw_frames(p, pixels, width, height, stride_px, 0, 0, width, height);
    draw_degraded_banner(p, ctx, width);

    p->cont->ctx = nullptr;
    render_destroy(ctx);

    /* 鏁村睆閮界敾杩囦簡锛岃剰鍖烘竻绌?*/
    p->canvas_pending = 0;
    p->dirty      = 0;
    p->dirty_full = 0;
    p->dirty_rect_count = 0;
    p->dirty_scroll     = 0;
    p->last_scroll_y    = p->scroll_y; /* 闃舵15 绗簩鐗囷細缁欎笅涓€甯х殑 blit 瀵硅处 */
    p->last_w           = width;
    p->last_h           = height;
    p->dirty_why  = NULL;
    return 0;
}

void page_invalidate(page_t *p)
{
    dirty_all(p, "鏆撮湶/閲嶆帓璇锋眰");
}

void page_invalidate_rect(page_t *p, int x, int y, int w, int h)
{
    dirty_union_view(p, x, y, x + w, y + h);
}

int page_render_dirty(page_t *p, uint32_t *pixels, int width, int height, int stride_px)
{
    auto prof_t0 = std::chrono::steady_clock::now();
    if(!p || !p->doc || !pixels) return -1;
    if(!p->dirty) return 1; /* 娌℃湁鑴忓尯锛氱紦鍐插尯鍐呭浠嶇劧鏈夋晥锛岃皟鐢ㄦ柟鐩存帴 present 灏辫 */
    if(std::getenv("WEBGLANCE_PROBE_PIX"))
    {
        /* 璇婃柇锛氱洿鎺ユ敼鍍忕礌缂撳啿锛岀‘璁?杩欏潡缂撳啿鏄笉鏄獥鍙ｇ湡姝ｆ樉绀虹殑閭ｅ潡" */
        static int n2 = 0;
        if(n2++ < 2) std::fprintf(stderr, "[probe-pix] dirty %dx%d stride=%d\n", width, height, stride_px);
        for(int y = 0; y < 60 && y < height; ++y)
            for(int x = 0; x < 120 && x < width; ++x) pixels[(size_t) y * (size_t) stride_px + x] = 0xFFFF00FFu;
    }

    /* --- 闃舵15 绗簩鐗囷細婊氬姩鎼儚绱狅紙blit-scroll锛?--
     * 鏁撮〉婊氬姩鏄敮涓€涓€绉?鏃х敾闈㈠嚑涔庡叏鏈夌敤"鐨勮剰灞忥細鍐呭鍙槸鏁翠綋骞崇Щ浜?dy銆?     * 鎵€浠ュ厛鎶婄紦鍐插尯閲岀殑椤甸潰鍍忕礌鎸?dy 鎼竴娆★紝鍐嶆妸闇插嚭鏉ョ殑閭ｆ潯閲嶇敾銆?     * 鍙湪**姣忎竴椤归兘鑳芥牳瀵?*鏃舵墠鎼紝鍚﹀垯閫€鍥炴暣灞忥細
     *   - 鑴忓尯绾补鏉ヨ嚜婊氬姩锛坉irty_scroll锛夛紝娌℃湁娣疯繘 DOM 閲嶅缓 / canvas 鍍忕礌锛?     *   - 杩樻槸鍚屼竴鍧楃紦鍐层€佸悓涓€涓鍙ｏ紙涓婃娓叉煋鐨?w/h 涓庢湰娆′竴鑷达級锛?     *   - 涓婃鐪熺殑鐢昏繃锛坙ast_scroll_y != -1锛夛紝浣嶇Щ娌¤秴杩囧彲瑙侀珮銆?*/
    int blit_dy = 0;
    if(p->dirty_full && p->dirty_scroll && !p->degraded && p->dirty_rect_count == 0 &&
       !p->canvas_pending && p->last_scroll_y >= 0 && p->last_w == width && p->last_h == height &&
       p->top_inset >= 0 && p->top_inset < height)
    {
        int page_top = p->top_inset;
        int page_h   = height - page_top;
        int dy       = p->scroll_y - p->last_scroll_y;
        if(dy > 0 ? (dy < page_h) : (-dy < page_h)) blit_dy = dy;
    }

    if(blit_dy != 0)
    {
        int page_top = p->top_inset;
        int rows     = height - page_top - (blit_dy > 0 ? blit_dy : -blit_dy);
        size_t pitch = (size_t) stride_px * 4;
        if(blit_dy > 0)
        {
            /* 鍐呭涓婄Щ锛氱 y 琛?鈫?鍘熸潵鐨勭 y+dy 琛岋紱闇插嚭鐨勬槸搴曢儴 blit_dy 琛?*/
            std::memmove(pixels + (size_t) page_top * stride_px,
                         pixels + (size_t) (page_top + blit_dy) * stride_px,
                         (size_t) rows * pitch);
            p->dirty_rects[0].x0 = 0;
            p->dirty_rects[0].y0 = height - blit_dy;
        } else
        {
            /* 鍐呭涓嬬Щ锛氱 y 琛?鈫?鍘熸潵鐨勭 y+dy 琛岋紙dy 璐熸暟锛屾簮鍦ㄤ笂闈級锛涢湶鍑虹殑鏄《閮?blit_dy 琛?*/
            std::memmove(pixels + (size_t) (page_top - blit_dy) * stride_px,
                         pixels + (size_t) page_top * stride_px,
                         (size_t) rows * pitch);
            p->dirty_rects[0].x0 = 0;
            p->dirty_rects[0].y0 = page_top;
        }
        p->dirty_rects[0].x1 = width;
        p->dirty_rects[0].y1 = (blit_dy > 0) ? height : page_top - blit_dy;
        p->dirty_rect_count  = 1;
        p->dirty_full        = 0;
        p->dirty             = 1;
        ++p->blit_count;
        if(p->blit_count <= 3 || (p->blit_count % 64) == 0)
            std::fprintf(stderr, "[page] 鎼?%d px + 琛ユ潯 %d px锛坆lit-scroll #%d锛塡n", blit_dy,
                         (blit_dy > 0 ? blit_dy : -blit_dy), p->blit_count);
    }

    /* 鍜?page_render 鍚屼竴鍙ｅ緞锛歝tx 鐨?(0,0) = 椤甸潰宸︿笂瑙掞紙椤舵爮涓嬮潰绗?1 琛岋級 */
    int inset = page_layout_inset(p, height);
    int ctx_h = height - inset;
    if(ctx_h < 1) ctx_h = 1;
    render_ctx_t *ctx = render_create(pixels + (size_t) inset * (size_t) stride_px, width, ctx_h, stride_px);
    if(!ctx)
    {
        std::fprintf(stderr, "[page] 娓叉煋涓婁笅鏂囧垱寤哄け璐n");
        return -1;
    }

    p->cont->ctx = ctx;

    double blit_ms = 0.0;
    if(p->dirty_full || p->degraded)
    {
        /* 鏁村睆璺緞锛氬拰 page_render 瀹屽叏涓€鑷达紙闄嶇骇鎻愮ず鏉¤妯法鏁村睆锛屼篃璧拌繖閲岋級 */
        render_clear(ctx, p->background);
        position clip((pixel_t) 0, (pixel_t) p->scroll_y, (pixel_t) width, (pixel_t) ctx_h);
        p->doc->draw((uint_ptr) ctx, 0, 0, &clip);
        compat_draw_menu_items(p, ctx, clip);
    compat_draw_svg_icons(p, ctx, clip);
        std::vector<litehtml::position> canvas_boxes;
        {
            auto bt0 = std::chrono::steady_clock::now();
            draw_canvases(p, ctx, &canvas_boxes);
            blit_ms += std::chrono::duration<double, std::milli>(
                           std::chrono::steady_clock::now() - bt0).count();
        }
        redraw_canvas_overlays(p, ctx, canvas_boxes);
        draw_frames(p, pixels, width, height, stride_px, 0, 0, width, height);
        draw_edit_caret(p, ctx);
        std::fprintf(stderr, "[page] 閲嶇粯 %dx%d锛堟暣灞忥紝鍘熷洜锛?s锛塡n", width, height,
                     p->dirty_why ? p->dirty_why : (p->degraded ? "闄嶇骇" : "棣栧抚"));
    } else if(p->dirty_rect_count <= 0)
    {
        /* 鏋佺鎯呭喌锛歞irty 绔嬭捣鏉ヤ簡浣嗙煩褰竴涓病璁颁綇锛堢煩褰㈠叏鍦ㄨ鍙ｅ琚涪寮冿級銆?         * 姝ゆ椂缂撳啿鍖哄叾瀹炰粛鐒舵湁鏁堬紝鎸?娌℃湁鑴忓尯"澶勭悊锛屽埆鐧界敾涓€閬嶃€?*/
        p->dirty = 0;
        p->dirty_full = 0;
        return 1;
    } else
    {
        /* 闃舵15 绗簩鐗囷細閫愪釜鐭╁舰閲嶇敾銆備袱灞?clip 缂轰竴涓嶅彲锛?         * 鈶?ctx 鐨勮鍓爤锛堣鍙ｅ潗鏍囷級淇濊瘉涓嶄細鏈夊厓绱犵敾鍒拌剰鍖哄闈紱
         * 鈶?浼犵粰 document::draw 鐨?clip锛堟枃妗ｅ潗鏍囷級璁?litehtml 鑷繁璺宠繃涓嶅湪鑴忓尯閲岀殑鐩掑瓙锛?         *    杩欐牱灞€閮ㄩ噸缁樻墠鐪熺殑鐪佷笅宸ヤ綔閲忥紝鑰屼笉鏄?鐢诲叏灞忓啀瑁佷竴閬?銆?*/
        long long area = 0;
        for(int i = 0; i < p->dirty_rect_count; i++)
        {
            int dx = p->dirty_rects[i].x0;
            int dy = p->dirty_rects[i].y0;
            int dw = p->dirty_rects[i].x1 - dx;
            int dh = p->dirty_rects[i].y1 - dy;
            if(dw <= 0 || dh <= 0) continue;
            /* 鑴忓尯鏄墿鐞嗭紙绐楀彛锛夊潗鏍囷紝ctx / clip 鏄〉闈㈠潗鏍囷細鏁村潡涓婄Щ inset 琛?*/
            int py0 = dy - inset;
            int py1 = dy + dh - inset;
            if(py1 <= 0) continue;
            if(py0 < 0) py0 = 0;
            dh = py1 - py0;
            if(dh <= 0) continue;
            area += (long long) dw * dh;

            render_push_clip(ctx, dx, py0, dw, dh);
            render_fill_rect(ctx, dx, py0, dw, dh, p->background);
            position clip((pixel_t) dx, (pixel_t) (py0 + p->scroll_y), (pixel_t) dw, (pixel_t) dh);
            p->doc->draw((uint_ptr) ctx, 0, 0, &clip);
            std::vector<litehtml::position> canvas_boxes;
            draw_canvases(p, ctx, &canvas_boxes);
            redraw_canvas_overlays(p, ctx, canvas_boxes);
            draw_frames(p, pixels, width, height, stride_px, dx, dy, dx + dw, dy + dh);
            draw_edit_caret(p, ctx);
            render_pop_clip(ctx);
        }

        /* 鏃ュ織鍚屾牱鏀舵暃锛氬畾鏃跺櫒椤甸潰姣忕 4 娆″眬閮ㄩ噸缁橈紝閫愭潯鎵撳氨鏄埛灞忥紙闃舵7 鐨?1839 琛屽氨鏄繖涔堟潵鐨勶級 */
        ++p->repaint_count;
        if(p->repaint_count <= 3 || (p->repaint_count % 64) == 0)
        {
            if(p->dirty_rect_count == 1)
                std::fprintf(stderr, "[page] 閲嶇粯 #%d %d,%d %dx%d锛堣剰鍖猴級\n", p->repaint_count,
                             p->dirty_rects[0].x0, p->dirty_rects[0].y0,
                             p->dirty_rects[0].x1 - p->dirty_rects[0].x0,
                             p->dirty_rects[0].y1 - p->dirty_rects[0].y0);
            else
                std::fprintf(stderr, "[page] 閲嶇粯 #%d %d 鍧?%lld px锛堝鐭╁舰鑴忓尯锛塡n", p->repaint_count,
                             p->dirty_rect_count, area);
        }
    }

    draw_degraded_banner(p, ctx, width);

    if(std::getenv("WEBGLANCE_PROBE_PIX_END"))
    {
        /* 璇婃柇锛氬湪鏈€鍚庝竴姝ョ洿鎺ユ敼鍍忕礌缂撳啿鈥斺€斿嚭鐜版磱绾㈣鏄?鍓嶉潰鐢荤殑涓滆タ琚悗闈㈢洊鎺変簡"锛?         * 涓嶅嚭鐜拌鏄庤繖鍧楃紦鍐蹭笉鏄渶缁堟樉绀虹殑銆?*/
        for(int y = 0; y < 80 && y < height; ++y)
            for(int x = 0; x < 160 && x < width; ++x) pixels[(size_t) y * (size_t) stride_px + x] = 0xFFFF00FFu;
    }

    p->cont->ctx = nullptr;
    render_destroy(ctx);

    p->dirty      = 0;
    p->dirty_full = 0;
    p->dirty_rect_count = 0;
    p->dirty_scroll     = 0;
    p->last_scroll_y    = p->scroll_y; /* 闃舵15 绗簩鐗囷細缁欎笅涓€甯х殑 blit 瀵硅处 */
    p->last_w           = width;
    p->last_h           = height;
    p->dirty_why  = NULL;
    p->canvas_pending = 0;
    if(std::getenv("WEBGLANCE_FRAME_STATS"))
    {
        auto prof_t1 = std::chrono::steady_clock::now();
        std::fprintf(stderr, "[page-repaint] %dx%d %.1fms (canvas_blit=%.1fms)\n", width, height,
                     std::chrono::duration<double, std::milli>(prof_t1 - prof_t0).count(), blit_ms);
    }
    return 0;
}

int page_drop_file(page_t *p, const char *path, int x, int y)
{
    if(!p || !p->js || !path || !path[0]) return 0;

    /* 璧颁竴娆＄湡瀹炵殑 hover 鍛戒腑锛屽潗鏍囧彛寰勫拰榧犳爣鐐瑰嚮瀹屽叏涓€鑷达紱
     * 钀界偣娌℃湁鍏冪礌鏃跺啀鎸夌偣鎵句竴娆★紝閬垮厤 over_node 杩樺仠鍦ㄤ笂涓€甯с€?*/
    page_mouse_move(p, x, y);
    lxb_dom_node_t *target = p->over_node;
    if(!target) target = hit_node(p, x, y, nullptr);
    if(!target) return 0;

    bool handled = mini_ele::js_drop_file(p->js, target, path);
    if(handled) rebuild_if_dirty(p);
    return handled ? 1 : 0;
}

void page_set_top_inset(page_t *p, int top_inset)
{
    if(!p) return;
    if(top_inset < 0) top_inset = 0;
    if(top_inset == p->top_inset) return;
    p->top_inset = top_inset;
    /* 椤舵爮楂樺害鍙樹簡 = 椤甸潰瑙嗗彛楂樺害鍙樹簡锛屽繀椤婚噸鎺掞紙`height:100%` 鐨勫鍣ㄨ璺熺潃缂╋級銆?     * 鍙湁鐪熺殑鎹簡楂樺害鎵嶉噸鎺掞紝main 姣忓抚閮借皟杩欎釜 setter銆?*/
    if(p->doc && p->width > 0 && p->height > 0) page_set_viewport(p, p->width, p->height);
    dirty_all(p, "椤舵爮楂樺害鍙樺寲");
}

int page_blit_count(page_t *p)
{
    return p ? p->blit_count : 0;
}

int page_dirty_rect_count(page_t *p)
{
    return p ? p->dirty_rect_count : 0;
}

int page_document_height(page_t *p)
{
    if(!p || !p->doc) return 0;
    return (int) p->doc->height();
}

/* 闃舵6锛氭枃妗ｆ爣棰橈紙绐楀彛鏍囬鐢級銆傛病鏈?`<title>` 杩斿洖绌轰覆锛岀敱璋冪敤鏂瑰喅瀹氬厹搴曟枃妗?*/
const char *page_title(page_t *p)
{
    return p ? p->title : "";
}

/* 闃舵17 绗洓鍗佺墖锛氱粰 img.naturalWidth / naturalHeight / complete 鏌ュ師濮嬪昂瀵搞€?*/
int page_active_image_size(const char *src, int *out_w, int *out_h)
{
    if(out_w) *out_w = 0;
    if(out_h) *out_h = 0;
    if(!g_active_page || !g_active_page->cont || !src || !src[0]) return 0;
    return g_active_page->cont->intrinsic_size(src, out_w, out_h);
}

int page_active_image_pixels(const char *src, int *out_w, int *out_h, const unsigned char **out_rgba)
{
    if(out_w) *out_w = 0;
    if(out_h) *out_h = 0;
    if(out_rgba) *out_rgba = nullptr;
    if(!g_active_page || !g_active_page->cont || !src || !src[0]) return 0;
    return g_active_page->cont->image_pixels(src, out_w, out_h, out_rgba);
}

} /* extern "C" */


