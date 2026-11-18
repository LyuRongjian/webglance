#pragma once

#include <string>
#include <vector>

struct lxb_dom_node;

/*
 * 完整选择器子集：组合子（空格 / > / + / ~）、选择器列表、属性选择器、
 * :first-child/:last-child/:only-child/:empty/:root/:not()/:is()/:where()。
 * 未支持的语法返回 false，交给 Lexbor 的通用 matcher。
 */
bool wg_jit_selector_try_match(struct lxb_dom_node *node,
                               const std::string &selector,
                               bool *matched);

bool wg_jit_selector_try_find(struct lxb_dom_node *root,
                              const std::string &selector,
                              int stop_after,
                              std::vector<struct lxb_dom_node *> &out);

/* DOM 变更时由 js_dom 调用：把索引和 querySelectorAll 结果缓存作废。 */
void wg_jit_selector_note_mutation(void);
