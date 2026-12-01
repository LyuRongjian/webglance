#include "jit_selector.h"
#include "jit_common.h"

#include "lexbor/dom/interface.h"
#include "lexbor/dom/interfaces/attr.h"
#include "lexbor/dom/interfaces/element.h"
#include "lexbor/dom/interfaces/node.h"

#include "sljitLir.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

constexpr size_t kMaxSelectorBytes = 256;
constexpr size_t kMaxEntries = 512;
constexpr size_t kMaxResultEntries = 128;
constexpr size_t kMaxCachedNodes = 8192;
constexpr size_t kMaxPseudoDepth = 8;
constexpr size_t kMaxMatchDepth = 64;
constexpr size_t kMaxIndexElements = 200000;

enum combinator
{
    COMB_DESCENDANT = 0,
    COMB_CHILD      = 1,
    COMB_ADJACENT   = 2,
    COMB_SIBLING    = 3
};

enum pseudo_kind
{
    PSEUDO_FIRST_CHILD = 0,
    PSEUDO_LAST_CHILD,
    PSEUDO_FIRST_OF_TYPE,
    PSEUDO_LAST_OF_TYPE,
    PSEUDO_ONLY_CHILD,
    PSEUDO_ONLY_OF_TYPE,
    PSEUDO_EMPTY,
    PSEUDO_ROOT,
    PSEUDO_NOT,
    PSEUDO_IS,
    PSEUDO_WHERE,
    PSEUDO_NTH_CHILD,
    PSEUDO_NTH_OF_TYPE
};

enum attr_op
{
    ATTR_EXISTS = 0,
    ATTR_EQUALS,
    ATTR_INCLUDES,
    ATTR_DASH,
    ATTR_PREFIX,
    ATTR_SUFFIX,
    ATTR_CONTAINS
};

struct selector_list;

struct attr_req
{
    std::string name;
    std::string value;
    attr_op     op = ATTR_EXISTS;
    bool        ci = false;
};

struct pseudo_req
{
    pseudo_kind                   kind = PSEUDO_FIRST_CHILD;
    // Selector nth-child an plus b pattern
    // 选择器：nth-child(an+b) 模式
    int                           a = 0;
    int                           b = 0;
    std::shared_ptr<selector_list> args;
};

struct class_needle
{
    const char *text = nullptr;
    size_t      len  = 0;
};

struct core_desc
{
    const char         *tag = nullptr;
    size_t              tag_len = 0;
    const char         *id = nullptr;
    size_t              id_len = 0;
    const class_needle *classes = nullptr;
    size_t              class_count = 0;
};

struct compound
{
    // Empty = no restriction;"*"= any element
    // empty = 不限制；"*" = 任意元素
    std::string              tag;
    std::string              id;
    std::vector<std::string> classes;
    std::vector<attr_req>    attrs;
    std::vector<pseudo_req>  pseudos;

    // SLJIT Descriptor required by the code. Populated only after parsing is complete and not changed thereafter.
    // SLJIT 代码需要的描述符。只在解析完全结束后填充，之后不再改。
    std::vector<class_needle> core_classes;
    core_desc                 core;
    int (*code)(const lxb_dom_node_t *) = nullptr;
};

struct chain
{
    std::vector<compound>  parts;
    // Combs[i] connects parts[i] and parts[i+1]
    // combs[i] 连接 parts[i] 与 parts[i+1]
    std::vector<combinator> combs;
};

struct selector_list
{
    std::vector<chain> chains;
};

struct selector_entry
{
    std::string   selector;
    selector_list list;

    ~selector_entry() { free_code(); }

    void free_code()
    {
        for(chain &ch : list.chains) free_chain_code(ch);
    }

    static void free_chain_code(chain &ch)
    {
        for(compound &cp : ch.parts)
        {
            if(cp.code)
            {
                sljit_free_code((void *) cp.code, nullptr);
                cp.code = nullptr;
            }
            for(pseudo_req &p : cp.pseudos)
            {
                if(p.args)
                {
                    for(chain &nested : p.args->chains) free_chain_code(nested);
                }
            }
        }
    }
};

struct Bloom
{
    std::uint64_t bits[2] = {0, 0};
};

struct node_bucket
{
    std::vector<lxb_dom_node_t *>        nodes;
    std::unordered_set<lxb_dom_node_t *> members;

    void add(lxb_dom_node_t *node)
    {
        if(node && members.insert(node).second) nodes.push_back(node);
    }

    void remove(lxb_dom_node_t *node)
    {
        if(!node || members.erase(node) == 0) return;
        nodes.erase(std::remove(nodes.begin(), nodes.end(), node), nodes.end());
    }

    bool empty() const { return members.empty(); }
    size_t size() const { return members.size(); }
};

struct doc_index
{
    std::uint64_t generation = 0;
    size_t        count = 0;
    bool          valid = true;
    bool          order_dirty = false;
    std::unordered_set<lxb_dom_node_t *> elements;
    std::unordered_map<std::string, node_bucket> ids;
    std::unordered_map<std::string, node_bucket> tags;
    std::unordered_map<std::string, node_bucket> classes;
    // Stage 56: Attribute index. attrs by attribute name, attr_values by"name\x1fvalue".
    // Only used for [attr] and case-sensitive [attr="value"] query planning.
    // 阶段56：属性索引。attrs 按属性名，attr_values 按“名\x1f值”。
    // 只用于 [attr] 和大小写敏感的 [attr="value"] 查询规划。
    std::unordered_map<std::string, node_bucket> attrs;
    std::unordered_map<std::string, node_bucket> attr_values;
};

struct result_entry
{
    std::uint64_t                 generation = 0;
    lxb_dom_node_t               *root = nullptr;
    std::string                   selector;
    std::vector<lxb_dom_node_t *> nodes;
};

std::mutex g_mu;
std::uint64_t g_generation = 1;
std::unordered_map<std::string, std::unique_ptr<selector_entry>> g_cache;
std::unordered_map<lxb_dom_node_t *, std::unique_ptr<doc_index>> g_indexes;
std::unordered_map<std::string, result_entry> g_results;

