// Lexbor_bridge.cpp —— Stage 2: Hand over the HTML parsing and DOM to Lexbor, while layout/rendering remains the responsibility of litehtml.
// Why do this (compare with the built-in gumbo path in litehtml, see deps/litehtml/src/document.cpp: 52-90):
// CreateFromString()only has three steps: create a document, use create_node()to convert the nodes of the parse tree into elements,
// Finally, finalize_from_external_root(). The second step is the private implementation of litehtml, and the third step is the public interface.
// So, the bridging layer replicates the"rules"of the second step, but the data source is changed to Lexbor's DOM, so that in the eyes of litehtml, the two parsers
// It is the same tree, so the images are comparable.
// Replicated rules (corresponding to create_node article by article):
// 1) Element node: The attribute name/value is inserted as is into string_map and passed to document: : create_element(),
// Create_element internally asks the container first, then falls back to specialized classes such as el_para/el_image/el_style.
// 2) Text node: Must go through container-> split_text(), and be split into"word"(el_text) and"whitespace"(el_space);
// Inserting a el_text directly will cause the line break and line wrapping behavior to be inconsistent with the gumbo path.
// 3) The sub-text of<script>is not split (consistent with parse TextNode = false in create_node).
// 4) The root element takes the last element child node of the document node (the gumbo path also takes root_elements.back ()).
// Rule R1: Do not modify any source code of lexbor/litehtml; only use their public API.
// lexbor_bridge.cpp —— 阶段2：把 HTML 解析与 DOM 交给 Lexbor，布局/渲染仍然由 litehtml 负责。
// 为什么这样做（对照 litehtml 内置 gumbo 路径，见 deps/litehtml/src/document.cpp:52-90）：
// createFromString() 干的事只有三步——建 document、用 create_node() 把解析树的节点翻成 element、
// 最后 finalize_from_external_root()。第二步是 litehtml 的私有实现，第三步是公开接口。
// 所以桥接层复刻第二步的"规则"，但数据源换成 Lexbor 的 DOM，这样两种解析器在 litehtml 眼里
// 是同一棵树，出图才有可比性。
// 复刻的规则（逐条对应 create_node）：
// 1) 元素节点：属性名/值原样塞进 string_map，交给 document::create_element()，
// create_element 内部会先问 container，再回退到 el_para / el_image / el_style 等特化类。
// 2) 文本节点：必须走 container->split_text()，拆成"词"（el_text）与"空白"（el_space）；
// 直接塞一个 el_text 会让换行与断行行为和 gumbo 路径不一致。
// 3) <script> 的子文本不做拆分（与 create_node 里 parseTextNode=false 一致）。
// 4) 根元素取文档节点的最后一个元素子节点（gumbo 路径同样取 root_elements.back()）。
// 规矩 R1：不改 lexbor / litehtml 任何源码，只用它们的公开 API。
#include "lexbor_bridge.h"
// Stage 25: @font-face in<style>is registered on this reconstruction link.
// 阶段25：<style> 里的 @font-face 在这条重建链路上登记
#include "font_face.h"

extern "C"
{
#include <lexbor/dom/dom.h>
#include <lexbor/html/html.h>
}

#include <litehtml/el_cdata.h>
#include <litehtml/el_comment.h>
#include <litehtml/el_space.h>
#include <litehtml/el_text.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

