#pragma once

#include <string>
#include <vector>

struct lxb_dom_node;

/*
 * 只处理“单个 compound selector”：
 *   tag / * / #id / .class / tag.class / #id.class / .a.b
 * 带空格、>、+、~、逗号、属性、伪类、转义的 selector 返回 false，
 * 交给 Lexbor 的通用 matcher。返回 true 表示 JIT 已经给出结论。
 */
bool wg_jit_selector_try_match(struct lxb_dom_node *node,
                               const std::string &selector,
                               bool *matched);

bool wg_jit_selector_try_find(struct lxb_dom_node *root,
                              const std::string &selector,
                              int stop_after,
                              std::vector<struct lxb_dom_node *> &out);
