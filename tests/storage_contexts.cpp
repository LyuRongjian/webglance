#include "js_dom.h"
#include "lexbor/html/interfaces/document.h"

#include <cstdio>
#include <cstring>
#include <string>

using namespace mini_ele;

struct TestHost
{
    js_host hooks{};
    lxb_html_document_t* child_doc = nullptr;
    TestHost* child_host = nullptr;
    js_engine* child = nullptr;
    std::string persisted;
    const char* ident = "";
    const char* origin = "null";
    const char* url = "";
    bool child_ok = true;
    int reentries = 0;
};

static const char* document_origin(void* user)
{
    return static_cast<TestHost*>(user)->origin;
}

static size_t document_url(void* user, char* out, int cap)
{
    TestHost* host = static_cast<TestHost*>(user);
    int n = std::snprintf(out, static_cast<size_t>(cap), "%s", host->url);
    return n > 0 ? static_cast<size_t>(n) : 0;
}

static size_t store_ident(void* user, char* out, int cap)
{
    TestHost* host = static_cast<TestHost*>(user);
    int n = std::snprintf(out, static_cast<size_t>(cap), "%s", host->ident);
    return n > 0 ? static_cast<size_t>(n) : 0;
}

static bool evaluate(js_engine* engine, const char* code)
{
    return js_eval_global(engine, code, std::strlen(code), "storage_contexts");
}

static int write_store(void* user, const char* text, int len)
{
    TestHost* host = static_cast<TestHost*>(user);
    host->persisted.assign(text, static_cast<size_t>(len));
    if(host->child_doc && !host->child)
    {
        host->child = js_engine_create(host->child_doc, 800, 600, &host->child_host->hooks);
        host->child_ok = host->child && evaluate(host->child,
            "sessionStorage.setItem('child-session', 's');"
            "localStorage.setItem('child-local', 'l');");
    }
    else if(host->child && host->reentries == 1)
        js_run_document_scripts(host->child);
    else if(host->child && host->reentries == 2)
        js_tick(host->child, 0);
    if(host->child_doc) host->reentries++;
    return 1;
}

static lxb_html_document_t* make_document()
{
    lxb_html_document_t* doc = lxb_html_document_create();
    const char* html = "<!doctype html><html><body><div id='owned'></div></body></html>";
    if(!doc || lxb_html_document_parse(doc, reinterpret_cast<const lxb_char_t*>(html),
                                        std::strlen(html)) != LXB_STATUS_OK)
    {
        if(doc) lxb_html_document_destroy(doc);
        return nullptr;
    }
    return doc;
}

int main()
{
    TestHost parent, child;
    parent.hooks.user = &parent;
    parent.hooks.storage_write = write_store;
    parent.hooks.storage_ident = store_ident;
    parent.hooks.document_origin = document_origin;
    parent.ident = "parent-store";
    parent.origin = "https://parent.test";
    child.hooks.user = &child;
    child.hooks.storage_write = write_store;
    child.hooks.storage_ident = store_ident;
    child.hooks.document_origin = document_origin;
    child.hooks.document_url = document_url;
    child.ident = "child-store";
    child.origin = "null";
    child.url = "about:blank";
    lxb_html_document_t* parent_doc = make_document();
    parent.child_doc = make_document();
    parent.child_host = &child;
    if(!parent_doc || !parent.child_doc) return 1;
    js_engine* engine = js_engine_create(parent_doc, 800, 600, &parent.hooks);
    bool ok = engine && evaluate(engine, R"JS(
        function check(x, message) { if (!x) throw new Error(message); }
        check(window.origin === 'https://parent.test', 'parent origin');
        var owned = document.getElementById('owned');
        for (var i = 0; i < 3; i++) {
            localStorage.setItem('reentry', String(i));
            check(document.getElementById('owned') === owned, 'nested engine changed document: ' + i);
        }
        localStorage.removeItem('reentry');
        var p = Storage.prototype;
        localStorage.setItem('parent-local', 'l');
        p.setItem.call(sessionStorage, 'parent-session', 's');
        check(p.getItem.call(sessionStorage, 'parent-session') === 's', 'session get');
        check(p.key.call(sessionStorage, 0) === 'parent-session', 'session key');
        check(sessionStorage.length === 1, 'session length');
        p.removeItem.call(sessionStorage, 'parent-session');
        check(sessionStorage.length === 0, 'session remove');
        p.setItem.call(sessionStorage, 'parent-session', 's');
        p.clear.call(sessionStorage);
        check(sessionStorage.length === 0, 'session clear');
        check(p.getItem.call(localStorage, 'parent-local') === 'l', 'local get');
        check(p.key.call(localStorage, 0) === 'parent-local', 'local key');
        p.removeItem.call(localStorage, 'parent-local');
        check(localStorage.length === 0, 'local remove');
        p.setItem.call(localStorage, 'parent-local', 'l');
        p.clear.call(localStorage);
        check(localStorage.length === 0, 'local clear');
    )JS");
    ok = ok && parent.child_ok && parent.child && evaluate(parent.child, R"JS(
        if (window.origin !== 'null' || location.origin !== 'null' ||
            sessionStorage.getItem('child-session') !== 's' ||
            localStorage.getItem('child-local') !== 'l' ||
            sessionStorage.length !== 1 || localStorage.length !== 1)
            throw new Error('other context changed');
        location.hash = 'fragment';
        if (location.origin !== 'null') throw new Error('location origin changed after hash');
        window.origin = 'replacement';
        if (window.origin !== 'replacement') throw new Error('origin is not replaceable');
    )JS");
    ok = ok && parent.persisted.find("parent-local") == std::string::npos &&
         child.persisted.find("child-local") != std::string::npos;
    if(parent.child) js_engine_destroy(parent.child);
    if(engine) js_engine_destroy(engine);
    lxb_html_document_destroy(parent.child_doc);
    lxb_html_document_destroy(parent_doc);
    const struct { const char* url; const char* expected; } cases[] = {
        {"http://USER:PASS@EXAMPLE.test:80/path", "http://example.test"},
        {"https://example.test:443/path", "https://example.test"},
        {"http://[::1]:8001/path", "http://[::1]:8001"},
        {"blob:https://example.test/id", "https://example.test"},
        {"data:text/plain,hello", "null"},
        {"file:///test.html", "null"}
    };
    for(const auto& item : cases)
    {
        TestHost host;
        host.url = item.url;
        host.hooks.user = &host;
        host.hooks.document_url = document_url;
        lxb_html_document_t* doc = make_document();
        js_engine* current = doc ? js_engine_create(doc, 800, 600, &host.hooks) : nullptr;
        std::string code = "if (location.origin !== '" + std::string(item.expected) +
            "') throw new Error('location origin');"
            "var originGetter = Object.getOwnPropertyDescriptor(location, 'origin').get;"
            "try { originGetter.call({}); throw new Error('invalid location receiver'); }"
            "catch (e) { if (!(e instanceof TypeError)) throw e; }"
            "location.hash = 'fragment';"
            "if (location.origin !== '" + std::string(item.expected) +
            "') throw new Error('location origin after hash');";
        ok = current && evaluate(current, code.c_str()) && ok;
        if(current) js_engine_destroy(current);
        if(doc) lxb_html_document_destroy(doc);
    }
    if(!ok) std::fprintf(stderr, "storage context regression failed\n");
    return ok ? 0 : 1;
}
