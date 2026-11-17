/*
 * lexbor_bridge.h —— Lexbor DOM ↔ litehtml element 树的桥接（阶段2 引入，阶段3 扩展）
 *
 * 规矩依据：
 *  - R1：不修改任何第三方库源码，所以桥接只"调用"litehtml 的公开接口
 *        （document::create_element / element::appendChild / document::finalize_from_external_root），
 *        绝不改动 litehtml 内部解析路径。
 *  - R2：主循环与帧缓冲只在 main.c；本文件不碰 SDL、不碰画布。
 *
 * 阶段3 起把"解析"和"建树"拆成两步：
 *   lexbor_parse()        解析 HTML，返回一棵**可长期持有、可被 JS 修改**的 DOM；
 *   lexbor_build_document()  随时把这棵 DOM 翻成 litehtml 文档（JS 改完 DOM 后重建用）。
 *   两步分开的原因：litehtml 的 rebuild_render_tree() 是私有的，改完 DOM 只能整棵重建。
 */
#ifndef WEBGLANCE_LEXBOR_BRIDGE_H
#define WEBGLANCE_LEXBOR_BRIDGE_H

#include <litehtml.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

/* 前向声明就够了：不想把 lexbor 的 C 头文件传染给每个包含者 */
struct lxb_html_document;
typedef struct lxb_html_document lxb_html_document_t;
struct lxb_dom_node;
typedef struct lxb_dom_node lxb_dom_node_t;

