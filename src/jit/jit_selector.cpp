#include "jit_selector.h"
#include "jit_common.h"

#include "lexbor/dom/interface.h"
#include "lexbor/dom/interfaces/element.h"
#include "lexbor/dom/interfaces/node.h"

#include "sljitLir.h"

#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

constexpr size_t kMaxSelectorBytes = 256;
constexpr size_t kMaxEntries = 512;

struct selector_entry
{
    std::string selector;
    std::string tag;      /* empty = 不限制；"*" = 任意元素 */
    std::string id;
    std::vector<std::string> classes;
    sljit_uw code_size = 0;
    int (*code)(const lxb_dom_node_t *) = nullptr;
};

std::mutex g_mu;
std::unordered_map<std::string, std::unique_ptr<selector_entry>> g_cache;

void free_entry(selector_entry &e)
{
    if(e.code)
    {
        sljit_free_code((void *) e.code, nullptr);
        e.code = nullptr;
    }
}

void clear_all_locked()
{
    for(auto &kv : g_cache) free_entry(*kv.second);
    g_cache.clear();
}

bool is_name_start(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool is_name_char(unsigned char c)
{
    return is_name_start(c) || (c >= '0' && c <= '9') || c == '-';
}

bool read_name(const std::string &s, size_t &i, std::string &out)
{
    size_t begin = i;
    if(i >= s.size() || !is_name_start((unsigned char) s[i])) return false;
    ++i;
    while(i < s.size() && is_name_char((unsigned char) s[i])) ++i;
    out.assign(s, begin, i - begin);
    return !out.empty();
}

/*
 * 解析成 tag/id/classes 三组约束。任何组合子、属性、伪类、转义都拒绝。
 * 返回 false 时调用方必须走 Lexbor，不能把 false 当成“不匹配”。
 */
bool parse_simple(const std::string &s, selector_entry &e)
{
    if(s.empty() || s.size() > kMaxSelectorBytes) return false;

    size_t i = 0;
    if(s[i] == '*')
    {
        e.tag = "*";
        ++i;
    }
    else if(is_name_start((unsigned char) s[i]))
    {
        if(!read_name(s, i, e.tag)) return false;
    }
    else if(s[i] != '#' && s[i] != '.')
    {
        return false;
    }

    while(i < s.size())
    {
        if(s[i] == '#')
        {
            ++i;
            if(!e.id.empty()) return false;
            if(!read_name(s, i, e.id)) return false;
        }
        else if(s[i] == '.')
        {
            ++i;
            std::string cls;
            if(!read_name(s, i, cls)) return false;
            e.classes.push_back(std::move(cls));
        }
        else
        {
            return false;
        }
    }

    if(e.tag.empty() && e.id.empty() && e.classes.empty()) return false;
    return true;
}

bool ascii_ieq(const char *a, size_t alen, const lxb_char_t *b, size_t blen)
{
    if(alen != blen) return false;
    for(size_t i = 0; i < alen; ++i)
    {
        unsigned char ca = (unsigned char) a[i];
        unsigned char cb = (unsigned char) b[i];
        if(ca >= 'A' && ca <= 'Z') ca = (unsigned char) (ca - 'A' + 'a');
        if(cb >= 'A' && cb <= 'Z') cb = (unsigned char) (cb - 'A' + 'a');
        if(ca != cb) return false;
    }
    return true;
}

bool class_token_match(const lxb_char_t *value, size_t vlen, const char *want, size_t wlen)
{
    size_t i = 0;
    while(i < vlen)
    {
        while(i < vlen && (value[i] == ' ' || value[i] == '\t' || value[i] == '\n' ||
                           value[i] == '\r' || value[i] == '\f')) ++i;
        size_t begin = i;
        while(i < vlen && !(value[i] == ' ' || value[i] == '\t' || value[i] == '\n' ||
                            value[i] == '\r' || value[i] == '\f')) ++i;
        size_t len = i - begin;
        if(len == wlen && std::memcmp(value + begin, want, wlen) == 0) return true;
    }
    return false;
}

} // namespace

extern "C" int wg_jit_sel_tag(const lxb_dom_node_t *node, const char *name, size_t len)
{
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) return 0;
    lxb_dom_element_t *el = lxb_dom_interface_element((lxb_dom_node_t *) node);
    size_t nlen = 0;
    const lxb_char_t *n = lxb_dom_element_local_name(el, &nlen);
    return ascii_ieq(name, len, n, nlen) ? 1 : 0;
}

extern "C" int wg_jit_sel_id(const lxb_dom_node_t *node, const char *value, size_t len)
{
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) return 0;
    lxb_dom_element_t *el = lxb_dom_interface_element((lxb_dom_node_t *) node);
    size_t vlen = 0;
    const lxb_char_t *v = lxb_dom_element_get_attribute(el, (const lxb_char_t *) "id", 2, &vlen);
    if(!v) return 0;
    return (vlen == len && std::memcmp(v, value, len) == 0) ? 1 : 0;
}

extern "C" int wg_jit_sel_class(const lxb_dom_node_t *node, const char *value, size_t len)
{
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) return 0;
    lxb_dom_element_t *el = lxb_dom_interface_element((lxb_dom_node_t *) node);
    size_t vlen = 0;
    const lxb_char_t *v = lxb_dom_element_get_attribute(el, (const lxb_char_t *) "class", 5, &vlen);
    if(!v) return 0;
    return class_token_match(v, vlen, value, len) ? 1 : 0;
}