bool is_name_start(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool is_name_char(unsigned char c)
{
    return is_name_start(c) || (c >= '0' && c <= '9') || c == '-';
}

// Pure`#id`queries can be directly located on the id bucket without having to reparse/recompile the selector for each unique id.
// `#n0`..`#n599`These types of bulk queries account for the majority of the overhead in the Stage 56 benchmark.
// 纯 `#id` 查询可以在 id 桶上直接定位，不必为每个唯一 id 重新解析/编译选择器。
// `#n0`..`#n599` 这类批量查询在阶段56 基准里占主要开销。
bool simple_id_selector(const std::string &s, std::string &id)
{
    if(s.size() < 2 || s[0] != '#') return false;
    for(size_t i = 1; i < s.size(); i++)
        if(!is_name_char(static_cast<unsigned char>(s[i]))) return false;
    id.assign(s.begin() + 1, s.end());
    return true;
}

bool node_within_root(lxb_dom_node_t *root, lxb_dom_node_t *node)
{
    if(!root || !node) return false;
    if(root == node) return true;
    if(root->type == LXB_DOM_NODE_TYPE_DOCUMENT) return true;
    for(lxb_dom_node_t *p = node->parent; p; p = p->parent)
        if(p == root) return true;
    return false;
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

bool is_css_ws(unsigned char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

bool skip_ws(const std::string &s, size_t &i)
{
    size_t begin = i;
    while(i < s.size() && is_css_ws((unsigned char) s[i])) ++i;
    return i != begin;
}

bool ascii_ieq(const char *a, size_t alen, const char *b, size_t blen)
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

std::string ascii_lower_copy(const char *s, size_t len)
{
    std::string out;
    out.resize(len);
    for(size_t i = 0; i < len; ++i)
    {
        unsigned char c = (unsigned char) s[i];
        if(c >= 'A' && c <= 'Z') c = (unsigned char) (c - 'A' + 'a');
        out[i] = (char) c;
    }
    return out;
}

void ascii_lower_inplace(std::string &s)
{
    for(char &ch : s)
    {
        unsigned char c = (unsigned char) ch;
        if(c >= 'A' && c <= 'Z') ch = (char) (c - 'A' + 'a');
    }
}

bool class_token_match(const lxb_char_t *value, size_t vlen, const char *want, size_t wlen)
{
    size_t i = 0;
    while(i < vlen)
    {
        while(i < vlen && is_css_ws((unsigned char) value[i])) ++i;
        size_t begin = i;
        while(i < vlen && !is_css_ws((unsigned char) value[i])) ++i;
        size_t len = i - begin;
        if(len == wlen && std::memcmp(value + begin, want, wlen) == 0) return true;
    }
    return false;
}

bool ascii_ci_equal(const lxb_char_t *a, size_t alen, const lxb_char_t *b, size_t blen)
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

bool ascii_ci_find(const lxb_char_t *hay, size_t hlen, const char *needle, size_t nlen)
{
    if(nlen == 0) return true;
    if(nlen > hlen) return false;
    for(size_t i = 0; i + nlen <= hlen; ++i)
    {
        bool hit = true;
        for(size_t j = 0; j < nlen; ++j)
        {
            unsigned char a = (unsigned char) hay[i + j];
            unsigned char b = (unsigned char) needle[j];
            if(a >= 'A' && a <= 'Z') a = (unsigned char) (a - 'A' + 'a');
            if(b >= 'A' && b <= 'Z') b = (unsigned char) (b - 'A' + 'a');
            if(a != b) { hit = false; break; }
        }
        if(hit) return true;
    }
    return false;
}

bool attr_value_match(const lxb_char_t *v, size_t vlen, const attr_req &r)
{
    if(!v && r.op != ATTR_EXISTS) return false;
    if(r.op == ATTR_EXISTS) return true;

    const char *want = r.value.c_str();
    size_t wlen = r.value.size();

    switch(r.op)
    {
    case ATTR_EQUALS:
        if(r.ci) return ascii_ci_equal(v, vlen, (const lxb_char_t *) want, wlen);
        return vlen == wlen && std::memcmp(v, want, wlen) == 0;

    case ATTR_INCLUDES:
        {
            if(wlen == 0) return false;
            size_t i = 0;
            while(i < vlen)
            {
                while(i < vlen && is_css_ws((unsigned char) v[i])) ++i;
                size_t begin = i;
                while(i < vlen && !is_css_ws((unsigned char) v[i])) ++i;
                size_t len = i - begin;
                if(len == wlen)
                {
                    bool hit = true;
                    for(size_t j = 0; j < len; ++j)
                    {
                        unsigned char a = (unsigned char) v[begin + j];
                        unsigned char b = (unsigned char) want[j];
                        if(r.ci)
                        {
                            if(a >= 'A' && a <= 'Z') a = (unsigned char) (a - 'A' + 'a');
                            if(b >= 'A' && b <= 'Z') b = (unsigned char) (b - 'A' + 'a');
                        }
                        if(a != b) { hit = false; break; }
                    }
                    if(hit) return true;
                }
            }
            return false;
        }

    case ATTR_DASH:
        if(r.ci)
        {
            if(ascii_ci_equal(v, vlen, (const lxb_char_t *) want, wlen)) return true;
            return vlen > wlen && v[wlen] == '-' &&
                   ascii_ci_equal(v, wlen, (const lxb_char_t *) want, wlen);
        }
        if(vlen == wlen && std::memcmp(v, want, wlen) == 0) return true;
        return vlen > wlen && v[wlen] == '-' && std::memcmp(v, want, wlen) == 0;

    case ATTR_PREFIX:
        if(vlen < wlen) return false;
        if(r.ci) return ascii_ci_equal(v, wlen, (const lxb_char_t *) want, wlen);
        return std::memcmp(v, want, wlen) == 0;

    case ATTR_SUFFIX:
        if(vlen < wlen) return false;
        if(r.ci) return ascii_ci_equal(v + vlen - wlen, wlen, (const lxb_char_t *) want, wlen);
        return std::memcmp(v + vlen - wlen, want, wlen) == 0;

    case ATTR_CONTAINS:
        if(r.ci) return ascii_ci_find(v, vlen, want, wlen);
        if(wlen == 0) return true;
        for(size_t i = 0; i + wlen <= vlen; ++i)
            if(std::memcmp(v + i, want, wlen) == 0) return true;
        return false;

    default:
        return false;
    }
}

bool attr_name_match(const lxb_dom_attr_t *attr, const std::string &name)
{
    if(!attr) return false;
    size_t len = 0;
    const lxb_char_t *n = lxb_dom_attr_local_name(attr, &len);
    return n && ascii_ieq(name.c_str(), name.size(), (const char *) n, len);
}

bool match_attrs(const lxb_dom_node_t *node, const compound &cp)
{
    if(cp.attrs.empty()) return true;
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) return false;

    lxb_dom_element_t *el = lxb_dom_interface_element((lxb_dom_node_t *) node);
    for(const attr_req &r : cp.attrs)
    {
        bool found = false;
        for(lxb_dom_attr_t *a = lxb_dom_element_first_attribute(el); a;
            a = lxb_dom_element_next_attribute(a))
        {
            if(!attr_name_match(a, r.name)) continue;
            size_t vlen = 0;
            const lxb_char_t *v = lxb_dom_attr_value(a, &vlen);
            if(attr_value_match(v, vlen, r)) { found = true; break; }
        }
        if(!found) return false;
    }
    return true;
}

bool is_element(const lxb_dom_node_t *node)
{
    return node && node->type == LXB_DOM_NODE_TYPE_ELEMENT;
}

bool element_is_first_child(const lxb_dom_node_t *node)
{
    if(!node || !node->parent) return false;
    for(lxb_dom_node_t *c = node->parent->first_child; c; c = c->next)
    {
        if(c->type == LXB_DOM_NODE_TYPE_ELEMENT) return c == node;
    }
    return false;
}

bool element_is_last_child(const lxb_dom_node_t *node)
{
    if(!node || !node->parent) return false;
    for(lxb_dom_node_t *c = node->parent->last_child; c; c = c->prev)
        if(c->type == LXB_DOM_NODE_TYPE_ELEMENT) return c == node;
    return false;
}

bool element_is_first_of_type(const lxb_dom_node_t *node)
{
    if(!node || !node->parent) return false;
    for(lxb_dom_node_t *c = node->parent->first_child; c; c = c->next)
        if(c->type == LXB_DOM_NODE_TYPE_ELEMENT && c->local_name == node->local_name) return c == node;
    return false;
}

bool element_is_last_of_type(const lxb_dom_node_t *node)
{
    if(!node || !node->parent) return false;
    for(lxb_dom_node_t *c = node->parent->last_child; c; c = c->prev)
        if(c->type == LXB_DOM_NODE_TYPE_ELEMENT && c->local_name == node->local_name) return c == node;
    return false;
}

bool element_has_sibling(const lxb_dom_node_t *node, bool next, bool same_type)
{
    if(!node || !node->parent) return false;
    for(lxb_dom_node_t *c = next ? node->next : node->prev; c; c = next ? c->next : c->prev)
    {
        if(c->type != LXB_DOM_NODE_TYPE_ELEMENT) continue;
        if(!same_type || c->local_name == node->local_name) return true;
    }
    return false;
}

bool element_is_empty(const lxb_dom_node_t *node)
{
    if(!node) return false;
    for(lxb_dom_node_t *c = node->first_child; c; c = c->next)
    {
        if(c->type == LXB_DOM_NODE_TYPE_ELEMENT ||
           c->type == LXB_DOM_NODE_TYPE_TEXT ||
           c->type == LXB_DOM_NODE_TYPE_CDATA_SECTION) return false;
    }
    return true;
}

lxb_dom_node_t *previous_element(const lxb_dom_node_t *node)
{
    if(!node) return nullptr;
    for(lxb_dom_node_t *c = node->prev; c; c = c->prev)
        if(c->type == LXB_DOM_NODE_TYPE_ELEMENT) return c;
    return nullptr;
}

bool nth_matches(int a, int b, int index)
{
    if(index < 1) return false;
    if(a == 0) return index == b;
    int diff = index - b;
    if(a > 0) return diff >= 0 && (diff % a) == 0;
    return diff <= 0 && ((-diff) % (-a)) == 0;
}

int nth_element_index(const lxb_dom_node_t *node, bool same_type)
{
    if(!node || !node->parent) return 0;
    int index = 1;
    for(lxb_dom_node_t *c = node->prev; c; c = c->prev)
    {
        if(c->type != LXB_DOM_NODE_TYPE_ELEMENT) continue;
        if(!same_type || c->local_name == node->local_name) ++index;
    }
    return index;
}

bool parse_selector_list(const std::string &s, size_t &i, selector_list &out,
                         char stop, size_t depth);

// : nth-child(an+b)/: nth-of-type(an+b). Returns a/b, supports odd/even, n, -n, +3.
// :nth-child(an+b) / :nth-of-type(an+b)。返回 a/b，支持 odd/even、n、-n、+3。
bool parse_nth_formula(const std::string &s, size_t &i, int &a, int &b)
{
    size_t close = s.find(')', i);
    if(close == std::string::npos) return false;

    std::string token;
    for(size_t k = i; k < close; ++k)
        if(!is_css_ws((unsigned char) s[k])) token.push_back(s[k]);
    if(token.empty()) return false;

    a = 0;
    b = 0;
    if(token == "odd") { a = 2; b = 1; i = close + 1; return true; }
    if(token == "even") { a = 2; b = 0; i = close + 1; return true; }

    size_t p = 0;
    int sign = 1;
    if(p < token.size() && (token[p] == '+' || token[p] == '-'))
    {
        if(token[p] == '-') sign = -1;
        ++p;
    }

    unsigned long number = 0;
    bool have_number = false;
    while(p < token.size() && token[p] >= '0' && token[p] <= '9')
    {
        number = number * 10 + (unsigned long) (token[p] - '0');
        if(number > 1000000UL) return false;
        have_number = true;
        ++p;
    }

    if(p < token.size() && token[p] == 'n')
    {
        a = sign * (have_number ? (int) number : 1);
        ++p;
        int bs = 1;
        if(p < token.size() && (token[p] == '+' || token[p] == '-'))
        {
            if(token[p] == '-') bs = -1;
            ++p;
        }
        unsigned long bn = 0;
        bool have_b = false;
        while(p < token.size() && token[p] >= '0' && token[p] <= '9')
        {
            bn = bn * 10 + (unsigned long) (token[p] - '0');
            if(bn > 1000000UL) return false;
            have_b = true;
            ++p;
        }
        if(p != token.size()) return false;
        b = have_b ? bs * (int) bn : 0;
        i = close + 1;
        return true;
    }

    if(!have_number || p != token.size()) return false;
    a = 0;
    b = sign * (int) number;
    i = close + 1;
    return true;
}

bool parse_attr(const std::string &s, size_t &i, attr_req &out)
{
    if(i >= s.size() || s[i] != '[') return false;
    ++i;
    skip_ws(s, i);

    std::string name;
    if(!read_name(s, i, name)) return false;
    // Allow data-*/aria-*; colon namespaces are also taken in first and then compared by local name later.
    // 允许 data-* / aria-*；冒号命名空间也先吃下，稍后按 local name 比较。
    while(i < s.size() && (s[i] == ':' || s[i] == '_'))
    {
        char sep = s[i++];
        std::string tail;
        if(!read_name(s, i, tail)) return false;
        name.push_back(sep);
        name += tail;
    }
    out.name = std::move(name);
    skip_ws(s, i);

    if(i < s.size() && s[i] == ']')
    {
        out.op = ATTR_EXISTS;
        ++i;
        return true;
    }

    if(i >= s.size()) return false;
    if(s[i] == '=')
    {
        out.op = ATTR_EQUALS;
        ++i;
    }
    else if(i + 1 < s.size() && (s[i] == '~' || s[i] == '|' || s[i] == '^' ||
                                 s[i] == '$' || s[i] == '*') && s[i + 1] == '=')
    {
        switch(s[i])
        {
        case '~': out.op = ATTR_INCLUDES; break;
        case '|': out.op = ATTR_DASH; break;
        case '^': out.op = ATTR_PREFIX; break;
        case '$': out.op = ATTR_SUFFIX; break;
        case '*': out.op = ATTR_CONTAINS; break;
        default: return false;
        }
        i += 2;
    }
    else
    {
        return false;
    }

    skip_ws(s, i);
    if(i >= s.size()) return false;

    std::string value;
    if(s[i] == '"' || s[i] == '\'')
    {
        char quote = s[i++];
        while(i < s.size() && s[i] != quote)
        {
            if(s[i] == '\\') { value.push_back(s[i]); ++i; if(i < s.size()) { value.push_back(s[i]); ++i; } }
            else value.push_back(s[i++]);
        }
        if(i >= s.size()) return false;
        // Match the closing quote character
        // 匹配结束引号
        ++i;
    }
    else
    {
        size_t begin = i;
        while(i < s.size() && !is_css_ws((unsigned char) s[i]) && s[i] != ']') ++i;
        if(i == begin) return false;
        value.assign(s, begin, i - begin);
    }

    out.value = std::move(value);
    skip_ws(s, i);
    if(i < s.size() && (s[i] == 'i' || s[i] == 'I' || s[i] == 's' || s[i] == 'S'))
    {
        out.ci = (s[i] == 'i' || s[i] == 'I');
        ++i;
        skip_ws(s, i);
    }
    if(i >= s.size() || s[i] != ']') return false;
    ++i;
    return true;
}

bool parse_pseudo(const std::string &s, size_t &i, pseudo_req &out, size_t depth)
{
    if(i >= s.size() || s[i] != ':') return false;
    // Pseudo element: Hand over to Lexbor
    // pseudo element：交给 Lexbor
    if(i + 1 < s.size() && s[i + 1] == ':') return false;
    ++i;
    std::string name;
    if(!read_name(s, i, name)) return false;

    auto no_args = [&](pseudo_kind kind) {
        out.kind = kind;
        return true;
    };

    if(name == "first-child") return no_args(PSEUDO_FIRST_CHILD);
    if(name == "last-child") return no_args(PSEUDO_LAST_CHILD);
    if(name == "first-of-type") return no_args(PSEUDO_FIRST_OF_TYPE);
    if(name == "last-of-type") return no_args(PSEUDO_LAST_OF_TYPE);
    if(name == "only-child") return no_args(PSEUDO_ONLY_CHILD);
    if(name == "only-of-type") return no_args(PSEUDO_ONLY_OF_TYPE);
    if(name == "empty") return no_args(PSEUDO_EMPTY);
    if(name == "root") return no_args(PSEUDO_ROOT);

    if(name == "nth-child" || name == "nth-of-type")
    {
        if(i >= s.size() || s[i] != '(') return false;
        int a = 0, b = 0;
        size_t pos = i + 1;
        if(!parse_nth_formula(s, pos, a, b)) return false;
        i = pos;
        out.kind = name == "nth-child" ? PSEUDO_NTH_CHILD : PSEUDO_NTH_OF_TYPE;
        out.a = a;
        out.b = b;
        return true;
    }

    pseudo_kind kind;
    if(name == "not") kind = PSEUDO_NOT;
    else if(name == "is") kind = PSEUDO_IS;
    else if(name == "where") kind = PSEUDO_WHERE;
    // Unimplemented pseudo-classes handed over to Lexbor
    // 未实现的伪类交给 Lexbor
    else return false;

    if(i >= s.size() || s[i] != '(') return false;
    if(depth >= kMaxPseudoDepth) return false;
    ++i;
    auto args = std::make_shared<selector_list>();
    if(!parse_selector_list(s, i, *args, ')', depth + 1)) return false;
    if(args->chains.empty()) return false;
    out.kind = kind;
    out.args = std::move(args);
    return true;
}

bool parse_compound(const std::string &s, size_t &i, compound &out, size_t depth)
{
    bool any = false;
    if(i < s.size() && s[i] == '*')
    {
        out.tag = "*";
        ++i;
        any = true;
    }
    else if(i < s.size() && is_name_start((unsigned char) s[i]))
    {
        if(!read_name(s, i, out.tag)) return false;
        ascii_lower_inplace(out.tag);
        any = true;
    }

    while(i < s.size())
    {
        if(s[i] == '#')
        {
            ++i;
            if(!out.id.empty()) return false;
            if(!read_name(s, i, out.id)) return false;
            any = true;
        }
        else if(s[i] == '.')
        {
            ++i;
            std::string cls;
            if(!read_name(s, i, cls)) return false;
            out.classes.push_back(std::move(cls));
            any = true;
        }
        else if(s[i] == '[')
        {
            attr_req a;
            if(!parse_attr(s, i, a)) return false;
            out.attrs.push_back(std::move(a));
            any = true;
        }
        else if(s[i] == ':')
        {
            pseudo_req p;
            if(!parse_pseudo(s, i, p, depth)) return false;
            out.pseudos.push_back(std::move(p));
            any = true;
        }
        else
        {
            break;
        }
    }
    return any;
}

bool parse_chain(const std::string &s, size_t &i, chain &out, char stop, size_t depth)
{
    compound first;
    if(!parse_compound(s, i, first, depth)) return false;
    out.parts.push_back(std::move(first));

    while(true)
    {
        bool ws = skip_ws(s, i);
        if(i >= s.size() || s[i] == stop || s[i] == ',') break;

        combinator comb = COMB_DESCENDANT;
        if(s[i] == '>' || s[i] == '+' || s[i] == '~')
        {
            comb = (s[i] == '>') ? COMB_CHILD : (s[i] == '+') ? COMB_ADJACENT : COMB_SIBLING;
            ++i;
            skip_ws(s, i);
        }
        else if(!ws)
        {
            return false;
        }

        compound next;
        if(!parse_compound(s, i, next, depth)) return false;
        out.combs.push_back(comb);
        out.parts.push_back(std::move(next));
    }
    return true;
}

bool parse_selector_list(const std::string &s, size_t &i, selector_list &out,
                         char stop, size_t depth)
{
    skip_ws(s, i);
    if(i >= s.size() || (stop && s[i] == stop)) return false;

    while(true)
    {
        chain ch;
        if(!parse_chain(s, i, ch, stop, depth)) return false;
        out.chains.push_back(std::move(ch));
        skip_ws(s, i);
        if(i >= s.size())
        {
            if(stop) return false;
            break;
        }
        if(s[i] == ',')
        {
            ++i;
            skip_ws(s, i);
            if(i >= s.size() || (stop && s[i] == stop)) return false;
            continue;
        }
        if(stop && s[i] == stop)
        {
            ++i;
            return true;
        }
        return false;
    }

    return !out.chains.empty();
}

} // namespace

extern "C" int wg_jit_sel_core(const lxb_dom_node_t *node, const core_desc *desc)
{
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT || !desc) return 0;
    lxb_dom_element_t *el = lxb_dom_interface_element((lxb_dom_node_t *) node);

    if(desc->tag && desc->tag_len)
    {
        size_t nlen = 0;
        const lxb_char_t *n = lxb_dom_element_local_name(el, &nlen);
        if(!n || !ascii_ieq(desc->tag, desc->tag_len, (const char *) n, nlen)) return 0;
    }

    if(desc->id && desc->id_len)
    {
        size_t vlen = 0;
        const lxb_char_t *v = lxb_dom_element_id(el, &vlen);
        if(!v || vlen != desc->id_len || std::memcmp(v, desc->id, vlen) != 0) return 0;
    }

    for(size_t i = 0; i < desc->class_count; ++i)
    {
        const class_needle &needle = desc->classes[i];
        size_t vlen = 0;
        const lxb_char_t *v = lxb_dom_element_class(el, &vlen);
        if(!v || !class_token_match(v, vlen, needle.text, needle.len)) return 0;
    }
    return 1;
}