namespace mini_ele
{
/* litehtml 元素 → Lexbor 节点 的对照表（阶段4 命中测试用）。
 * litehtml 里没有"用户数据"挂钩，所以用旁表；重建一次文档就重填一次。 */
using element_node_map = std::vector<std::pair<litehtml::element*, lxb_dom_node_t*>>;

/* 解析 HTML，返回 Lexbor 文档（调用方持有，用 lexbor_free_document 释放）；失败返回 nullptr */
lxb_html_document_t* lexbor_parse(const char* html);

/* 释放 lexbor_parse 返回的文档 */
void lexbor_free_document(lxb_html_document_t* document);

/* 把 Lexbor DOM 翻成 litehtml 文档（含 finalize）。失败返回 nullptr。
 * 不销毁 Lexbor 文档——调用方可能还要继续改 DOM 再重建。
 * map 可传 nullptr；传了就把每个建出来的元素记进对照表。
 * base_url 用于解析 <style> 里 @font-face 的相对字体 URL；传空则只认绝对 URL。 */
litehtml::document::ptr lexbor_build_document(lxb_html_document_t*  document,
                                              litehtml::document_container* container,
                                              const std::string&    master_styles = litehtml::master_css,
                                              const std::string&    user_styles   = {},
                                              element_node_map*     map           = nullptr,
                                              const std::string&    base_url      = {});

/* 在对照表里查元素对应的 Lexbor 节点；查不到（匿名盒、文本片段）就顺着 parent 往上找。 */
lxb_dom_node_t* lexbor_node_for_element(const element_node_map& map, const litehtml::element* element);

/* 阶段10：反查——Lexbor 节点 → 它自己对应的 litehtml 元素（**不往上找**，只认精确匹配）。
 * 元素级 scrollTop / scrollLeft 要用它：JS 手里只有节点，litehtml 的 scroll_view 挂在元素上。
 * 为什么不能缓存返回值：每次重建都会换一批新元素，节点却不变；缓存等于拿着悬空指针。 */
litehtml::element* lexbor_element_for_node(const element_node_map& map, lxb_dom_node_t* node);

/* 阶段7：拿"文档节点"本身（事件投给 document、在 document 上挂监听器都要它）。
 * 单独给个函数是为了不让 lexbor 的 C 头文件传染到 page 层。 */
lxb_dom_node_t* lexbor_document_node(lxb_html_document_t* document);

/* 阶段8：局部重绘用的"节点指纹"。内容 = 该元素所有属性（名+值） + **直属**文本子节点。
 * 为什么不含后代文本：改一个字的 div 会让所有祖先的指纹一起变，脏区一路扩到整页，
 * 局部重绘就白做了。同一个 Lexbor 节点在两次重建之间指针不变，所以指纹可以直接
 * 当"这个元素的可见内容有没有变"的判据（配合 litehtml 侧盒子的坐标一起比）。
 * 返回 0 表示拿不到节点（调用方按"变了"处理）。 */
uint32_t lexbor_node_signature(lxb_dom_node_t* node);


/* 便捷入口：解析 + 建树 + 立刻释放 DOM（阶段2 的老用法，DOM 不需要复用时用这个） */
litehtml::document::ptr parse_html_with_lexbor(const char* html, litehtml::document_container* container,
                                               const std::string& master_styles = litehtml::master_css,
                                               const std::string& user_styles   = {});

/* 阶段8 收尾修：读节点可见文本（元素节点取整棵子树，文本节点取自身），**零分配**。
 * 用来替换 lxb_dom_node_text_content()——后者会在文档池里新建文本节点，DOM 活多久就占多久，
 * 是一轮重建约漏 5 KB 的根因（详见 lexbor_bridge.cpp 里的注释）。返回写入 out 的字节数。 */
size_t lexbor_node_text(lxb_dom_node_t* node, std::string& out);

/* 阶段12 第二片：焦点链要问 DOM 三件事。这三件都需要 Lexbor 的完整类型，而 page 层只拿
 * 得到不透明指针，所以由桥接层代答（R2：Lexbor 的头文件只出现在本文件的 .cpp 里）。
 *  lexbor_node_is_element：是不是元素节点（文本/注释/CDATA 都不算）。
 *  lexbor_node_attr：读属性值；返回 false 表示该节点没有这个属性。
 *  lexbor_collect_tabbables：按**文档顺序**（先序遍历）把"能 Tab 到的元素"收进 out——
 *      `[tabindex]` 且值 >= 0，或 `a[href]` / `button` / `input` / `select` / `textarea`。 */
bool lexbor_node_is_element(lxb_dom_node_t* node);
bool lexbor_node_attr(lxb_dom_node_t* node, const char* name, std::string& out);
void lexbor_collect_tabbables(lxb_dom_node_t* root, std::vector<lxb_dom_node_t*>& out);

/* 阶段16 第二片：父节点。page_litehtml.cpp 里 Lexbor 是**不透明**的（只有指针，没有结构体定义），
 * 而"点到的可能是输入框内部的文本节点，要往上找最近的 `<input>`"，所以把一步父指针挪到桥接层。 */
lxb_dom_node_t* lexbor_node_parent(lxb_dom_node_t* node);

/* 阶段12 第三片：输入框的值。
 *  lexbor_node_tag_is：标签名比较（HTML 标签已小写，直接比）。
 *  lexbor_node_set_text：把"唯一那个文本子节点"的数据整段换成 text；没有文本子节点就建一个。
 *      用 lxb_dom_character_data_replace() 原地改，**不新建节点**——每敲一个字就换一个文本节点
 *      会把 DOM 池一路撑大（阶段8 的内存事故就是这么来的）。 */
bool lexbor_node_tag_is(lxb_dom_node_t* node, const char* tag);
bool lexbor_node_set_text(lxb_dom_node_t* node, const char* text, size_t len);

/* 把 `<input value="...">` 的初值搬进它的文本子节点（没有文本子节点时）。
 * 为什么必须搬：litehtml 不认识 `<input>` 的 value 属性，只认 DOM 里的文字；
 * 不搬的话第一次画出来是个空框，而 JS 读 element.value 又是 "abc"，两边对不上。 */
void lexbor_init_input_values(lxb_dom_node_t* root);
} // namespace mini_ele

#endif // WEBGLANCE_LEXBOR_BRIDGE_H
