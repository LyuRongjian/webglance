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

// Forward declarations are sufficient: I don't want to propagate lexbor's C header files to every includer.
// 前向声明就够了：不想把 lexbor 的 C 头文件传染给每个包含者
struct lxb_html_document;
typedef struct lxb_html_document lxb_html_document_t;
struct lxb_dom_node;
typedef struct lxb_dom_node lxb_dom_node_t;

namespace mini_ele
{
// Litehtml element → Lexbor node correspondence table (for Phase 4 hit testing).
// There is no"user data"hook in litehtml, so a side table is used; the document is repopulated each time it is rebuilt.
// litehtml 元素 → Lexbor 节点 的对照表（阶段4 命中测试用）。
// litehtml 里没有"用户数据"挂钩，所以用旁表；重建一次文档就重填一次。
using element_node_map = std::vector<std::pair<litehtml::element*, lxb_dom_node_t*>>;

// Parse HTML and return the Lexbor document (held by the caller and released with lexbor_free_document); return nullptr on failure.
// 解析 HTML，返回 Lexbor 文档（调用方持有，用 lexbor_free_document 释放）；失败返回 nullptr
lxb_html_document_t* lexbor_parse(const char* html);

// Release the document returned by lexbor_parse
// 释放 lexbor_parse 返回的文档
void lexbor_free_document(lxb_html_document_t* document);

// Convert Lexbor DOM to a litehtml document (including finalize). Returns nullptr on failure.
// Do not destroy the Lexbor document — the caller may still need to continue modifying DOM and then rebuild it.
// The map can pass nullptr; if it does, each element created will be recorded in the lookup table.
// Base_url is used to parse the relative font URL of@font-face in<style>; if empty, only absolute URL is recognized.
// 把 Lexbor DOM 翻成 litehtml 文档（含 finalize）。失败返回 nullptr。
// 不销毁 Lexbor 文档——调用方可能还要继续改 DOM 再重建。
// map 可传 nullptr；传了就把每个建出来的元素记进对照表。
// base_url 用于解析 <style> 里 @font-face 的相对字体 URL；传空则只认绝对 URL。
litehtml::document::ptr lexbor_build_document(lxb_html_document_t*  document,
                                              litehtml::document_container* container,
                                              const std::string&    master_styles = litehtml::master_css,
                                              const std::string&    user_styles   = {},
                                              element_node_map*     map           = nullptr,
                                              const std::string&    base_url      = {},
                                              const std::string&    internal_head_styles = {});

// Look up the Lexbor node corresponding to the element in the lookup table; if it cannot be found (anonymous box, text fragment), search upwards along the parent.
// 在对照表里查元素对应的 Lexbor 节点；查不到（匿名盒、文本片段）就顺着 parent 往上找。
lxb_dom_node_t* lexbor_node_for_element(const element_node_map& map, const litehtml::element* element);

// Stage 10: Reverse lookup – Lexbor node → its corresponding litehtml element (**do not look up**, only recognize exact matches).
// The element-level scrollTop/scrollLeft should use it: JS Only has nodes, and litehtml's scroll_view is attached to the element.
// Why can't we cache the return value? Each rebuild replaces the elements with new ones, but the nodes remain unchanged. Caching is equivalent to holding a dangling pointer.
// 阶段10：反查——Lexbor 节点 → 它自己对应的 litehtml 元素（**不往上找**，只认精确匹配）。
// 元素级 scrollTop / scrollLeft 要用它：JS 手里只有节点，litehtml 的 scroll_view 挂在元素上。
// 为什么不能缓存返回值：每次重建都会换一批新元素，节点却不变；缓存等于拿着悬空指针。
litehtml::element* lexbor_element_for_node(const element_node_map& map, lxb_dom_node_t* node);

// Stage 7: Take the"document node"itself (both event dispatching to the document and attaching listeners to the document require it).
// A separate function is provided to prevent lexbor's C header files from spreading to the page layer.
// 阶段7：拿"文档节点"本身（事件投给 document、在 document 上挂监听器都要它）。
// 单独给个函数是为了不让 lexbor 的 C 头文件传染到 page 层。
lxb_dom_node_t* lexbor_document_node(lxb_html_document_t* document);

// Stage 8: "Node fingerprint"for partial repainting. Content = All attributes of the element (name + value) + **direct** text child nodes.
// Why it doesn't include descendant text: Changing a single-character div will change the fingerprints of all its ancestors, and the dirty area will expand all the way to the entire page.
// Partial repainting would be for nothing. The pointer of the same Lexbor node remains unchanged between two rebuilds, so the fingerprint can be directly
// The criterion of"Has the visible content of this element changed?"(compared with the coordinates of the litehtml side box).
// Returning 0 indicates that the node cannot be obtained (the caller processes it as"changed").
// 阶段8：局部重绘用的"节点指纹"。内容 = 该元素所有属性（名+值） + **直属**文本子节点。
// 为什么不含后代文本：改一个字的 div 会让所有祖先的指纹一起变，脏区一路扩到整页，
// 局部重绘就白做了。同一个 Lexbor 节点在两次重建之间指针不变，所以指纹可以直接
// 当"这个元素的可见内容有没有变"的判据（配合 litehtml 侧盒子的坐标一起比）。
// 返回 0 表示拿不到节点（调用方按"变了"处理）。
uint32_t lexbor_node_signature(lxb_dom_node_t* node);


// Quick Access: Parsing + Tree Building + Immediate Release DOM (Old usage from Phase 2; use this when DOM doesn't need to be reused)
// 便捷入口：解析 + 建树 + 立刻释放 DOM（阶段2 的老用法，DOM 不需要复用时用这个）
litehtml::document::ptr parse_html_with_lexbor(const char* html, litehtml::document_container* container,
                                               const std::string& master_styles = litehtml::master_css,
                                               const std::string& user_styles   = {});

// Phase 8: Finalization: Read the visible text of the node (take the entire subtree for element nodes and take itself for text nodes), **zero allocation**.
// Used to replace lxb_dom_node_text_content()– the latter will create a new text node in the document pool, and it will occupy space for as long as DOM lives.
// This is the root cause of an approximate leak of 5 KB during a reconstruction cycle (see the notes in lexbor_bridge.cpp for details). Returns the number of bytes written to out.
// 阶段8 收尾修：读节点可见文本（元素节点取整棵子树，文本节点取自身），**零分配**。
// 用来替换 lxb_dom_node_text_content()——后者会在文档池里新建文本节点，DOM 活多久就占多久，
// 是一轮重建约漏 5 KB 的根因（详见 lexbor_bridge.cpp 里的注释）。返回写入 out 的字节数。
size_t lexbor_node_text(lxb_dom_node_t* node, std::string& out);

// Stage 12, Part 2: The focus chain needs to ask DOM three things. All three require Lexbor's full type, while the page layer only takes
// An opaque pointer is obtained, so the bridging layer responds on its behalf (R2: Lexbor's header file only appears in the.cpp of this file).
// Lexbor_node_is_element: Whether it is an element node (text/comment/CDATA are not considered).
// Lexbor_node_attr: Read attribute value; return false to indicate that the node does not have this attribute.
// Lexbor_collect_tabbables: Add"focusable elements"to out in **document order** (preorder traversal)——
// `[tabindex]`and value >= 0, or`a[href]`/`button`/`input`/`select`/`textarea`.
// 阶段12 第二片：焦点链要问 DOM 三件事。这三件都需要 Lexbor 的完整类型，而 page 层只拿
// 得到不透明指针，所以由桥接层代答（R2：Lexbor 的头文件只出现在本文件的 .cpp 里）。
// lexbor_node_is_element：是不是元素节点（文本/注释/CDATA 都不算）。
// lexbor_node_attr：读属性值；返回 false 表示该节点没有这个属性。
// lexbor_collect_tabbables：按**文档顺序**（先序遍历）把"能 Tab 到的元素"收进 out——
// `[tabindex]` 且值 >= 0，或 `a[href]` / `button` / `input` / `select` / `textarea`。
bool lexbor_node_is_element(lxb_dom_node_t* node);
bool lexbor_node_attr(lxb_dom_node_t* node, const char* name, std::string& out);
void lexbor_collect_tabbables(lxb_dom_node_t* root, std::vector<lxb_dom_node_t*>& out);

// Stage 16, Part 2: Parent Node. In page_litehtml.cpp, Lexbor is **opaque** (only pointers, no struct definitions),
// And"What is clicked on may be the text node inside the input box, so you need to go up to find the nearest`<input>`", so move the parent pointer one step to the bridge layer.
// 阶段16 第二片：父节点。page_litehtml.cpp 里 Lexbor 是**不透明**的（只有指针，没有结构体定义），
// 而"点到的可能是输入框内部的文本节点，要往上找最近的 `<input>`"，所以把一步父指针挪到桥接层。
lxb_dom_node_t* lexbor_node_parent(lxb_dom_node_t* node);

// Stage 12 Part 3: The value of the input field.
// Lexbor_node_tag_is: Tag name comparison (HTML tag is already in lowercase, so direct comparison).
// Lexbor_node_set_text: Replace the entire data of"the only text sub-node"with text; if there is no text sub-node, create one.
// Use lxb_dom_character_data_replace()to edit in place, **do not create a new node** – change a text node for every character typed
// It will expand the DOM pool all the way (this is how the memory incident in Stage 8 happened).
// 阶段12 第三片：输入框的值。
// lexbor_node_tag_is：标签名比较（HTML 标签已小写，直接比）。
// lexbor_node_set_text：把"唯一那个文本子节点"的数据整段换成 text；没有文本子节点就建一个。
// 用 lxb_dom_character_data_replace() 原地改，**不新建节点**——每敲一个字就换一个文本节点
// 会把 DOM 池一路撑大（阶段8 的内存事故就是这么来的）。
bool lexbor_node_tag_is(lxb_dom_node_t* node, const char* tag);
bool lexbor_node_set_text(lxb_dom_node_t* node, const char* text, size_t len);

// Move the initial value of`<input value="...">`to its text sub-node (when there is no text sub-node).
// Why it must be moved: litehtml does not recognize the value attribute of`<input>`, but only the text in DOM;
// If you don't move it, the first time it's drawn, it's an empty frame, and JS reads element.value as"abc,"so the two sides don't match.
// 把 `<input value="...">` 的初值搬进它的文本子节点（没有文本子节点时）。
// 为什么必须搬：litehtml 不认识 `<input>` 的 value 属性，只认 DOM 里的文字；
// 不搬的话第一次画出来是个空框，而 JS 读 element.value 又是 "abc"，两边对不上。
void lexbor_init_input_values(lxb_dom_node_t* root);
} // namespace mini_ele

#endif // WEBGLANCE_LEXBOR_BRIDGE_H