extern "C" int wg_jit_sel_tag(const lxb_dom_node_t *node, const char *name, size_t len)
{
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) return 0;
    lxb_dom_element_t *el = lxb_dom_interface_element((lxb_dom_node_t *) node);
    size_t nlen = 0;
    const lxb_char_t *n = lxb_dom_element_local_name(el, &nlen);
    return (n && ascii_ieq(name, len, (const char *) n, nlen)) ? 1 : 0;
}

extern "C" int wg_jit_sel_id(const lxb_dom_node_t *node, const char *value, size_t len)
{
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) return 0;
    lxb_dom_element_t *el = lxb_dom_interface_element((lxb_dom_node_t *) node);
    size_t vlen = 0;
    const lxb_char_t *v = lxb_dom_element_id(el, &vlen);
    if(!v) return 0;
    return (vlen == len && std::memcmp(v, value, len) == 0) ? 1 : 0;
}

extern "C" int wg_jit_sel_class(const lxb_dom_node_t *node, const char *value, size_t len)
{
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) return 0;
    lxb_dom_element_t *el = lxb_dom_interface_element((lxb_dom_node_t *) node);
    size_t vlen = 0;
    const lxb_char_t *v = lxb_dom_element_class(el, &vlen);
    if(!v) return 0;
    return class_token_match(v, vlen, value, len) ? 1 : 0;
}