namespace mini_ele
{
// ---- Text read without memory allocation (Phase 8: Final memory growth fix) ----
// Why can't lxb_dom_node_text_content()be used: It creates a new text node in **the document's own pool**.
// Copy another piece of content and return it (see lexbor node.c: 1554/1595). This block of memory will only be reclaimed when the entire DOM is destroyed.
// This project keeps DOM alive until the page is closed (JS needs it), so each time the text is read during a rebuild, a section is missed.
// Rebuilding takes about 5 KB and increases linearly with the amount of text – this is what was measured during Stage 8 when cleaning up memory.
// Here, the data buffer that comes with the node is read directly, with zero allocation.
// ---- 不分配内存的文本读取（阶段8 收尾修内存增长） ----
// 为什么不能用 lxb_dom_node_text_content()：它在**文档自己的池**里新建一个文本节点
// 再拷一份内容返回（见 lexbor node.c:1554 / 1595），这块内存只有整份 DOM 销毁才回收。
// 而本项目把 DOM 活到页面关闭（JS 需要它），于是一次重建里每读一次文本就漏一块，
// 重建一次约 5 KB、随文本量线性涨——阶段8 收拾内存时实测到的就是这条。
// 这里直接读节点自带的 data 缓冲区，零分配。
static void collect_text(lxb_dom_node_t* node, std::string& out)
{
    if(!node) return;
    if(node->type == LXB_DOM_NODE_TYPE_TEXT || node->type == LXB_DOM_NODE_TYPE_CDATA_SECTION ||
       node->type == LXB_DOM_NODE_TYPE_COMMENT)
    {
        lxb_dom_character_data_t* d = lxb_dom_interface_character_data(node);
        if(d && d->data.data && d->data.length) out.append(reinterpret_cast<const char*>(d->data.data), d->data.length);
        return;
    }
    for(lxb_dom_node_t* child = node->first_child; child; child = child->next)
    {
        collect_text(child, out);
    }
}

namespace
{
using namespace litehtml;

using pending_element_map = std::vector<std::pair<std::weak_ptr<element>, lxb_dom_node_t*>>;

// Align litehtml's document_mode with Lexbor's compat_mode:
// Both have the same semantics (standard/quirky/limited quirky). Not mapping them will cause rules like table/percentage width to go down the wrong branch.
// 把 litehtml 的 document_mode 与 Lexbor 的 compat_mode 对齐：
// 两者语义相同（标准/怪异/有限怪异），不映射会让 table/百分比宽度等规则走错分支。
document_mode map_document_mode(lxb_dom_document_cmode_t cmode)
{
    switch(cmode)
    {
    case LXB_DOM_DOCUMENT_CMODE_QUIRKS:
        return quirks_mode;
    case LXB_DOM_DOCUMENT_CMODE_LIMITED_QUIRKS:
        return limited_quirks_mode;
    default:
        return no_quirks_mode;
    }
}

// Element attributes → litehtml: : string_map (Attribute names retain the names given by Lexbor, and are already in lowercase under HTML)
// 元素属性 → litehtml::string_map（属性名保持 Lexbor 给的名字，HTML 下已是小写）
string_map collect_attributes(lxb_dom_element_t* element)
{
    string_map attrs;
    for(lxb_dom_attr_t* attr = lxb_dom_element_first_attribute(element); attr; attr = lxb_dom_element_next_attribute(attr))
    {
        size_t             name_len = 0;
        size_t             value_len = 0;
        const lxb_char_t* name = lxb_dom_attr_qualified_name(attr, &name_len);
        const lxb_char_t* value = lxb_dom_attr_value(attr, &value_len);
        if(!name || name_len == 0) continue;

        std::string key(reinterpret_cast<const char*>(name), name_len);
        std::string val = value ? std::string(reinterpret_cast<const char*>(value), value_len) : std::string();
        attrs[key]      = val;
    }
    return attrs;
}

// Ant Design 5/The modern component library extensively uses the`inset: 0`abbreviation to fill fixed/absolute containers.
// (Wrap, mask, Drawer, Spin mask of Modal). litehtml only recognizes top/right/bottom/left,
// If the abbreviation`inset`is not recognized,`.ant-modal-wrap`will be left in the general stream (the pop-up window will drop to the bottom of the page).
// Here,`inset`is expanded into four side attributes; when the value is 0, 100% width and height are added.
// This is because litehtml's fixed positioning does not stretch the box using four edges like a browser does.
// Ant Design 5 / 现代组件库大量使用 `inset:0` 简写来铺满 fixed/absolute 容器
// （Modal 的 wrap、mask，Drawer、Spin 遮罩）。litehtml 只认 top/right/bottom/left，
// 不认 `inset` 简写，会把 `.ant-modal-wrap` 留在普通流里（弹窗落到页面底部）。
// 这里把 `inset` 简写展开成四条边属性；取值是 0 时再补 100% 宽高，
// 因为 litehtml 的 fixed 定位不会像浏览器那样用四条边拉伸盒子。
static std::string expand_inset_shorthand(const std::string& css)
{
    std::string out;
    out.reserve(css.size() + 64);
    size_t i = 0;
    while(i < css.size())
    {
        if(css.compare(i, 6, "inset:") == 0 && (i == 0 || !(isalnum((unsigned char) css[i - 1]) || css[i - 1] == '-')))
        {
            size_t start = i + 6;
            size_t end   = start;
            while(end < css.size() && css[end] != ';' && css[end] != '}') end++;
            std::string value = css.substr(start, end - start);
            while(!value.empty() && (value.back() == ' ' || value.back() == '\t' || value.back() == '\n')) value.pop_back();
            while(!value.empty() && (value.front() == ' ' || value.front() == '\t' || value.front() == '\n')) value.erase(value.begin());

            std::vector<std::string> parts;
            size_t                   p = 0;
            while(p < value.size())
            {
                while(p < value.size() && (value[p] == ' ' || value[p] == '\t' || value[p] == '\n')) p++;
                size_t q = p;
                while(q < value.size() && value[q] != ' ' && value[q] != '\t' && value[q] != '\n') q++;
                if(q > p) parts.push_back(value.substr(p, q - p));
                p = q;
            }
            if(parts.empty()) parts.push_back("0");
            std::string top    = parts[0];
            std::string right  = parts.size() >= 2 ? parts[1] : top;
            std::string bottom = parts.size() >= 3 ? parts[2] : top;
            std::string left   = parts.size() >= 4 ? parts[3] : right;
            out += "top:" + top + ";right:" + right + ";bottom:" + bottom + ";left:" + left + ";";
            // Full 0 fill: The browser stretches to all four sides, but litehtml does not; it pads the width and height.
            // 全 0 铺满：浏览器靠四边拉伸，litehtml 不会，补宽高
            if(top == "0" || top == "0px")
                out += "width:100%;height:100%;";
            i = end;
            continue;
        }
        out += css[i++];
    }
    return out;
}

// Phase 24: This downgrade has been disabled (the function is retained only for historical reference and is no longer called).
// At the beginning, litehtml did not have opacity, and the elements of`opacity: 0`were still rendered as opaque.
// Ant's`.ant-spin-container: : after`white mask covers the entire table in white, so on the bridge layer
// Add`visibility: hidden`impersonating"Invisible but Placeholder".
// Later, opacity was actually incorporated into the rendering (`css.get_effective_opacity()`multiplied layer by layer),
// This downgrade has instead become an error: Any component that has`opacity: 0`written in it will be permanently hidden,
// Even if JS later changes the opacity to 1, it still won't come back – Eruda's panel class is exactly
// `opacity: 0`+`transition`, after expanding, set opacity: 1, but visibility is still hidden.
// So, the DOM dimensions are all correct, but there isn't a single pixel in the image.
// 阶段24：这条降级已经停用（函数保留只为说明历史，不再被调用）。
// 当初 litehtml 没有 opacity，`opacity:0` 的元素照样按不透明画出来，
// Ant 的 `.ant-spin-container::after` 白色遮罩把整张表格盖白，所以在桥层
// 追加 `visibility:hidden` 冒充"不可见但占位"。
// 后来 opacity 真的进了绘制（`css.get_effective_opacity()` 逐层相乘），
// 这条降级反而变成了错误：任何写了 `opacity:0` 的组件会被永久隐藏，
// 即使 JS 后来把 opacity 改成 1 也回不来——Eruda 的面板类正是
// `opacity:0` + `transition`，展开后设 opacity:1，visibility 却还是 hidden，
// 于是 DOM 尺寸全对、画面一个像素都没有。
static bool has_zero_opacity(const std::string& body)
{
    size_t i = 0;
    while((i = body.find("opacity", i)) != std::string::npos)
    {
        if(i > 0 && (isalnum((unsigned char) body[i - 1]) || body[i - 1] == '-' || body[i - 1] == '_'))
        {
            i += 7;
            continue;
        }
        size_t p = i + 7;
        while(p < body.size() && isspace((unsigned char) body[p])) p++;
        if(p >= body.size() || body[p] != ':')
        {
            i += 7;
            continue;
        }
        p++;
        while(p < body.size() && isspace((unsigned char) body[p])) p++;
        if(p < body.size() && body[p] == '0')
        {
            size_t q = p + 1;
            bool   all_zero = true;
            if(q < body.size() && body[q] == '.')
            {
                q++;
                while(q < body.size() && isdigit((unsigned char) body[q]))
                {
                    if(body[q] != '0') all_zero = false;
                    q++;
                }
            }
            if(all_zero && (q >= body.size() || !(isalnum((unsigned char) body[q]) || body[q] == '.'))) return true;
        }
        i += 7;
    }
    return false;
}

static std::string hide_opacity_zero_css_unused(const std::string& css)
{
    struct frame
    {
        size_t open;
        bool   nested;
    };
    std::vector<frame> stack;
    std::string        out;
    out.reserve(css.size() + 128);
    for(size_t i = 0; i < css.size(); i++)
    {
        char c = css[i];
        if(c == '{')
        {
            if(!stack.empty()) stack.back().nested = true;
            stack.push_back({i, false});
            out += c;
            continue;
        }
        if(c == '}')
        {
            if(!stack.empty())
            {
                frame f = stack.back();
                stack.pop_back();
                // Only pure declaration blocks are processed; outer blocks like@media with nesting are skipped.
                // 只有纯声明块才处理；@media 之类的外层块带嵌套，跳过
                if(!f.nested && has_zero_opacity(css.substr(f.open + 1, i - f.open - 1)))
                    out += ";visibility:hidden";
            }
            out += c;
            continue;
        }
        out += c;
    }
    return out;
}

/* 没有 `content` 的 `::before/::after` 规则不生成伪元素盒（CSS 规范如此）。
 * litehtml 的 apply_stylesheet 只要选择器命中就创建 el_before/el_after，哪怕该规则
 * 只写了 box-sizing。Ant 的 CSS-in-JS 里有一条
 *   [class^="ant-table"] [class^="ant-table"]::before{box-sizing:border-box}
 * 作用在每个 tbody 行上，于是每行最前面多出一个空单元格，正文整体右移一列。
 * 这里按规范把这类选择器从规则里剔除；带 content 的规则原样保留。 */
static bool has_content_property(const std::string& body)
{
    size_t i = 0;
    while((i = body.find("content", i)) != std::string::npos)
    {
        if(i > 0 && (isalnum((unsigned char) body[i - 1]) || body[i - 1] == '-' || body[i - 1] == '_'))
        {
            i += 7;
            continue;
        }
        size_t p = i + 7;
        while(p < body.size() && isspace((unsigned char) body[p])) p++;
        if(p < body.size() && body[p] == ':') return true;
        i += 7;
    }
    return false;
}

static std::string strip_pseudo_from_selector(const std::string& selector)
{
    std::vector<std::string> parts;
    std::string              part;
    int                      depth = 0;
    bool                     quoted = false;
    char                     quote = 0;
    for(size_t i = 0; i < selector.size(); i++)
    {
        char c = selector[i];
        if(quoted)
        {
            part += c;
            if(c == quote) quoted = false;
            continue;
        }
        if(c == '"' || c == '\'')
        {
            quoted = true;
            quote  = c;
            part += c;
            continue;
        }
        if(c == '(' || c == '[')
            depth++;
        else if(c == ')' || c == ']')
            depth--;
        if(c == ',' && depth == 0)
        {
            parts.push_back(part);
            part.clear();
            continue;
        }
        part += c;
    }
    parts.push_back(part);

    std::string out;
    for(const auto& p : parts)
    {
        std::string low = p;
        for(auto& ch : low) ch = (char) tolower((unsigned char) ch);
        if(low.find("::before") != std::string::npos || low.find("::after") != std::string::npos) continue;
        if(!out.empty()) out += ",";
        out += p;
    }
    return out;
}

static std::string strip_contentless_pseudo_css(const std::string& css);

static std::string strip_contentless_pseudo_block(const std::string& prelude, const std::string& body)
{
    std::string low = prelude;
    for(auto& ch : low) ch = (char) tolower((unsigned char) ch);
    if(low.find("::before") == std::string::npos && low.find("::after") == std::string::npos) return "";
    if(has_content_property(body)) return "";
    std::string sel = strip_pseudo_from_selector(prelude);
    // The entire rule is a pseudo-element selector with no content: Discard
    // 整条规则都是无 content 的伪元素选择器：丢弃
    if(sel.empty()) return " ";
    return sel + "{" + body + "}";
}

static std::string strip_contentless_pseudo_css(const std::string& css)
{
    std::string out;
    out.reserve(css.size());
    size_t seg_start = 0;
    size_t i         = 0;
    while(i < css.size())
    {
        if(css[i] == '{')
        {
            size_t close = i + 1;
            int    depth = 1;
            bool   quoted = false;
            char   quote  = 0;
            while(close < css.size() && depth > 0)
            {
                char c = css[close];
                if(quoted)
                {
                    if(c == quote) quoted = false;
                } else if(c == '"' || c == '\'')
                {
                    quoted = true;
                    quote  = c;
                } else if(c == '{')
                    depth++;
                else if(c == '}')
                    depth--;
                close++;
            }
            // Unbalanced parentheses, leave as is
            // 括号不平衡，保持原样
            if(depth != 0)
            {
                out += css.substr(seg_start);
                return out;
            }
            std::string prelude = css.substr(seg_start, i - seg_start);
            std::string body    = css.substr(i + 1, close - i - 2);
            std::string trimmed = prelude;
            while(!trimmed.empty() && isspace((unsigned char) trimmed.front())) trimmed.erase(trimmed.begin());
            if(!trimmed.empty() && trimmed[0] == '@')
            {
                out += prelude + "{" + strip_contentless_pseudo_css(body) + "}";
            } else
            {
                std::string replacement = strip_contentless_pseudo_block(prelude, body);
                out += replacement.empty() ? prelude + "{" + body + "}" : replacement;
            }
            i         = close;
            seg_start = close;
        } else
            i++;
    }
    out += css.substr(seg_start);
    return out;
}

// Component library compatible style: Only matches the class names of Ant Design 5; regular pages are not affected.
// These overrides were originally written in tests/corpus/react-admin/index.html, and are now uploaded to the engine.
// Any Ant 5 project that is opened will take effect immediately.
// 组件库兼容样式：只匹配 Ant Design 5 的类名，普通页面不受影响。
// 这些覆盖原来写在 tests/corpus/react-admin/index.html 里，现在上收到引擎，
// 任何 Ant 5 项目打开都直接生效。
static std::string ant_compat_css()
{
    std::string css;
    css +=
        ".ant-table-measure-row{display:none!important}"
        ".ant-form-item-row{display:block!important}"
        ".ant-form-item-label{display:block!important;padding:0 0 8px!important}"
        ".ant-form-item-label>label{display:block!important;height:auto!important;"
        "color:#1f2937!important;font-size:14px!important;line-height:22px!important}"
        ".ant-form-item-control-input{min-height:32px!important;display:flex!important;align-items:center!important}"
        ".ant-input{height:32px!important;line-height:22px!important;box-sizing:border-box!important}"
        // The flex percentage of Row/Col is not stably allocated in litehtml. Rows are directly returned to block level + columns are floated.
        // Row/Col 的 flex 百分比在 litehtml 里分配不稳，直接把行退回块级 + 列浮动。
        ".ant-row{display:block!important}"
        ".ant-row::after{content:\"\";display:block;clear:both}"
        ".ant-row>.ant-col{float:left!important;min-height:1px!important}";
    // Ant's Row/Col uses flex's percentage basis, and litehtml's flex allocation is unstable for percentages;
    // Directly add width/max-width/flex-basis to grids 1–24. Responsive.ant-col-sm-* is not included here.
    // Ant 的 Row/Col 用 flex 的百分比 basis，litehtml 的 flex 分配对百分比不稳；
    // 直接给 1–24 栅格补 width/max-width/flex-basis。响应式 .ant-col-sm-* 不在此列。
    char buf[160];
    for(int span = 1; span <= 24; span++)
    {
        double pct = span * 100.0 / 24.0;
        std::snprintf(buf, sizeof(buf),
                      ".ant-col-%d{width:%.6f%%!important;max-width:%.6f%%!important;flex:0 0 %.6f%%!important}",
                      span, pct, pct, pct);
        css += buf;
    }
    return css;
}

void append_text_node(lxb_dom_node_t* node, const document::ptr& doc, element::ptr parent,
                      document_container* container, bool split)
{
    // Stage 8 Final Edits: Originally used lxb_dom_node_text_content()here, and the text volume is counted each time it is rebuilt.
    // One block is missing in the DOM pool (see note collect_text at the top of the file). Change to zero-allocation read.
    // 阶段8 收尾修：这里原来用 lxb_dom_node_text_content()，每重建一次就按文本量
    // 在 DOM 池里漏一块（见文件上方 collect_text 的注释）。改成零分配读取。
    std::string text;
    collect_text(node, text);
    if(text.empty()) return;
    if(!split)
    {
        parent->appendChild(std::make_shared<el_text>(text.c_str(), doc));
        return;
    }

    // Split_text is a virtual function of document_container. If the container has customized word segmentation rules, it will automatically follow them here.
    // Ensure that the same set of line-breaking strategies is used for the gumbo path.
    // split_text 是 document_container 的虚函数，容器若自定义了分词规则，这里自动跟随，
    // 保证与 gumbo 路径用的是同一套断行策略。
    container->split_text(
        text.c_str(),
        [&](const char* word) { parent->appendChild(std::make_shared<el_text>(word, doc)); },
        [&](const char* space) { parent->appendChild(std::make_shared<el_space>(space, doc)); });
}

// Recursive construction: Convert the child nodes of Lexbor's parent node into litehtml child elements and attach them to lite_parent
// 递归构建：把 Lexbor 的 parent 节点的子节点翻成 litehtml 子元素，挂到 lite_parent 上
void build_children(lxb_dom_node_t* lex_parent, const document::ptr& doc, element::ptr lite_parent,
                    document_container* container, bool split, pending_element_map* map,
                    const std::string& base_url, const std::string& internal_head_styles)
{
    for(lxb_dom_node_t* child = lex_parent->first_child; child; child = child->next)
    {
        switch(child->type)
        {
        case LXB_DOM_NODE_TYPE_ELEMENT:
            {
                lxb_dom_element_t* element = lxb_dom_interface_element(child);

                size_t            tag_len = 0;
                const lxb_char_t* tag_name = lxb_dom_element_local_name(element, &tag_len);
                if(!tag_name || tag_len == 0)
                {
                    // No local name (e.g., abnormal tag), consistent with the Gumbo path: Skip
                    // 无本地名（例如异常标签），与 gumbo 路径一致：跳过
                    break;
                }
                std::string tag(reinterpret_cast<const char*>(tag_name), tag_len);

                string_map attrs = collect_attributes(element);

                element::ptr created = doc->create_element(tag.c_str(), attrs);
                if(!created) break;

                // Add to the lookup table: After obtaining the litehtml element through a hit test, it should be possible to retrieve the Lexbor node.
                // 记进对照表：命中测试拿到 litehtml 元素后要能找回 Lexbor 节点
                if(map) map->emplace_back(created, child);

                // <style>: The entire paragraph CSS When a text node is given to litehtml, first expand the`inset`abbreviation.
                // Cannot go with split_text – CSS will be split into a bunch of words, and the complete statement string cannot be obtained.
                // <style>：整段 CSS 当一个文本节点给 litehtml，先展开 `inset` 简写。
                // 不能走 split_text——CSS 会被拆成一堆词，且拿不到完整声明串。
                if(tag == "style")
                {
                    std::string css;
                    collect_text(child, css);
                    // Stage 25: Scan@font-face (inline data URI font) first. Must be done before
                    // Before rewriting the following two lines – they only recognize selectors and declarations, with no guarantee for at-rules.
                    // 阶段25：先按原文扫 @font-face（内联 data URI 字体）。必须赶在
                    // 下面两条改写之前——它们只认选择器与声明，对 at-rule 没有保证。
                    if(!css.empty()) font_face_scan_css_with_base(css.c_str(), css.size(), base_url.c_str());
                    css = strip_contentless_pseudo_css(expand_inset_shorthand(css));
                    if(!css.empty()) created->appendChild(std::make_shared<el_text>(css.c_str(), doc));
                    if(lite_parent) lite_parent->appendChild(created);
                    break;
                }

                // The text in<script>is not involved in word segmentation (explicitly set parse TextNode =false in create_node)
                // <script> 里的文本不参与分词（create_node 里显式置 parseTextNode=false）
                bool child_split = split && tag != "script";
                build_children(child, doc, created, container, child_split, map, base_url, internal_head_styles);
                // Keep compatibility CSS in the render tree, not the script-visible DOM.
                // 兼容样式只放在渲染树中，不暴露给脚本可见的 DOM。
                if(tag == "head" && !internal_head_styles.empty())
                {
                    string_map attrs;
                    attrs["id"] = "miniele-compat";
                    element::ptr style = doc->create_element("style", attrs);
                    if(style)
                    {
                        style->appendChild(std::make_shared<el_text>(internal_head_styles.c_str(), doc));
                        created->appendChild(style);
                    }
                }

                if(lite_parent) lite_parent->appendChild(created);
            }
            break;

        case LXB_DOM_NODE_TYPE_TEXT:
            if(lite_parent) append_text_node(child, doc, lite_parent, container, split);
            break;

        case LXB_DOM_NODE_TYPE_CDATA_SECTION:
            {
                std::string text;
                collect_text(child, text);
                if(lite_parent && !text.empty())
                {
                    element::ptr cdata = std::make_shared<el_cdata>(doc);
                    cdata->set_data(text.c_str());
                    lite_parent->appendChild(cdata);
                }
            }
            break;

        case LXB_DOM_NODE_TYPE_COMMENT:
            {
                std::string text;
                collect_text(child, text);
                if(lite_parent && !text.empty())
                {
                    element::ptr comment = std::make_shared<el_comment>(doc);
                    comment->set_data(text.c_str());
                    lite_parent->appendChild(comment);
                }
            }
            break;

        default:
            // Nodes such as processing instructions have no meaning for layout and will be skipped.
            // 处理指令等节点对布局没有意义，跳过
            break;
        }
    }
}
} // namespace

litehtml::document::ptr lexbor_build_document(lxb_html_document_t* lex_doc, litehtml::document_container* container,
                                              const std::string& master_styles, const std::string& user_styles,
                                              element_node_map* map, const std::string& base_url,
                                              const std::string& internal_head_styles)
{
    if(!lex_doc || !container) return nullptr;
    if(map) map->clear();
    pending_element_map pending;

    document::ptr doc = std::make_shared<document>(container);

    // Must be set before create_element: html_tag: : set_attr will determine how the property is handled based on the mode
    // 必须在 create_element 之前设置：html_tag::set_attr 会按模式决定属性处理方式
    doc->set_document_mode(map_document_mode(lex_doc->dom_document.compat_mode));

    // Root element: The last element child node of the document node (corresponding to gumbo's root_elements.back ())
    // 根元素：文档节点的最后一个元素子节点（对应 gumbo 的 root_elements.back()）
    lxb_dom_node_t* lex_root = lxb_dom_interface_node(&lex_doc->dom_document);
    element::ptr    root;
    for(lxb_dom_node_t* child = lex_root->first_child; child; child = child->next)
    {
        if(child->type != LXB_DOM_NODE_TYPE_ELEMENT) continue;

        lxb_dom_element_t* element = lxb_dom_interface_element(child);
        size_t             tag_len = 0;
        const lxb_char_t*  tag_name = lxb_dom_element_local_name(element, &tag_len);
        if(!tag_name || tag_len == 0) continue;

        std::string tag(reinterpret_cast<const char*>(tag_name), tag_len);
        string_map  attrs = collect_attributes(element);

        element::ptr created = doc->create_element(tag.c_str(), attrs);
        if(created)
        {
            if(map) pending.emplace_back(created, child);
            build_children(child, doc, created, container, true, map ? &pending : nullptr, base_url,
                           internal_head_styles);
            // The later one overrides the earlier one, consistent with gumbo's back()
            // 后出现的覆盖先出现的，与 gumbo 取 back() 一致
            root = created;
        }
    }

    if(!root)
    {
        std::fprintf(stderr, "[lexbor] 未找到根元素（html），放弃本次解析\n");
        return nullptr;
    }

    doc->finalize_from_external_root(root, master_styles, user_styles + "\n" + ant_compat_css());
    if(map)
    {
        // Some litehtml parents reject or consume children; only retain mappings for the final tree.
        // 部分 litehtml 父节点会拒绝或消耗子节点；只保留最终树中元素的映射。
        std::unordered_set<const element*> reachable;
        std::vector<element::ptr> stack{root};
        while(!stack.empty())
        {
            element::ptr current = std::move(stack.back());
            stack.pop_back();
            if(!reachable.insert(current.get()).second) continue;
            for(const auto& child : current->children()) stack.push_back(child);
        }
        map->reserve(pending.size());
        for(const auto& entry : pending)
        {
            auto el = entry.first.lock();
            if(el && reachable.count(el.get())) map->emplace_back(el.get(), entry.second);
        }
    }
    return doc;
}

lxb_html_document_t* lexbor_parse(const char* html)
{
    if(!html) return nullptr;

    lxb_html_document_t* lex_doc = lxb_html_document_create();
    if(!lex_doc)
    {
        std::fprintf(stderr, "[lexbor] 文档对象创建失败\n");
        return nullptr;
    }

    lxb_status_t status = lxb_html_document_parse(lex_doc, reinterpret_cast<const lxb_char_t*>(html), std::strlen(html));
    if(status != LXB_STATUS_OK)
    {
        std::fprintf(stderr, "[lexbor] HTML 解析失败，状态码 %d\n", (int) status);
        lxb_html_document_destroy(lex_doc);
        return nullptr;
    }
    return lex_doc;
}

void lexbor_free_document(lxb_html_document_t* document)
{
    if(document) lxb_html_document_destroy(document);
}

litehtml::document::ptr parse_html_with_lexbor(const char* html, litehtml::document_container* container,
                                               const std::string& master_styles, const std::string& user_styles)
{
    lxb_html_document_t* lex_doc = lexbor_parse(html);
    if(!lex_doc) return nullptr;

    document::ptr doc = lexbor_build_document(lex_doc, container, master_styles, user_styles);

    // One-time use: Release DOM after building the tree; the litehtml side does not hold the Lexbor pointer
    // 一次性用法：建完树就释放 DOM；litehtml 侧不持有 Lexbor 指针
    lxb_html_document_destroy(lex_doc);
    return doc;
}
lxb_dom_node_t* lexbor_node_for_element(const element_node_map& map, const litehtml::element* element)
{
    const litehtml::element* cursor = element;
    while(cursor)
    {
        for(const auto& kv : map)
        {
            if(kv.first == cursor) return kv.second;
        }
        auto parent = cursor->parent();
        cursor      = parent.get();
    }
    return nullptr;
}

// Stage 10: Reverse lookup (node → element). **Only recognize exact matches**: JS The node obtained must have been registered when the tree was built.
// Element node; if it cannot be found, it means that this node is not an element (text, comment), or its parent is an anonymous box,
// In neither case should there be a scroll position.
// 阶段10：反查（节点 → 元素）。**只认精确匹配**：JS 拿到的节点一定是建树时登记过的
// 元素节点；查不到就说明这个节点不是元素（文本、注释），或者它的父级是匿名盒，
// 这两种情况都不该有滚动位置。
litehtml::element* lexbor_element_for_node(const element_node_map& map, lxb_dom_node_t* node)
{
    if(!node) return nullptr;
    for(const auto& kv : map)
    {
        if(kv.second == node) return kv.first;
    }
    return nullptr;
}

// Stage 7: The document node itself. In Lexbor's document, dom_document is the first member,
// Using lxb_dom_interface_node to retrieve the pointer to the"Node View"is the end point of the event bubbling.
// 阶段7：文档节点本身。Lexbor 的 document 里 dom_document 是第一个成员，
// 用 lxb_dom_interface_node 取回"节点视角"的指针就是事件的冒泡终点。
lxb_dom_node_t* lexbor_document_node(lxb_html_document_t* document)
{
    if(!document) return nullptr;
    return lxb_dom_interface_node(&document->dom_document);
}

// Stage 8: Node fingerprint (FNV -1a 32 bits). Only hash"the element's attributes + direct text",
// See the header file for the reason; here, no litehtml elements are intentionally dereferenced. At most, bad pointers cannot be found.
// 阶段8：节点指纹（FNV-1a 32 位）。只混"该元素属性 + 直属文本"，
// 理由见头文件；这里刻意不解引用任何 litehtml 元素，坏指针最多是查不到。
uint32_t lexbor_node_signature(lxb_dom_node_t* node)
{
    uint32_t h = 2166136261u;
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) return 0;

