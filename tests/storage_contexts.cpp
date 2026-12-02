#include "js_dom.h"
#include "lexbor/html/interfaces/document.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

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
    bool allow_cors = true;
    std::vector<std::string> request_headers;
};

static int net_fetch(void* user, const char*, const char*, const char* headers, const char*,
                     int, int, char** out_body, int* out_len, int* out_status,
                     char** out_headers, char*, int)
{
    TestHost* host = static_cast<TestHost*>(user);
    host->request_headers.emplace_back(headers ? headers : "");
    const char* response = host->allow_cors ? "Access-Control-Allow-Origin: https://parent.test\r\n" : "";
    size_t size = std::strlen(response) + 1;
    *out_headers = static_cast<char*>(std::malloc(size));
    if(!*out_headers) return -1;
    std::memcpy(*out_headers, response, size);
    *out_body = nullptr;
    *out_len = 0;
    *out_status = 200;
    return 0;
}

static void net_free(void*, char* data)
{
    std::free(data);
}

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
    {
        TestHost host;
        host.url = "about:blank";
        host.origin = "https://parent.test";
        host.hooks.user = &host;
        host.hooks.document_url = document_url;
        host.hooks.document_origin = document_origin;
        host.hooks.net_fetch = net_fetch;
        host.hooks.net_free = net_free;
        lxb_html_document_t* doc = make_document();
        js_engine* current = doc ? js_engine_create(doc, 800, 600, &host.hooks) : nullptr;
        ok = current && evaluate(current, R"JS(
            window.origin = 'replacement';
            var response = __miniRequest('GET', 'https://other.test/path', '', '', 1000);
            if (response.status !== 200 || response.error) throw new Error('inherited origin request');
            fetch('https://other.test/path');
            var sameOrigin = __miniRequest('GET', 'https://parent.test:443/path', '', '', 1000);
            if (sameOrigin.status !== 200 || sameOrigin.error) throw new Error('same origin request');
        )JS") && ok;
        ok = host.request_headers.size() == 3 &&
             host.request_headers[0] == "Origin: https://parent.test\r\n" &&
             host.request_headers[1] == "Origin: https://parent.test\r\n" &&
             host.request_headers[2].empty() && ok;
        host.allow_cors = false;
        ok = current && evaluate(current, R"JS(
            var blocked = __miniRequest('GET', 'https://other.test/path', '', '', 1000);
            if (blocked.status !== 0 || !blocked.error) throw new Error('CORS mismatch accepted');
        )JS") && ok;
        host.origin = "null";
        ok = current && evaluate(current, R"JS(
            var opaque = __miniRequest('GET', 'https://parent.test/path', '', '', 1000);
            if (opaque.status !== 0 || !opaque.error) throw new Error('opaque CORS mismatch accepted');
        )JS") && ok;
        ok = host.request_headers.size() == 5 &&
             host.request_headers[4] == "Origin: null\r\n" && ok;
        if(current) js_engine_destroy(current);
        if(doc) lxb_html_document_destroy(doc);
    }
    if(!ok) std::fprintf(stderr, "storage context regression failed\n");
    return ok ? 0 : 1;
}