namespace {

using matcher_fn = int (*)(const lxb_dom_node_t *);

bool build_compound_matcher(compound &cp)
{
    sljit_compiler *c = sljit_create_compiler(nullptr);
    if(!c) return false;

    sljit_emit_enter(c, 0, SLJIT_ARGS1(W, P), 3, 1, 0);

    std::vector<sljit_jump *> failures;
    sljit_emit_op1(c, SLJIT_MOV_S32, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_S0),
                   (sljit_sw) offsetof(lxb_dom_node_t, type));
    sljit_jump *fail_type = sljit_emit_cmp(c, SLJIT_NOT_EQUAL, SLJIT_R0, 0,
                                          SLJIT_IMM, LXB_DOM_NODE_TYPE_ELEMENT);
    if(!fail_type)
    {
        sljit_free_compiler(c);
        return false;
    }
    failures.push_back(fail_type);

    if(cp.core.tag_len || cp.core.id_len || cp.core.class_count)
    {
        sljit_emit_op1(c, SLJIT_MOV, SLJIT_R0, 0, SLJIT_S0, 0);
        sljit_emit_op1(c, SLJIT_MOV, SLJIT_R1, 0, SLJIT_IMM, (sljit_sw) &cp.core);
        sljit_emit_icall(c, SLJIT_CALL, SLJIT_ARGS2(W, P, P),
                         SLJIT_IMM, SLJIT_FUNC_ADDR(wg_jit_sel_core));
        sljit_jump *core_fail = sljit_emit_cmp(c, SLJIT_EQUAL, SLJIT_R0, 0, SLJIT_IMM, 0);
        if(!core_fail)
        {
            sljit_free_compiler(c);
            return false;
        }
        failures.push_back(core_fail);
    }

    sljit_emit_op1(c, SLJIT_MOV, SLJIT_R0, 0, SLJIT_IMM, 1);
    sljit_emit_return(c, SLJIT_MOV, SLJIT_R0, 0);

    sljit_label *fail = sljit_emit_label(c);
    if(!fail)
    {
        sljit_free_compiler(c);
        return false;
    }
    for(sljit_jump *j : failures) sljit_set_label(j, fail);

    sljit_emit_op1(c, SLJIT_MOV, SLJIT_R0, 0, SLJIT_IMM, 0);
    sljit_emit_return(c, SLJIT_MOV, SLJIT_R0, 0);

    void *code = sljit_generate_code(c, 0, nullptr);
    cp.code = (matcher_fn) code;
    sljit_free_compiler(c);
    return code != nullptr;
}