    auto mix = [&h](const void* data, size_t len) {
        const unsigned char* p = static_cast<const unsigned char*>(data);
        for(size_t i = 0; i < len; ++i)
        {
            h ^= p[i];
            h *= 16777619u;
        }
    };

    lxb_dom_element_t* element = lxb_dom_interface_element(node);
    for(lxb_dom_attr_t* attr = lxb_dom_element_first_attribute(element); attr;
         attr                = lxb_dom_element_next_attribute(attr))
    {
        size_t            name_len  = 0;
        size_t            value_len = 0;
        const lxb_char_t* name      = lxb_dom_attr_qualified_name(attr, &name_len);
        const lxb_char_t* value     = lxb_dom_attr_value(attr, &value_len);
        if(name) mix(name, name_len);
        if(value) mix(value, value_len);
    }

    for(lxb_dom_node_t* child = node->first_child; child; child = child->next)
    {
        if(child->type != LXB_DOM_NODE_TYPE_TEXT) continue;
        // Stage 8 Final Touch-up: Here, it is also changed to zero-allocation direct read (previously, each snapshot would miss a portion of the text, corresponding to DOM pool memory).
        // 阶段8 收尾修：这里也换成零分配直读（原来每次拍快照都按文本量漏一块 DOM 池内存）
        lxb_dom_character_data_t* d = lxb_dom_interface_character_data(child);
        if(d && d->data.data) mix(d->data.data, d->data.length);
    }
    return h;
}