namespace {

using matcher_fn = int (*)(const lxb_dom_node_t *);

bool build_matcher(selector_entry &e)
{
    sljit_compiler *c = sljit_create_compiler(nullptr);
    if(!c) return false;

    sljit_emit_enter(c, 0, SLJIT_ARGS1(W, P), 3, 1, 0);

    std::vector<sljit_jump *> failures;
    auto emit_check = [&](sljit_sw fn, const char *text, size_t len) {
        sljit_emit_op1(c, SLJIT_MOV, SLJIT_R0, 0, SLJIT_S0, 0);
        sljit_emit_op1(c, SLJIT_MOV_P, SLJIT_R1, 0, SLJIT_IMM, (sljit_sw) text);
        sljit_emit_op1(c, SLJIT_MOV, SLJIT_R2, 0, SLJIT_IMM, (sljit_sw) len);
        sljit_emit_icall(c, SLJIT_CALL, SLJIT_ARGS3(W, P, P, W), SLJIT_IMM, fn);
        sljit_jump *j = sljit_emit_cmp(c, SLJIT_EQUAL, SLJIT_R0, 0, SLJIT_IMM, 0);
        if(j) failures.push_back(j);
    };

    if(!e.tag.empty() && e.tag != "*")
        emit_check(SLJIT_FUNC_ADDR(wg_jit_sel_tag), e.tag.c_str(), e.tag.size());
    if(!e.id.empty())
        emit_check(SLJIT_FUNC_ADDR(wg_jit_sel_id), e.id.c_str(), e.id.size());
    for(const std::string &cls : e.classes)
        emit_check(SLJIT_FUNC_ADDR(wg_jit_sel_class), cls.c_str(), cls.size());

    sljit_emit_op1(c, SLJIT_MOV, SLJIT_R0, 0, SLJIT_IMM, 1);
    sljit_emit_return(c, SLJIT_MOV, SLJIT_R0, 0);

    sljit_label *fail_label = sljit_emit_label(c);
    if(!fail_label)
    {
        sljit_free_compiler(c);
        return false;
    }
    for(sljit_jump *j : failures) sljit_set_label(j, fail_label);

    sljit_emit_op1(c, SLJIT_MOV, SLJIT_R0, 0, SLJIT_IMM, 0);
    sljit_emit_return(c, SLJIT_MOV, SLJIT_R0, 0);

    void *code = sljit_generate_code(c, 0, nullptr);
    e.code_size = 0;
    e.code = (matcher_fn) code;
    sljit_free_compiler(c);
    return code != nullptr;
}

selector_entry *get_entry_locked(const std::string &selector, bool *ok)
{
    *ok = false;
    auto it = g_cache.find(selector);
    if(it != g_cache.end())
    {
        *ok = it->second->code != nullptr;
        return it->second.get();
    }

    auto e = std::make_unique<selector_entry>();
    e->selector = selector;
    if(!parse_simple(selector, *e)) return nullptr;

    if(g_cache.size() >= kMaxEntries) clear_all_locked();
    if(!build_matcher(*e))
    {
        free_entry(*e);
        return nullptr;
    }
    selector_entry *raw = e.get();
    g_cache.emplace(selector, std::move(e));
    wg_jit_note_compile(WG_JIT_SELECTOR);
    *ok = true;
    return raw;
}

} // namespace

bool wg_jit_selector_try_match(struct lxb_dom_node *node, const std::string &selector, bool *matched)
{
    if(!matched) return false;
    if(!wg_jit_enabled() || !node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) return false;

    std::lock_guard<std::mutex> lock(g_mu);
    bool ok = false;
    selector_entry *e = get_entry_locked(selector, &ok);
    if(!ok || !e) return false;

    *matched = e->code(node) != 0;
    wg_jit_note_hit(WG_JIT_SELECTOR);
    return true;
}

bool wg_jit_selector_try_find(struct lxb_dom_node *root, const std::string &selector,
                              int stop_after, std::vector<struct lxb_dom_node *> &out)
{
    if(!wg_jit_enabled() || !root) return false;

    std::lock_guard<std::mutex> lock(g_mu);
    bool ok = false;
    selector_entry *e = get_entry_locked(selector, &ok);
    if(!ok || !e) return false;

    std::vector<lxb_dom_node_t *> stack;
    std::vector<lxb_dom_node_t *> children;
    for(lxb_dom_node_t *child = root->first_child; child; child = child->next)
        children.push_back(child);
    for(auto it = children.rbegin(); it != children.rend(); ++it)
        stack.push_back(*it);

    /* 先收集再反向压栈，保证 document order。 */
    while(!stack.empty())
    {
        lxb_dom_node_t *node = stack.back();
        stack.pop_back();
        if(node->type == LXB_DOM_NODE_TYPE_ELEMENT && e->code(node))
        {
            out.push_back(node);
            wg_jit_note_hit(WG_JIT_SELECTOR);
            if(stop_after > 0 && (int) out.size() >= stop_after) break;
        }

        children.clear();
        for(lxb_dom_node_t *child = node->first_child; child; child = child->next)
            children.push_back(child);
        for(auto it = children.rbegin(); it != children.rend(); ++it)
            stack.push_back(*it);
    }
    return true;
}