bool prepare_compound(compound &cp)
{
    cp.core = core_desc();
    if(!cp.tag.empty() && cp.tag != "*")
    {
        cp.core.tag = cp.tag.c_str();
        cp.core.tag_len = cp.tag.size();
    }
    if(!cp.id.empty())
    {
        cp.core.id = cp.id.c_str();
        cp.core.id_len = cp.id.size();
    }
    cp.core_classes.clear();
    cp.core_classes.reserve(cp.classes.size());
    for(const std::string &cls : cp.classes)
        cp.core_classes.push_back(class_needle{cls.c_str(), cls.size()});
    cp.core.classes = cp.core_classes.empty() ? nullptr : cp.core_classes.data();
    cp.core.class_count = cp.core_classes.size();
    return true;
}

bool compile_chain(chain &ch, size_t depth)
{
    if(depth > kMaxPseudoDepth + 1) return false;
    for(compound &cp : ch.parts)
    {
        if(!prepare_compound(cp)) return false;
        if(!build_compound_matcher(cp)) return false;
        for(pseudo_req &p : cp.pseudos)
        {
            if(!p.args) continue;
            for(chain &nested : p.args->chains)
                if(!compile_chain(nested, depth + 1)) return false;
        }
    }
    return true;
}

selector_entry *get_entry_locked(const std::string &selector, bool *ok)
{
    *ok = false;
    auto it = g_cache.find(selector);
    if(it != g_cache.end())
    {
        *ok = it->second.get() != nullptr;
        return it->second.get();
    }

    if(selector.empty() || selector.size() > kMaxSelectorBytes) return nullptr;

    auto e = std::make_unique<selector_entry>();
    e->selector = selector;
    size_t i = 0;
    if(!parse_selector_list(selector, i, e->list, 0, 0) || i != selector.size())
        return nullptr;

    for(chain &ch : e->list.chains)
    {
        if(!compile_chain(ch, 0))
        {
            e->free_code();
            return nullptr;
        }
    }

    if(g_cache.size() >= kMaxEntries) g_cache.clear();
    selector_entry *raw = e.get();
    g_cache.emplace(selector, std::move(e));
    wg_jit_note_compile(WG_JIT_SELECTOR);
    *ok = true;
    return raw;
}

/* ---- Bloom filter：祖先链上“可能含有”tag/id/class 的快速否定。 ---- */

std::uint64_t token_hash(const char *s, size_t len)
{
    std::uint64_t h = 1469598103934665603ULL;
    for(size_t i = 0; i < len; ++i)
    {
        h ^= (std::uint64_t) (unsigned char) s[i];
        h *= 1099511628211ULL;
    }
    return h;
}

void bloom_add(Bloom &b, const char *s, size_t len)
{
    std::uint64_t h = token_hash(s, len);
    b.bits[(h >> 6) & 1] |= (1ULL << (h & 63));
}

void bloom_add_compound(Bloom &b, const compound &cp)
{
    if(!cp.tag.empty() && cp.tag != "*") bloom_add(b, cp.tag.c_str(), cp.tag.size());
    if(!cp.id.empty()) bloom_add(b, cp.id.c_str(), cp.id.size());
    for(const std::string &cls : cp.classes) bloom_add(b, cls.c_str(), cls.size());
}

bool bloom_may_have(const Bloom &b, const char *s, size_t len)
{
    std::uint64_t h = token_hash(s, len);
    return (b.bits[(h >> 6) & 1] & (1ULL << (h & 63))) != 0;
}

bool bloom_may_have_compound(const Bloom &b, const compound &cp)
{
    if(!cp.tag.empty() && cp.tag != "*" && !bloom_may_have(b, cp.tag.c_str(), cp.tag.size()))
        return false;
    if(!cp.id.empty() && !bloom_may_have(b, cp.id.c_str(), cp.id.size()))
        return false;
    for(const std::string &cls : cp.classes)
        if(!bloom_may_have(b, cls.c_str(), cls.size())) return false;
    return true;
}

// Add the tag/id/class token of the element to Bloom; read-only Lexbor cached attribute pointer.
// 把 element 的 tag/id/class token 加进 Bloom；只读 Lexbor 已缓存的属性指针。
void bloom_add_element(Bloom &b, const lxb_dom_node_t *node)
{
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) return;
    lxb_dom_element_t *el = lxb_dom_interface_element((lxb_dom_node_t *) node);
    size_t len = 0;
    const lxb_char_t *n = lxb_dom_element_local_name(el, &len);
    if(n && len) bloom_add(b, (const char *) n, len);
    const lxb_char_t *id = lxb_dom_element_id(el, &len);
    if(id && len) bloom_add(b, (const char *) id, len);
    const lxb_char_t *cls = lxb_dom_element_class(el, &len);
    if(cls && len)
    {
        size_t i = 0;
        while(i < len)
        {
            while(i < len && is_css_ws((unsigned char) cls[i])) ++i;
            size_t begin = i;
            while(i < len && !is_css_ws((unsigned char) cls[i])) ++i;
            if(i > begin) bloom_add(b, (const char *) cls + begin, i - begin);
        }
    }
}

Bloom ancestor_bloom_of_node(const lxb_dom_node_t *node)
{
    Bloom b;
    for(lxb_dom_node_t *p = node ? node->parent : nullptr; p; p = p->parent)
        if(p->type == LXB_DOM_NODE_TYPE_ELEMENT) bloom_add_element(b, p);
    return b;
}

bool match_selector_list(const selector_list &list, const lxb_dom_node_t *node,
                         const Bloom &bloom, size_t depth);

bool match_pseudo(const pseudo_req &p, const lxb_dom_node_t *node,
                  const Bloom &bloom, size_t depth)
{
    switch(p.kind)
    {
    case PSEUDO_FIRST_CHILD: return element_is_first_child(node);
    case PSEUDO_LAST_CHILD: return element_is_last_child(node);
    case PSEUDO_FIRST_OF_TYPE: return element_is_first_of_type(node);
    case PSEUDO_LAST_OF_TYPE: return element_is_last_of_type(node);
    case PSEUDO_ONLY_CHILD:
        return element_is_first_child(node) && element_is_last_child(node);
    case PSEUDO_ONLY_OF_TYPE:
        return element_is_first_of_type(node) && element_is_last_of_type(node);
    case PSEUDO_EMPTY: return element_is_empty(node);
    case PSEUDO_ROOT:
        return node && node->parent && node->parent->type == LXB_DOM_NODE_TYPE_DOCUMENT;
    case PSEUDO_NOT:
        return p.args && !match_selector_list(*p.args, node, bloom, depth + 1);
    case PSEUDO_IS:
    case PSEUDO_WHERE:
        return p.args && match_selector_list(*p.args, node, bloom, depth + 1);
    case PSEUDO_NTH_CHILD:
        return nth_matches(p.a, p.b, nth_element_index(node, false));
    case PSEUDO_NTH_OF_TYPE:
        return nth_matches(p.a, p.b, nth_element_index(node, true));
    default:
        return false;
    }
}

bool match_compound(const compound &cp, const lxb_dom_node_t *node,
                    const Bloom &bloom, size_t depth)
{
    if(!is_element(node)) return false;
    if(cp.code && cp.code(node) == 0) return false;
    if(!match_attrs(node, cp)) return false;
    for(const pseudo_req &p : cp.pseudos)
        if(!match_pseudo(p, node, bloom, depth)) return false;
    return true;
}