size_t lexbor_node_text(lxb_dom_node_t* node, std::string& out)
{
    out.clear();
    collect_text(node, out);
    return out.size();
}

/* ---------------- 阶段12 第二片：焦点链的三个 DOM 查询 ---------------- */

bool lexbor_node_is_element(lxb_dom_node_t* node)
{
    return node && node->type == LXB_DOM_NODE_TYPE_ELEMENT;
}

// Stage 16, Part 2: Parent Node (One Step). The parent of the document root node is nullptr, and returning it also gives nullptr as is.
// 阶段16 第二片：父节点（一步）。文档根节点的 parent 是 nullptr，返回它也照原样给 nullptr。
lxb_dom_node_t* lexbor_node_parent(lxb_dom_node_t* node)
{
    return node ? node->parent : nullptr;
}

bool lexbor_node_attr(lxb_dom_node_t* node, const char* name, std::string& out)
{
    out.clear();
    if(!lexbor_node_is_element(node) || !name) return false;

    lxb_dom_element_t* element = lxb_dom_interface_element(node);
    lxb_dom_attr_t*    attr    = lxb_dom_element_attr_by_name(
        element, reinterpret_cast<const lxb_char_t*>(name), std::strlen(name));
    if(!attr) return false;
    // The value of the Boolean attribute (disabled/readonly/checked …) is NULL, get_attribute will return NULL
    // As a result, it was mistakenly judged as"This attribute does not exist"(encountered during actual testing of the twelfth section in Phase 17). Based on the determination of the existence of attr, the value is assigned an empty string.
    // 布尔属性（disabled / readonly / checked …）的 value 是 NULL，get_attribute 会返回 NULL
    // 从而被误判成"没这个属性"（阶段17 第十二片实测踩到）。按 attr 存在判定，值给空串。
    size_t            len   = 0;
    const lxb_char_t* value = lxb_dom_attr_value(attr, &len);
    out.assign(value ? reinterpret_cast<const char*>(value) : "", len);
    return true;
}

