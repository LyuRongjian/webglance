#pragma once

#include <string>
#include <vector>

struct lxb_dom_node;

/*
 * 完整选择器子集：组合子（空格 / > / + / ~）、选择器列表、属性选择器、
 * :first-child/:last-child/:only-child/:empty/:root/:not()/:is()/:where()、
 * :nth-child()/:nth-of-type()。
 * 未支持的语法返回 false，交给 Lexbor 的通用 matcher。
 */
bool wg_jit_selector_try_match(struct lxb_dom_node *node,
                               const std::string &selector,
                               bool *matched);

bool wg_jit_selector_try_find(struct lxb_dom_node *root,
                              const std::string &selector,
                              int stop_after,
                              std::vector<struct lxb_dom_node *> &out);

// DOM Called by js_dom when changed: Incremental update of index for property changes; incremental addition and deletion of index for child node changes;
// All changes invalidate the query SelectorAll result cache. kind matches js_dom 's MUT _*:
// 0 Child Node List, 1 Attribute, 2 Character Data.
// DOM 变更时由 js_dom 调用：属性变更增量更新索引；子节点变更增量增删索引；
// 所有变更都让 querySelectorAll 结果缓存失效。kind 与 js_dom 的 MUT_* 一致：
// 0 子节点列表，1 属性，2 字符数据。
void wg_jit_selector_note_mutation(int kind, struct lxb_dom_node *target,
                                  const std::vector<struct lxb_dom_node *> &added,
                                  const std::vector<struct lxb_dom_node *> &removed,
                                  const char *attr_name, const char *old_value,
                                  size_t old_len);

// Called when the engine is destroyed: The node pointers in the selector index/result cache all point to the Lexbor document that is about to be released.
// New pages may reuse the same root node address. If not cleaned up, the index of the old page will be treated as that of the new page.
// 引擎销毁时调用：选择器索引/结果缓存里的节点指针都指向即将释放的 Lexbor 文档。
// 新页面可能复用同一个根节点地址，若不清理会把旧页的索引当成新页的。
void wg_jit_selector_reset();