bool match_chain_at(const chain &ch, size_t idx, const lxb_dom_node_t *node,
                    const Bloom &bloom, size_t depth)
{
    if(depth > kMaxMatchDepth) return false;
    if(!match_compound(ch.parts[idx], node, bloom, depth)) return false;
    if(idx == 0) return true;

    combinator comb = ch.combs[idx - 1];
    const compound &prev = ch.parts[idx - 1];

    if(comb == COMB_CHILD)
    {
        const lxb_dom_node_t *parent = node->parent;
        if(!parent || !is_element(parent)) return false;
        return match_chain_at(ch, idx - 1, parent, bloom, depth + 1);
    }

    if(comb == COMB_DESCENDANT)
    {
        if(!bloom_may_have_compound(bloom, prev)) return false;
        for(const lxb_dom_node_t *p = node->parent; p; p = p->parent)
            if(is_element(p) && match_chain_at(ch, idx - 1, p, bloom, depth + 1)) return true;
        return false;
    }

    if(comb == COMB_ADJACENT)
    {
        const lxb_dom_node_t *prev_node = previous_element(node);
        return prev_node && match_chain_at(ch, idx - 1, prev_node, bloom, depth + 1);
    }

    // General sibling: Trace back from near to far, ensuring that there is room for backtracking for the selection of a in a ~ b.
    // general sibling：从近到远回溯，保证 a ~ b 中 a 的选择有回退空间。
    for(const lxb_dom_node_t *p = node->prev; p; p = p->prev)
        if(is_element(p) && match_chain_at(ch, idx - 1, p, bloom, depth + 1)) return true;
    return false;
}

bool match_chain(const chain &ch, const lxb_dom_node_t *node,
                 const Bloom &bloom, size_t depth)
{
    if(ch.parts.empty()) return false;
    return match_chain_at(ch, ch.parts.size() - 1, node, bloom, depth);
}

bool match_selector_list(const selector_list &list, const lxb_dom_node_t *node,
                         const Bloom &bloom, size_t depth)
{
    for(const chain &ch : list.chains)
        if(match_chain(ch, node, bloom, depth)) return true;
    return false;
}

/* ---- document 级索引 ---- */

lxb_dom_node_t *document_root(lxb_dom_node_t *node)
{
    lxb_dom_node_t *top = node;
    while(top && top->parent) top = top->parent;
    return top;
}

bool node_under_root(const lxb_dom_node_t *root, const lxb_dom_node_t *node)
{
    if(!root || !node || node == root) return false;
    if(root->type == LXB_DOM_NODE_TYPE_DOCUMENT) return true;
    for(const lxb_dom_node_t *p = node; p; p = p->parent)
        if(p == root) return true;
    return false;
}

std::string attr_value_key(const std::string &name, const lxb_char_t *value, size_t len)
{
    std::string key = name;
    key.push_back('\x1f');
    if(value && len) key.append((const char *) value, len);
    return key;
}

void index_add_attribute(doc_index &idx, lxb_dom_node_t *node,
                         const lxb_char_t *name, size_t name_len,
                         const lxb_char_t *value, size_t value_len)
{
    if(!name || !name_len) return;
    std::string normalized = ascii_lower_copy((const char *) name, name_len);
    idx.attrs[normalized].add(node);
    idx.attr_values[attr_value_key(normalized, value, value_len)].add(node);
}

void index_remove_attribute(doc_index &idx, lxb_dom_node_t *node,
                            const lxb_char_t *name, size_t name_len,
                            const lxb_char_t *value, size_t value_len)
{
    if(!name || !name_len) return;
    std::string normalized = ascii_lower_copy((const char *) name, name_len);
    auto it = idx.attrs.find(normalized);
    if(it != idx.attrs.end()) it->second.remove(node);
    auto vit = idx.attr_values.find(attr_value_key(normalized, value, value_len));
    if(vit != idx.attr_values.end()) vit->second.remove(node);
}

void index_add_element(doc_index &idx, lxb_dom_node_t *node)
{
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT || !idx.valid) return;
    if(!idx.elements.insert(node).second) return;

    if(++idx.count > kMaxIndexElements)
    {
        idx.valid = false;
        idx.elements.clear();
        idx.ids.clear();
        idx.tags.clear();
        idx.classes.clear();
        idx.attrs.clear();
        idx.attr_values.clear();
        return;
    }

    lxb_dom_element_t *el = lxb_dom_interface_element(node);
    size_t len = 0;
    const lxb_char_t *name = lxb_dom_element_local_name(el, &len);
    if(name && len) idx.tags[ascii_lower_copy((const char *) name, len)].add(node);

    const lxb_char_t *id = lxb_dom_element_id(el, &len);
    if(id && len)
    {
        std::string key((const char *) id, len);
        idx.ids[key].add(node);
    }

    const lxb_char_t *cls = lxb_dom_element_class(el, &len);
    if(cls && len)
    {
        size_t i = 0;
        while(i < len)
        {
            while(i < len && is_css_ws((unsigned char) cls[i])) ++i;
            size_t begin = i;
            while(i < len && !is_css_ws((unsigned char) cls[i])) ++i;
            size_t n = i - begin;
            if(n)
            {
                std::string key((const char *) cls + begin, n);
                idx.classes[key].add(node);
            }
        }
    }

    for(lxb_dom_attr_t *a = lxb_dom_element_first_attribute(el); a;
        a = lxb_dom_element_next_attribute(a))
    {
        size_t nlen = 0, vlen = 0;
        const lxb_char_t *an = lxb_dom_attr_local_name(a, &nlen);
        const lxb_char_t *av = lxb_dom_attr_value(a, &vlen);
        index_add_attribute(idx, node, an, nlen, av, vlen);
    }
}

void index_remove_element(doc_index &idx, lxb_dom_node_t *node)
{
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT || !idx.valid) return;
    if(idx.elements.erase(node) == 0) return;
    if(idx.count) --idx.count;

    lxb_dom_element_t *el = lxb_dom_interface_element(node);
    size_t len = 0;
    const lxb_char_t *name = lxb_dom_element_local_name(el, &len);
    if(name && len)
    {
        auto it = idx.tags.find(ascii_lower_copy((const char *) name, len));
        if(it != idx.tags.end()) it->second.remove(node);
    }

    const lxb_char_t *id = lxb_dom_element_id(el, &len);
    if(id && len)
    {
        auto it = idx.ids.find(std::string((const char *) id, len));
        if(it != idx.ids.end()) it->second.remove(node);
    }

    const lxb_char_t *cls = lxb_dom_element_class(el, &len);
    if(cls && len)
    {
        size_t i = 0;
        while(i < len)
        {
            while(i < len && is_css_ws((unsigned char) cls[i])) ++i;
            size_t begin = i;
            while(i < len && !is_css_ws((unsigned char) cls[i])) ++i;
            size_t n = i - begin;
            if(n)
            {
                auto it = idx.classes.find(std::string((const char *) cls + begin, n));
                if(it != idx.classes.end()) it->second.remove(node);
            }
        }
    }

    for(lxb_dom_attr_t *a = lxb_dom_element_first_attribute(el); a;
        a = lxb_dom_element_next_attribute(a))
    {
        size_t nlen = 0, vlen = 0;
        const lxb_char_t *an = lxb_dom_attr_local_name(a, &nlen);
        const lxb_char_t *av = lxb_dom_attr_value(a, &vlen);
        index_remove_attribute(idx, node, an, nlen, av, vlen);
    }
}

void index_add_subtree(doc_index &idx, lxb_dom_node_t *root)
{
    if(!root || !idx.valid) return;
    lxb_dom_node_t *node = root;
    while(node)
    {
        if(node->type == LXB_DOM_NODE_TYPE_ELEMENT) index_add_element(idx, node);
        if(!idx.valid) return;
        if(node->first_child)
        {
            node = node->first_child;
            continue;
        }
        while(node && node != root && !node->next) node = node->parent;
        if(!node || node == root) break;
        node = node->next;
    }
}

void index_remove_subtree(doc_index &idx, lxb_dom_node_t *root)
{
    if(!root || !idx.valid) return;
    lxb_dom_node_t *node = root;
    while(node)
    {
        if(node->type == LXB_DOM_NODE_TYPE_ELEMENT) index_remove_element(idx, node);
        if(!idx.valid) return;
        if(node->first_child)
        {
            node = node->first_child;
            continue;
        }
        while(node && node != root && !node->next) node = node->parent;
        if(!node || node == root) break;
        node = node->next;
    }
}