namespace
{
// Tag name comparison (The HTML tag name in Lexbor is already in lowercase, so it is compared directly)
// 标签名比较（Lexbor 里 HTML 标签名已小写，所以直接比）
bool tag_is(lxb_dom_node_t* node, const char* tag)
{
    size_t            len  = 0;
    const lxb_char_t* name = lxb_dom_element_local_name(lxb_dom_interface_element(node), &len);
    return name && len == std::strlen(tag) && std::memcmp(name, tag, len) == 0;
}

// Can this element be tabbed to? The browser rules also include"invisible elements do not participate,"but this project cannot access them.
// Computed style (that's on the litehtml side), so just judge by the DOM attribute – don't let the page itself
// Just write tabindex for hidden elements.
// Note: `tabindex="-1"`is"focusable with focus(), but not in the tab order."This is also the case here.
// 这个元素能不能被 Tab 到。浏览器规则里还有"不可见的不参与"，但本工程拿不到
// computed style（那是 litehtml 侧的事），所以只按 DOM 属性判——页面自己别把
// 隐藏元素写 tabindex 就行。
// 注意：`tabindex="-1"` 是"能用 focus() 聚焦、但不进 Tab 顺序"，这里也是这个口径。
bool tabbable(lxb_dom_node_t* node)
{
    if(!lexbor_node_is_element(node)) return false;

    std::string v;
    if(lexbor_node_attr(node, "tabindex", v))
    {
        // Invalid value (empty string/non-numeric) is treated as 0 – browsers do the same.
        // 值不合法（空串/非数字）按 0 处理——浏览器也这么干
        char*        end = nullptr;
        const long   n   = v.empty() ? 0 : std::strtol(v.c_str(), &end, 10);
        return n >= 0;
    }
    if(tag_is(node, "a")) return lexbor_node_attr(node, "href", v);
    if(tag_is(node, "input") || tag_is(node, "button") || tag_is(node, "select") || tag_is(node, "textarea"))
    {
        // Phase 17, Part 12: Disabled controls are not included in the tab order (browser standard).
        // 阶段17 第十二片：disabled 控件不进 Tab 顺序（浏览器口径）。
        return !lexbor_node_attr(node, "disabled", v);
    }
    // Stage 17 Part 12: contenteditable can be focused with Tab.
    // 阶段17 第十二片：contenteditable 可 Tab 聚焦。
    if(lexbor_node_attr(node, "contenteditable", v))
        return v.empty() || v == "true" || v == "plaintext-only";
    return false;
}

void collect_tabbables(lxb_dom_node_t* node, std::vector<lxb_dom_node_t*>& out)
{
    if(!node) return;
    if(tabbable(node)) out.push_back(node);

    // Preorder traversal is the document order (consistent with the browser tab order; this project does not handle the positive number sorting of tabindex,
    // That's for v2 – all pages are currently 0/default)
    // 先序遍历即文档顺序（与浏览器 Tab 顺序一致；本工程不处理 tabindex 的正数排序，
    // 那是 v2 的事——现在的页面都是 0/缺省）
    for(lxb_dom_node_t* child = node->first_child; child; child = child->next)
        collect_tabbables(child, out);
}
} // namespace