void index_class_remove(doc_index &idx, lxb_dom_node_t *node,
                        const lxb_char_t *value, size_t len)
{
    if(!value || !len) return;
    size_t i = 0;
    while(i < len)
    {
        while(i < len && is_css_ws((unsigned char) value[i])) ++i;
        size_t begin = i;
        while(i < len && !is_css_ws((unsigned char) value[i])) ++i;
        size_t n = i - begin;
        if(n)
        {
            auto it = idx.classes.find(std::string((const char *) value + begin, n));
            if(it != idx.classes.end()) it->second.remove(node);
        }
    }
}

void index_class_add(doc_index &idx, lxb_dom_node_t *node,
                     const lxb_char_t *value, size_t len)
{
    if(!value || !len) return;
    size_t i = 0;
    while(i < len)
    {
        while(i < len && is_css_ws((unsigned char) value[i])) ++i;
        size_t begin = i;
        while(i < len && !is_css_ws((unsigned char) value[i])) ++i;
        size_t n = i - begin;
        if(n) idx.classes[std::string((const char *) value + begin, n)].add(node);
    }
}

// After the attribute is changed, only the bucket hit by this node is modified, and the entire document is not rebuilt. old_value is the value before the change;
// The current value is re-read from Lexbor.
// 属性变更后只动这个节点命中的桶，不整棵文档重建。old_value 是变更前值；
// 当前值从 Lexbor 重新读。
void index_attribute_changed(doc_index &idx, lxb_dom_node_t *node,
                             const char *attr_name, const char *old_value,
                             size_t old_len)
{
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT || !attr_name || !idx.valid) return;
    size_t name_len = std::strlen(attr_name);
    std::string normalized = ascii_lower_copy(attr_name, name_len);

    const lxb_char_t *old = (const lxb_char_t *) old_value;
    index_remove_attribute(idx, node, (const lxb_char_t *) attr_name, name_len, old, old_len);
    if(normalized == "id")
    {
        if(old_len) idx.ids[std::string(old_value, old_len)].remove(node);
    }
    else if(normalized == "class")
    {
        index_class_remove(idx, node, old, old_len);
    }

    lxb_dom_element_t *el = lxb_dom_interface_element(node);
    size_t vlen = 0;
    const lxb_char_t *v = lxb_dom_element_get_attribute(el,
        (const lxb_char_t *) attr_name, name_len, &vlen);
    index_add_attribute(idx, node, (const lxb_char_t *) attr_name, name_len, v, vlen);
    if(normalized == "id")
    {
        if(v && vlen) idx.ids[std::string((const char *) v, vlen)].add(node);
    }
    else if(normalized == "class")
    {
        index_class_add(idx, node, v, vlen);
    }
    idx.order_dirty = true;
}

doc_index *get_index_locked(lxb_dom_node_t *root)
{
    lxb_dom_node_t *top = document_root(root);
    if(!top || top->type != LXB_DOM_NODE_TYPE_DOCUMENT) return nullptr;

    auto it = g_indexes.find(top);
    if(it != g_indexes.end() && it->second && it->second->valid)
        return it->second.get();
    if(it != g_indexes.end()) g_indexes.erase(it);

    auto idx = std::make_unique<doc_index>();
    idx->generation = g_generation;
    lxb_dom_node_t *node = top->first_child;
    while(node)
    {
        index_add_element(*idx, node);
        if(!idx->valid) break;
        if(node->first_child)
        {
            node = node->first_child;
            continue;
        }
        while(node && node != top && !node->next) node = node->parent;
        if(!node || node == top) break;
        node = node->next;
    }
    if(g_indexes.size() > 8) g_indexes.clear();
    doc_index *raw = idx.get();
    g_indexes.emplace(top, std::move(idx));
    return raw;
}

bool collect_index_candidates(doc_index *idx, const compound &cp, lxb_dom_node_t *root,
                              std::vector<lxb_dom_node_t *> &out)
{
    if(!idx || !idx->valid) return false;

    const node_bucket *best = nullptr;
    bool empty_set = false;

    auto consider_missing = [&](void) { empty_set = true; };
    auto consider_bucket = [&](const node_bucket *bucket) {
        if(!bucket) { consider_missing(); return; }
        if(!best || bucket->size() < best->size()) best = bucket;
    };

    if(!cp.id.empty())
    {
        auto it = idx->ids.find(cp.id);
        if(it == idx->ids.end()) consider_missing();
        else consider_bucket(&it->second);
    }
    if(!cp.tag.empty() && cp.tag != "*")
    {
        auto it = idx->tags.find(ascii_lower_copy(cp.tag.c_str(), cp.tag.size()));
        if(it == idx->tags.end()) consider_missing();
        else consider_bucket(&it->second);
    }
    if(!cp.classes.empty())
    {
        for(const std::string &cls : cp.classes)
        {
            auto it = idx->classes.find(cls);
            if(it == idx->classes.end()) { consider_missing(); break; }
            consider_bucket(&it->second);
        }
    }

    for(const attr_req &r : cp.attrs)
    {
        if(r.op == ATTR_EXISTS)
        {
            std::string name = ascii_lower_copy(r.name.c_str(), r.name.size());
            auto it = idx->attrs.find(name);
            if(it == idx->attrs.end()) { consider_missing(); break; }
            consider_bucket(&it->second);
        }
        else if(r.op == ATTR_EQUALS && !r.ci)
        {
            std::string name = ascii_lower_copy(r.name.c_str(), r.name.size());
            auto it = idx->attr_values.find(attr_value_key(name,
                (const lxb_char_t *) r.value.c_str(), r.value.size()));
            if(it == idx->attr_values.end()) { consider_missing(); break; }
            consider_bucket(&it->second);
        }
    }

    // Determine the empty set
    // 确定空集
    if(empty_set) return true;
    if(!best) return false;
    for(lxb_dom_node_t *node : best->nodes)
        if(node_under_root(root, node)) out.push_back(node);
    return true;
}

std::string result_key(const std::string &selector, lxb_dom_node_t *root)
{
    return selector + "\x1f" + std::to_string((std::uintptr_t) root);
}

// Index buckets may no longer be in document order after property changes/node movements; they are sorted only when necessary.
// 索引桶在属性变更/节点移动后可能不再按文档顺序；只在需要时排序。
int document_order_compare(const lxb_dom_node_t *a, const lxb_dom_node_t *b)
{
    if(a == b) return 0;
    if(!a) return -1;
    if(!b) return 1;

    std::vector<const lxb_dom_node_t *> pa, pb;
    for(const lxb_dom_node_t *n = a; n; n = n->parent) pa.push_back(n);
    for(const lxb_dom_node_t *n = b; n; n = n->parent) pb.push_back(n);

    for(const lxb_dom_node_t *n : pa)
        // B is an ancestor of a
        // b 是 a 的祖先
        if(n == b) return 1;
    for(const lxb_dom_node_t *n : pb)
        // A is an ancestor of b
        // a 是 b 的祖先
        if(n == a) return -1;

    std::reverse(pa.begin(), pa.end());
    std::reverse(pb.begin(), pb.end());
    size_t n = std::min(pa.size(), pb.size());
    size_t i = 0;
    while(i < n && pa[i] == pb[i]) ++i;
    if(i >= n) return 0;

    const lxb_dom_node_t *ca = pa[i];
    const lxb_dom_node_t *cb = pb[i];
    for(const lxb_dom_node_t *it = ca; it; it = it->next)
        if(it == cb) return -1;
    return 1;
}

void sort_document_order(std::vector<lxb_dom_node_t *> &nodes)
{
    std::sort(nodes.begin(), nodes.end(), [](const lxb_dom_node_t *a, const lxb_dom_node_t *b) {
        return document_order_compare(a, b) < 0;
    });
}

bool selector_enabled()
{
    static int cached = -1;
    if(cached >= 0) return cached != 0;
    const char *v = std::getenv("WEBGLANCE_JIT_SELECTOR");
    cached = (v && (v[0] == '0' || v[0] == 'n' || v[0] == 'N')) ? 0 : 1;
    return cached != 0;
}

} // namespace

void wg_jit_selector_reset()
{
    std::lock_guard<std::mutex> lock(g_mu);
    ++g_generation;
    if(g_generation == 0) g_generation = 1;
    g_indexes.clear();
    g_results.clear();
}