void lexbor_collect_tabbables(lxb_dom_node_t* root, std::vector<lxb_dom_node_t*>& out)
{
    out.clear();
    collect_tabbables(root, out);
}

/* ---------------- 阶段12 第三片：输入框的文本值 ---------------- */

bool lexbor_node_tag_is(lxb_dom_node_t* node, const char* tag)
{
    if(!lexbor_node_is_element(node) || !tag) return false;
    size_t            len  = 0;
    const lxb_char_t* name = lxb_dom_element_local_name(lxb_dom_interface_element(node), &len);
    return name && len == std::strlen(tag) && std::memcmp(name, tag, len) == 0;
}

bool lexbor_node_set_text(lxb_dom_node_t* node, const char* text, size_t len)
{
    if(!lexbor_node_is_element(node) || !text) return false;

    // There is already a text child node: replace its data in place (offset 0, count = old length).
    // Note that the semantic requirement of textContent is to"remove the remaining child nodes". This project only modifies the first text node —
    // There is only one text node in`<input>`, and other elements do not follow this path either when using set_text.
    // 已经有一个文本子节点：原地替换它的 data（offset 0、count = 旧长度）。
    // 注意 textContent 语义要求"干掉其余子节点"，本工程只改第一个文本节点——
    // `<input>` 里本来就只有这一个文本节点，别的元素走 set_text 也不是这条路径。
    for(lxb_dom_node_t* child = node->first_child; child; child = child->next)
    {
        if(child->type != LXB_DOM_NODE_TYPE_TEXT) continue;
        lxb_dom_character_data_t* d = lxb_dom_interface_character_data(child);
        if(!d) break;
        return lxb_dom_character_data_replace(d, reinterpret_cast<const lxb_char_t*>(text), len, 0,
                                             d->data.length) == LXB_STATUS_OK;
    }

    // No text child node: Create one and attach it (only occurs once when"empty input field has a value for the first time").
    // 没有文本子节点：建一个挂上去（只在"空输入框第一次有值"时发生一次）
    if(!node->owner_document) return false;
    lxb_dom_text_t* t =
        lxb_dom_document_create_text_node(node->owner_document, reinterpret_cast<const lxb_char_t*>(text), len);
    if(!t) return false;
    return lxb_dom_node_append_child(node, lxb_dom_interface_node(t)) == LXB_DOM_EXCEPTION_OK;
}

// `<input value="abc">`→ Text child node. Preorder traversal; if an input without a text child node is encountered, it is added.
// `<input value="abc">` → 文本子节点。先序遍历，碰到没有文本子节点的 input 就补上。
void lexbor_init_input_values(lxb_dom_node_t* root)
{
    if(!root) return;

    if(lexbor_node_tag_is(root, "input"))
    {
        bool has_text = false;
        for(lxb_dom_node_t* child = root->first_child; child && !has_text; child = child->next)
            if(child->type == LXB_DOM_NODE_TYPE_TEXT) has_text = true;

        if(!has_text)
        {
            std::string value;
            if(lexbor_node_attr(root, "value", value) && !value.empty())
                lexbor_node_set_text(root, value.c_str(), value.size());
        }
    }

    for(lxb_dom_node_t* child = root->first_child; child; child = child->next) lexbor_init_input_values(child);
}
} // namespace mini_ele