void wg_jit_selector_note_mutation(int kind, lxb_dom_node_t *target,
                                   const std::vector<lxb_dom_node_t *> &added,
                                   const std::vector<lxb_dom_node_t *> &removed,
                                   const char *attr_name, const char *old_value,
                                   size_t old_len)
{
    std::lock_guard<std::mutex> lock(g_mu);
    ++g_generation;
    if(g_generation == 0) g_generation = 1;
    g_results.clear();

    // CharacterData does not affect tag/id/class/attribute indexing
    // characterData 不影响 tag/id/class/属性索引
    if(kind == 2) return;

    lxb_dom_node_t *top = document_root(target);
    if(!top) return;
    auto it = g_indexes.find(top);
    if(it == g_indexes.end() || !it->second || !it->second->valid) return;
    doc_index &idx = *it->second;

    if(kind == 1)
    {
        index_attribute_changed(idx, target, attr_name, old_value, old_len);
        return;
    }

    if(kind == 0)
    {
        for(lxb_dom_node_t *node : added)
            if(node) index_add_subtree(idx, node);
        for(lxb_dom_node_t *node : removed)
            if(node) index_remove_subtree(idx, node);
        if(!added.empty() || !removed.empty()) idx.order_dirty = true;
    }
}

bool wg_jit_selector_try_match(struct lxb_dom_node *node, const std::string &selector, bool *matched)
{
    if(!matched) return false;
    if(!selector_enabled() || !wg_jit_enabled() || !node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) return false;

    std::lock_guard<std::mutex> lock(g_mu);
    bool ok = false;
    selector_entry *e = get_entry_locked(selector, &ok);
    if(!ok || !e) return false;

    Bloom bloom = ancestor_bloom_of_node(node);
    *matched = match_selector_list(e->list, node, bloom, 0);
    wg_jit_note_hit(WG_JIT_SELECTOR);
    return true;
}

bool wg_jit_selector_try_find(struct lxb_dom_node *root, const std::string &selector,
                              int stop_after, std::vector<struct lxb_dom_node *> &out)
{
    if(!selector_enabled() || !wg_jit_enabled() || !root) return false;

    std::lock_guard<std::mutex> lock(g_mu);
    out.clear();

    std::string simple_id;
    if(simple_id_selector(selector, simple_id))
    {
        doc_index *idx = get_index_locked(root);
        if(idx && idx->valid)
        {
            std::vector<lxb_dom_node_t *> nodes;
            auto it = idx->ids.find(simple_id);
            if(it != idx->ids.end())
            {
                nodes.reserve(it->second.nodes.size());
                for(lxb_dom_node_t *node : it->second.nodes)
                    if(node_within_root(root, node)) nodes.push_back(node);
            }
            if(stop_after > 0 && (int) nodes.size() > stop_after)
                nodes.resize(stop_after);
            out = std::move(nodes);
            wg_jit_note_hit(WG_JIT_SELECTOR);
            return true;
        }
    }

    bool ok = false;
    selector_entry *e = get_entry_locked(selector, &ok);
    if(!ok || !e) return false;

    out.clear();

    std::string key = result_key(selector, root);
    if(stop_after == 0)
    {
        auto it = g_results.find(key);
        if(it != g_results.end() && it->second.generation == g_generation &&
           it->second.root == root)
        {
            out = it->second.nodes;
            wg_jit_note_hit(WG_JIT_SELECTOR);
            return true;
        }
    }

    // Query planning: Take the smallest subset of"necessary constraints"from each chain in the selector list;
    // When all chains have candidates, perform right-to-left matching only on these candidates to avoid a full tree scan.
    // 查询规划：选择器列表里每条链各取一个“必要约束”的最小子集；
    // 所有链都有候选时，只在这些候选上做右到左匹配，避免全树扫描。
    doc_index *idx = nullptr;
    bool have_candidates = e->list.chains.size() > 0;
    std::vector<lxb_dom_node_t *> candidates;

    Bloom root_bloom;
    if(root->type == LXB_DOM_NODE_TYPE_ELEMENT) bloom_add_element(root_bloom, root);
    for(lxb_dom_node_t *p = root->parent; p; p = p->parent)
        if(p->type == LXB_DOM_NODE_TYPE_ELEMENT) bloom_add_element(root_bloom, p);

    if(have_candidates)
    {
        for(const chain &ch : e->list.chains)
        {
            if(ch.parts.empty())
            {
                have_candidates = false;
                break;
            }

            bool chain_has_candidates = false;
            std::vector<lxb_dom_node_t *> chain_candidates;
            idx = get_index_locked(root);
            if(idx && idx->valid)
            {
                // The nodes in the candidate set must potentially match the **rightmost compound selector** of the chain: right-to-left matching starts here.
                // If the bucket of the left-end compound selector is used (e.g.,`ul > li`selects`ul`), these nodes themselves
                // If the predicate at the end of the chain is not satisfied, the entire chain will be judged as empty.
                // 候选集的节点必须可能匹配链的**最右复合选择器**：右到左匹配从这里起步。
                // 若用左端复合选择器的桶（例如 `ul > li` 选 `ul`），这些节点本身
                // 不满足链尾谓词，结果会整条链都判空。
                const compound &last = ch.parts.back();
                if(collect_index_candidates(idx, last, root, chain_candidates))
                    chain_has_candidates = true;
            }

            if(!chain_has_candidates)
            {
                have_candidates = false;
                break;
            }
            if(!chain_candidates.empty()) candidates.insert(candidates.end(),
                                                            chain_candidates.begin(),
                                                            chain_candidates.end());
        }
    }

    if(have_candidates)
    {
        // The bucket order may change after attribute changes/node movements; there may also be interleaving when multiple chains are merged.
        // 属性变更/节点移动后桶顺序可能变；多条链合并时也会有交错。
        if(e->list.chains.size() > 1 || (idx && idx->order_dirty))
        {
            std::sort(candidates.begin(), candidates.end());
            candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());
            sort_document_order(candidates);
            idx->order_dirty = false;
        }
        else
        {
            std::sort(candidates.begin(), candidates.end());
            candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());
        }

        for(lxb_dom_node_t *node : candidates)
        {
            Bloom bloom = ancestor_bloom_of_node(node);
            if(match_selector_list(e->list, node, bloom, 0))
            {
                out.push_back(node);
                wg_jit_note_hit(WG_JIT_SELECTOR);
                if(stop_after > 0 && (int) out.size() >= stop_after) break;
            }
        }
    }
    else
    {
        // Pointer-based preorder traversal; uses a Bloom stack to maintain ancestor tokens, without creating an additional children vector.
        // 指针式先序遍历；用 Bloom 栈维护祖先 token，不额外建 children 向量。
        lxb_dom_node_t *node = root->first_child;
        Bloom bloom = root_bloom;
        std::vector<Bloom> stack;
        while(node)
        {
            if(node->type == LXB_DOM_NODE_TYPE_ELEMENT &&
               match_selector_list(e->list, node, bloom, 0))
            {
                out.push_back(node);
                wg_jit_note_hit(WG_JIT_SELECTOR);
                if(stop_after > 0 && (int) out.size() >= stop_after) break;
            }

            if(node->first_child)
            {
                stack.push_back(bloom);
                if(node->type == LXB_DOM_NODE_TYPE_ELEMENT) bloom_add_element(bloom, node);
                node = node->first_child;
                continue;
            }
            while(node && node != root && !node->next)
            {
                node = node->parent;
                if(node == root) break;
                if(!stack.empty())
                {
                    bloom = stack.back();
                    stack.pop_back();
                }
            }
            if(!node || node == root) break;
            node = node->next;
        }
    }

    if(stop_after == 0 && out.size() <= kMaxCachedNodes)
    {
        if(g_results.size() >= kMaxResultEntries) g_results.clear();
        result_entry re;
        re.generation = g_generation;
        re.root = root;
        re.selector = selector;
        re.nodes = out;
        g_results.emplace(std::move(key), std::move(re));
    }

    return true;
}
