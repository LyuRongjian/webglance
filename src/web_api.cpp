/*
 * web_api.cpp —— 阶段57：轻量 Web API 后端。
 *
 * 三个子集：
 *   1. IndexedDB：SQLite 存 object store / record，按 origin 隔离；支持
 *      open / createObjectStore / put / add / get / getAll / delete / clear / count / keys。
 *      值按 JSON 文本存（结构化克隆只到 JSON 能表达的范围），事务是顺序执行 + 完成事件，
 *      不做真正回滚。
 *   2. WebAudio：miniaudio 的设备 + 8 个振荡器槽，支持 AudioContext / OscillatorNode /
 *      GainNode 的常用路径；不接 decodeAudioData，不做 AudioWorklet。
 *   3. Worker：每个 Worker 一个独立 JSRuntime + 线程 + 消息队列；支持 file:/http(s):/data:
 *      外部脚本、importScripts、addEventListener、模块脚本，postMessage / onmessage 由主循环 tick 派发。
 *
 * 规矩不变：不改第三方源码；平台细节只在 audio_miniaudio.c 和 storage 路径里。
 */

#include "web_api.h"
#include "js_dom.h"
#include "audio_miniaudio.h"
#include "net_win.h"

extern "C"
{
#include <quickjs.h>
#include <sqlite3.h>
}

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace
{
/* ---------------------------------------------------------------- 小工具 */

static std::string js_to_string(JSContext* ctx, JSValueConst v)
{
    const char* s = JS_ToCString(ctx, v);
    std::string out(s ? s : "");
    if(s) JS_FreeCString(ctx, s);
    return out;
}

static int js_to_int(JSContext* ctx, JSValueConst v, int fallback)
{
    int32_t n = fallback;
    if(JS_ToInt32(ctx, &n, v) < 0) return fallback;
    return (int) n;
}

static double js_to_double(JSContext* ctx, JSValueConst v, double fallback)
{
    double d = fallback;
    if(JS_ToFloat64(ctx, &d, v) < 0) return fallback;
    return d;
}

static std::string json_quote(const std::string& s)
{
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for(char c : s)
    {
        switch(c)
        {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if((unsigned char) c < 0x20)
                {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", (unsigned) (unsigned char) c);
                    out += buf;
                }
                else
                {
                    out.push_back(c);
                }
        }
    }
    out.push_back('"');
    return out;
}

static std::string json_array_of(const std::vector<std::string>& values)
{
    std::string out = "[";
    for(size_t i = 0; i < values.size(); i++)
    {
        if(i) out.push_back(',');
        out += values[i];
    }
    out.push_back(']');
    return out;
}

static uint64_t fnv1a64(const std::string& s)
{
    uint64_t h = 1469598103934665603ull;
    for(char c : s)
    {
        h ^= (unsigned char) c;
        h *= 1099511628211ull;
    }
    return h;
}

static std::string data_dir()
{
#ifdef _WIN32
    const char* lad = std::getenv("LOCALAPPDATA");
    std::string  base = (lad && lad[0]) ? lad : ".";
    base += "\\webglance\\idb";
#else
    std::string base = ".webglance/idb";
#endif
    std::filesystem::create_directories(base);
    return base;
}

/* ---------------------------------------------------------------- IndexedDB */

struct IdbDatabase
{
    sqlite3* db = nullptr;
    std::string path;
};

struct WebApiState
{
    std::string                       origin;
    const mini_ele::js_host*          host = nullptr;
    std::map<std::string, IdbDatabase> dbs;
    JSValue                           tick_fn = JS_UNDEFINED;
};

// Pre-declaration: Worker defines in the second half of the document
// 前置声明：Worker 在文件后半段定义
struct Worker;

struct WebApiImpl : WebApiState
{
    std::vector<std::unique_ptr<Worker>> workers;
};

static WebApiImpl* state_of(JSContext* ctx)
{
    return (WebApiImpl*) JS_GetContextOpaque(ctx);
}

static std::string idb_key(WebApiImpl* st, const std::string& name)
{
    return st->origin + "\n" + name;
}

static IdbDatabase* idb_db(WebApiImpl* st, const std::string& name, bool create)
{
    std::string key = idb_key(st, name);
    auto        it  = st->dbs.find(key);
    if(it != st->dbs.end()) return &it->second;

    std::string path = data_dir() + "\\" + std::to_string(fnv1a64(key)) + ".db";
    sqlite3*    db   = nullptr;
    int         rc   = sqlite3_open_v2(path.c_str(), &db,
                                      SQLITE_OPEN_READWRITE | (create ? SQLITE_OPEN_CREATE : 0) |
                                          SQLITE_OPEN_FULLMUTEX,
                                      nullptr);
    if(rc != SQLITE_OK)
    {
        std::fprintf(stderr, "[idb] 打不开 %s：%s\n", path.c_str(), db ? sqlite3_errmsg(db) : "open failed");
        if(db) sqlite3_close(db);
        return nullptr;
    }
    sqlite3_busy_timeout(db, 5000);

    if(create)
    {
        const char* schema =
            "CREATE TABLE IF NOT EXISTS meta(key TEXT PRIMARY KEY, value TEXT);"
            "CREATE TABLE IF NOT EXISTS stores("
            " name TEXT PRIMARY KEY, key_path TEXT NOT NULL DEFAULT '', auto_increment INTEGER NOT NULL DEFAULT 0,"
            " next_id INTEGER NOT NULL DEFAULT 1);"
            "CREATE TABLE IF NOT EXISTS indexes("
            " store TEXT NOT NULL, name TEXT NOT NULL, key_path TEXT NOT NULL, uniqueness INTEGER NOT NULL DEFAULT 0,"
            " PRIMARY KEY(store,name));"
            "CREATE TABLE IF NOT EXISTS records("
            " store TEXT NOT NULL, key TEXT NOT NULL, sort TEXT NOT NULL, value TEXT NOT NULL,"
            " PRIMARY KEY(store,key));"
            "CREATE INDEX IF NOT EXISTS records_sort ON records(store,sort);";
        if(sqlite3_exec(db, schema, nullptr, nullptr, nullptr) != SQLITE_OK)
        {
            std::fprintf(stderr, "[idb] 建表失败：%s\n", sqlite3_errmsg(db));
            sqlite3_close(db);
            return nullptr;
        }
    }

    IdbDatabase entry;
    entry.db   = db;
    entry.path = path;
    auto res   = st->dbs.emplace(key, std::move(entry));
    return &res.first->second;
}

static bool idb_store_exists(sqlite3* db, const std::string& store)
{
    sqlite3_stmt* stmt = nullptr;
    if(sqlite3_prepare_v2(db, "SELECT 1 FROM stores WHERE name=?1", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, store.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = sqlite3_step(stmt) == SQLITE_ROW;
    sqlite3_finalize(stmt);
    return ok;
}

static int idb_version(WebApiImpl* st, const std::string& name, int requested, int* old_version)
{
    IdbDatabase* d = idb_db(st, name, true);
    if(!d) return 0;

    int current = 0;
    sqlite3_stmt* stmt = nullptr;
    if(sqlite3_prepare_v2(d->db, "SELECT value FROM meta WHERE key='version'", -1, &stmt, nullptr) == SQLITE_OK)
    {
        if(sqlite3_step(stmt) == SQLITE_ROW)
        {
            const char* v = (const char*) sqlite3_column_text(stmt, 0);
            current = v ? std::atoi(v) : 0;
        }
        sqlite3_finalize(stmt);
    }
    if(old_version) *old_version = current;

    if(current <= 0)
    {
        current = requested > 0 ? requested : 1;
        sqlite3_stmt* ins = nullptr;
        if(sqlite3_prepare_v2(d->db, "INSERT OR REPLACE INTO meta(key,value) VALUES('version',?1)", -1, &ins,
                              nullptr) == SQLITE_OK)
        {
            std::string v = std::to_string(current);
            sqlite3_bind_text(ins, 1, v.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_step(ins);
            sqlite3_finalize(ins);
        }
    }
    else if(requested > current)
    {
        current = requested;
        sqlite3_stmt* up = nullptr;
        if(sqlite3_prepare_v2(d->db, "UPDATE meta SET value=?1 WHERE key='version'", -1, &up, nullptr) == SQLITE_OK)
        {
            std::string v = std::to_string(current);
            sqlite3_bind_text(up, 1, v.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_step(up);
            sqlite3_finalize(up);
        }
    }
    return current;
}

static JSValue idb_open_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 1) return JS_NULL;
    std::string name = js_to_string(ctx, argv[0]);
    int         req  = argc > 1 ? js_to_int(ctx, argv[1], 1) : 1;
    int         oldv = 0;
    int         ver  = idb_version(st, name, req, &oldv);
    if(ver <= 0) return JS_NULL;
    char buf[128];
    std::snprintf(buf, sizeof buf, "{\"version\":%d,\"oldVersion\":%d,\"created\":%s}", ver, oldv,
                  oldv == 0 ? "true" : "false");
    return JS_NewString(ctx, buf);
}

static JSValue idb_delete_db_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 1) return JS_FALSE;
    std::string name = js_to_string(ctx, argv[0]);
    std::string key  = idb_key(st, name);
    auto        it   = st->dbs.find(key);
    if(it != st->dbs.end())
    {
        std::string path = it->second.path;
        sqlite3_close(it->second.db);
        st->dbs.erase(it);
        std::filesystem::remove(path);
    }
    else
    {
        std::string path = data_dir() + "\\" + std::to_string(fnv1a64(key)) + ".db";
        std::filesystem::remove(path);
    }
    return JS_TRUE;
}

static JSValue idb_create_store_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 2) return JS_FALSE;
    std::string name  = js_to_string(ctx, argv[0]);
    std::string store = js_to_string(ctx, argv[1]);
    std::string key_path = argc > 2 ? js_to_string(ctx, argv[2]) : "";
    int         auto_inc = argc > 3 ? js_to_int(ctx, argv[3], 0) : 0;

    IdbDatabase* d = idb_db(st, name, true);
    if(!d) return JS_FALSE;
    sqlite3_stmt* stmt = nullptr;
    if(sqlite3_prepare_v2(d->db,
                          "INSERT INTO stores(name,key_path,auto_increment,next_id) VALUES(?1,?2,?3,1)", -1,
                          &stmt, nullptr) != SQLITE_OK)
    {
        std::fprintf(stderr, "[idb] createStore prepare 失败：%s\n", sqlite3_errmsg(d->db));
        return JS_FALSE;
    }
    sqlite3_bind_text(stmt, 1, store.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, key_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 3, auto_inc ? 1 : 0);
    int rc = sqlite3_step(stmt);
    if(rc != SQLITE_DONE) std::fprintf(stderr, "[idb] createStore step=%d 失败：%s\n", rc, sqlite3_errmsg(d->db));
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? JS_TRUE : JS_FALSE;
}

static JSValue idb_delete_store_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 2) return JS_FALSE;
    std::string name  = js_to_string(ctx, argv[0]);
    std::string store = js_to_string(ctx, argv[1]);
    IdbDatabase* d = idb_db(st, name, true);
    if(!d || !idb_store_exists(d->db, store)) return JS_FALSE;

    const char* sqls[] = {
        "DELETE FROM records WHERE store=?1",
        "DELETE FROM indexes WHERE store=?1",
        "DELETE FROM stores WHERE name=?1",
    };
    for(const char* sql : sqls)
    {
        sqlite3_stmt* stmt = nullptr;
        if(sqlite3_prepare_v2(d->db, sql, -1, &stmt, nullptr) != SQLITE_OK) return JS_FALSE;
        sqlite3_bind_text(stmt, 1, store.c_str(), -1, SQLITE_TRANSIENT);
        int rc = sqlite3_step(stmt);
        sqlite3_finalize(stmt);
        if(rc != SQLITE_DONE) return JS_FALSE;
    }
    return JS_TRUE;
}

static JSValue idb_store_names_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 1) return JS_NewString(ctx, "[]");
    std::string name = js_to_string(ctx, argv[0]);
    IdbDatabase* d = idb_db(st, name, true);
    if(!d) return JS_NewString(ctx, "[]");

    std::vector<std::string> out;
    sqlite3_stmt* stmt = nullptr;
    if(sqlite3_prepare_v2(d->db, "SELECT name FROM stores ORDER BY name", -1, &stmt, nullptr) == SQLITE_OK)
    {
        while(sqlite3_step(stmt) == SQLITE_ROW)
        {
            const char* s = (const char*) sqlite3_column_text(stmt, 0);
            out.push_back(json_quote(s ? s : ""));
        }
        sqlite3_finalize(stmt);
    }
    return JS_NewString(ctx, json_array_of(out).c_str());
}

static bool idb_store_meta(sqlite3* db, const std::string& store, std::string* key_path, bool* auto_inc)
{
    sqlite3_stmt* stmt = nullptr;
    if(sqlite3_prepare_v2(db, "SELECT key_path,auto_increment FROM stores WHERE name=?1", -1, &stmt, nullptr) !=
        SQLITE_OK)
        return false;
    sqlite3_bind_text(stmt, 1, store.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = false;
    if(sqlite3_step(stmt) == SQLITE_ROW)
    {
        const char* k = (const char*) sqlite3_column_text(stmt, 0);
        if(key_path) *key_path = k ? k : "";
        if(auto_inc) *auto_inc = sqlite3_column_int(stmt, 1) != 0;
        ok = true;
    }
    sqlite3_finalize(stmt);
    return ok;
}

static JSValue idb_store_meta_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 2) return JS_NULL;
    std::string name  = js_to_string(ctx, argv[0]);
    std::string store = js_to_string(ctx, argv[1]);
    IdbDatabase* d = idb_db(st, name, true);
    if(!d) return JS_NULL;

    std::string key_path;
    bool        auto_inc = false;
    if(!idb_store_meta(d->db, store, &key_path, &auto_inc)) return JS_NULL;

    std::string out = "{\"keyPath\":" + json_quote(key_path) + ",\"autoIncrement\":" +
                      (auto_inc ? "true" : "false") + "}";
    return JS_NewString(ctx, out.c_str());
}

static JSValue idb_create_index_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 4) return JS_FALSE;
    std::string name  = js_to_string(ctx, argv[0]);
    std::string store = js_to_string(ctx, argv[1]);
    std::string index = js_to_string(ctx, argv[2]);
    std::string key_path = js_to_string(ctx, argv[3]);
    int         unique   = argc > 4 ? js_to_int(ctx, argv[4], 0) : 0;

    IdbDatabase* d = idb_db(st, name, true);
    if(!d || !idb_store_exists(d->db, store)) return JS_FALSE;

    sqlite3_stmt* stmt = nullptr;
    if(sqlite3_prepare_v2(d->db,
                          "INSERT INTO indexes(store,name,key_path,uniqueness) VALUES(?1,?2,?3,?4)", -1, &stmt,
                          nullptr) != SQLITE_OK)
        return JS_FALSE;
    sqlite3_bind_text(stmt, 1, store.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, index.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, key_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 4, unique ? 1 : 0);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? JS_TRUE : JS_FALSE;
}

static JSValue idb_delete_index_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 3) return JS_FALSE;
    std::string name  = js_to_string(ctx, argv[0]);
    std::string store = js_to_string(ctx, argv[1]);
    std::string index = js_to_string(ctx, argv[2]);
    IdbDatabase* d = idb_db(st, name, true);
    if(!d) return JS_FALSE;
    sqlite3_stmt* stmt = nullptr;
    if(sqlite3_prepare_v2(d->db, "DELETE FROM indexes WHERE store=?1 AND name=?2", -1, &stmt, nullptr) != SQLITE_OK)
        return JS_FALSE;
    sqlite3_bind_text(stmt, 1, store.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, index.c_str(), -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? JS_TRUE : JS_FALSE;
}

static JSValue idb_index_names_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 2) return JS_NewString(ctx, "[]");
    std::string name  = js_to_string(ctx, argv[0]);
    std::string store = js_to_string(ctx, argv[1]);
    IdbDatabase* d = idb_db(st, name, true);
    if(!d) return JS_NewString(ctx, "[]");

    std::vector<std::string> out;
    sqlite3_stmt* stmt = nullptr;
    if(sqlite3_prepare_v2(d->db, "SELECT name FROM indexes WHERE store=?1 ORDER BY name", -1, &stmt, nullptr) ==
        SQLITE_OK)
    {
        sqlite3_bind_text(stmt, 1, store.c_str(), -1, SQLITE_TRANSIENT);
        while(sqlite3_step(stmt) == SQLITE_ROW)
        {
            const char* s = (const char*) sqlite3_column_text(stmt, 0);
            out.push_back(json_quote(s ? s : ""));
        }
        sqlite3_finalize(stmt);
    }
    return JS_NewString(ctx, json_array_of(out).c_str());
}

static JSValue idb_index_meta_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 3) return JS_NULL;
    std::string name  = js_to_string(ctx, argv[0]);
    std::string store = js_to_string(ctx, argv[1]);
    std::string index = js_to_string(ctx, argv[2]);
    IdbDatabase* d = idb_db(st, name, true);
    if(!d) return JS_NULL;

    sqlite3_stmt* stmt = nullptr;
    if(sqlite3_prepare_v2(d->db, "SELECT key_path,uniqueness FROM indexes WHERE store=?1 AND name=?2", -1, &stmt,
                          nullptr) != SQLITE_OK)
        return JS_NULL;
    sqlite3_bind_text(stmt, 1, store.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, index.c_str(), -1, SQLITE_TRANSIENT);
    JSValue out = JS_NULL;
    if(sqlite3_step(stmt) == SQLITE_ROW)
    {
        const char* k = (const char*) sqlite3_column_text(stmt, 0);
        bool        u = sqlite3_column_int(stmt, 1) != 0;
        std::string s = "{\"keyPath\":" + json_quote(k ? k : "") + ",\"unique\":" + (u ? "true" : "false") +
                        ",\"multiEntry\":false}";
        out = JS_NewString(ctx, s.c_str());
    }
    sqlite3_finalize(stmt);
    return out;
}

static JSValue idb_put_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 4) return JS_NULL;
    std::string name  = js_to_string(ctx, argv[0]);
    std::string store = js_to_string(ctx, argv[1]);
    std::string key   = js_to_string(ctx, argv[2]);
    std::string value = js_to_string(ctx, argv[3]);
    int         add   = argc > 4 ? js_to_int(ctx, argv[4], 0) : 0;

    IdbDatabase* d = idb_db(st, name, true);
    if(!d || !idb_store_exists(d->db, store)) return JS_NULL;

    std::string key_path;
    bool        auto_inc = false;
    if(!idb_store_meta(d->db, store, &key_path, &auto_inc)) return JS_NULL;

    if(key.empty() && auto_inc)
    {
        sqlite3_stmt* stmt = nullptr;
        if(sqlite3_prepare_v2(d->db, "SELECT next_id FROM stores WHERE name=?1", -1, &stmt, nullptr) != SQLITE_OK)
            return JS_NULL;
        sqlite3_bind_text(stmt, 1, store.c_str(), -1, SQLITE_TRANSIENT);
        long long next = 1;
        if(sqlite3_step(stmt) == SQLITE_ROW) next = sqlite3_column_int64(stmt, 0);
        sqlite3_finalize(stmt);

        char buf[64];
        std::snprintf(buf, sizeof buf, "n:%020lld", next);
        key = buf;

        if(sqlite3_prepare_v2(d->db, "UPDATE stores SET next_id=next_id+1 WHERE name=?1", -1, &stmt, nullptr) ==
            SQLITE_OK)
        {
            sqlite3_bind_text(stmt, 1, store.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_step(stmt);
            sqlite3_finalize(stmt);
        }
    }
    if(key.empty()) return JS_NULL;

    sqlite3_stmt* stmt = nullptr;
    const char* sql = add ? "INSERT INTO records(store,key,sort,value) VALUES(?1,?2,?2,?3)"
                          : "INSERT OR REPLACE INTO records(store,key,sort,value) VALUES(?1,?2,?2,?3)";
    if(sqlite3_prepare_v2(d->db, sql, -1, &stmt, nullptr) != SQLITE_OK) return JS_NULL;
    sqlite3_bind_text(stmt, 1, store.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, key.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, value.c_str(), -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if(rc != SQLITE_DONE) return JS_NULL;
    return JS_NewString(ctx, key.c_str());
}

static JSValue idb_get_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 3) return JS_NULL;
    std::string name  = js_to_string(ctx, argv[0]);
    std::string store = js_to_string(ctx, argv[1]);
    std::string key   = js_to_string(ctx, argv[2]);
    IdbDatabase* d = idb_db(st, name, true);
    if(!d) return JS_NULL;

    sqlite3_stmt* stmt = nullptr;
    if(sqlite3_prepare_v2(d->db, "SELECT value FROM records WHERE store=?1 AND key=?2", -1, &stmt, nullptr) !=
        SQLITE_OK)
        return JS_NULL;
    sqlite3_bind_text(stmt, 1, store.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, key.c_str(), -1, SQLITE_TRANSIENT);
    JSValue out = JS_NULL;
    if(sqlite3_step(stmt) == SQLITE_ROW)
    {
        const char* v = (const char*) sqlite3_column_text(stmt, 0);
        out = JS_NewString(ctx, v ? v : "null");
    }
    sqlite3_finalize(stmt);
    return out;
}

static JSValue idb_get_all_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 2) return JS_NewString(ctx, "[]");
    std::string name  = js_to_string(ctx, argv[0]);
    std::string store = js_to_string(ctx, argv[1]);
    int         limit = argc > 2 ? js_to_int(ctx, argv[2], -1) : -1;
    IdbDatabase* d = idb_db(st, name, true);
    if(!d) return JS_NewString(ctx, "[]");

    std::vector<std::string> out;
    sqlite3_stmt* stmt = nullptr;
    if(sqlite3_prepare_v2(d->db, "SELECT value FROM records WHERE store=?1 ORDER BY sort LIMIT ?2", -1, &stmt,
                          nullptr) == SQLITE_OK)
    {
        sqlite3_bind_text(stmt, 1, store.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 2, limit);
        while(sqlite3_step(stmt) == SQLITE_ROW)
        {
            const char* v = (const char*) sqlite3_column_text(stmt, 0);
            out.push_back(v ? v : "null");
        }
        sqlite3_finalize(stmt);
    }
    return JS_NewString(ctx, json_array_of(out).c_str());
}

static JSValue idb_keys_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 2) return JS_NewString(ctx, "[]");
    std::string name  = js_to_string(ctx, argv[0]);
    std::string store = js_to_string(ctx, argv[1]);
    int         limit = argc > 2 ? js_to_int(ctx, argv[2], -1) : -1;
    IdbDatabase* d = idb_db(st, name, true);
    if(!d) return JS_NewString(ctx, "[]");

    std::vector<std::string> out;
    sqlite3_stmt* stmt = nullptr;
    if(sqlite3_prepare_v2(d->db, "SELECT key FROM records WHERE store=?1 ORDER BY sort LIMIT ?2", -1, &stmt,
                          nullptr) == SQLITE_OK)
    {
        sqlite3_bind_text(stmt, 1, store.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 2, limit);
        while(sqlite3_step(stmt) == SQLITE_ROW)
        {
            const char* s = (const char*) sqlite3_column_text(stmt, 0);
            out.push_back(json_quote(s ? s : ""));
        }
        sqlite3_finalize(stmt);
    }
    return JS_NewString(ctx, json_array_of(out).c_str());
}

static JSValue idb_delete_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 3) return JS_FALSE;
    std::string name  = js_to_string(ctx, argv[0]);
    std::string store = js_to_string(ctx, argv[1]);
    std::string key   = js_to_string(ctx, argv[2]);
    IdbDatabase* d = idb_db(st, name, true);
    if(!d) return JS_FALSE;

    sqlite3_stmt* stmt = nullptr;
    if(sqlite3_prepare_v2(d->db, "DELETE FROM records WHERE store=?1 AND key=?2", -1, &stmt, nullptr) != SQLITE_OK)
        return JS_FALSE;
    sqlite3_bind_text(stmt, 1, store.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, key.c_str(), -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? JS_TRUE : JS_FALSE;
}

static JSValue idb_clear_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 2) return JS_FALSE;
    std::string name  = js_to_string(ctx, argv[0]);
    std::string store = js_to_string(ctx, argv[1]);
    IdbDatabase* d = idb_db(st, name, true);
    if(!d) return JS_FALSE;

    sqlite3_stmt* stmt = nullptr;
    if(sqlite3_prepare_v2(d->db, "DELETE FROM records WHERE store=?1", -1, &stmt, nullptr) != SQLITE_OK)
        return JS_FALSE;
    sqlite3_bind_text(stmt, 1, store.c_str(), -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? JS_TRUE : JS_FALSE;
}

static JSValue idb_count_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 2) return JS_NewInt32(ctx, 0);
    std::string name  = js_to_string(ctx, argv[0]);
    std::string store = js_to_string(ctx, argv[1]);
    IdbDatabase* d = idb_db(st, name, true);
    if(!d) return JS_NewInt32(ctx, 0);

    sqlite3_stmt* stmt = nullptr;
    int           n    = 0;
    if(sqlite3_prepare_v2(d->db, "SELECT COUNT(*) FROM records WHERE store=?1", -1, &stmt, nullptr) == SQLITE_OK)
    {
        sqlite3_bind_text(stmt, 1, store.c_str(), -1, SQLITE_TRANSIENT);
        if(sqlite3_step(stmt) == SQLITE_ROW) n = sqlite3_column_int(stmt, 0);
        sqlite3_finalize(stmt);
    }
    return JS_NewInt32(ctx, n);
}

/* ---------------------------------------------------------------- Worker */

// Blob URL : Blob content exists in the main JS context, and the Worker thread is read through the inside of this process.
// , delete.
// Blob URL：Blob 内容存在主 JS 上下文，Worker 线程通过这张进程内表读取。
// 键是 blob:webglance/<序号>，revoke 时删除。
static std::mutex g_blob_mutex;
static std::unordered_map<std::string, std::pair<std::string, std::string>> g_blobs;
static std::atomic<unsigned long long> g_blob_seq{1};

static JSValue blob_create_url_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_NULL;
    std::string text = js_to_string(ctx, argv[0]);
    std::string type = argc > 1 ? js_to_string(ctx, argv[1]) : "";
    unsigned long long id = g_blob_seq.fetch_add(1);
    std::string url = "blob:webglance/" + std::to_string(id);
    {
        std::lock_guard<std::mutex> lock(g_blob_mutex);
        g_blobs[url] = std::make_pair(text, type);
    }
    return JS_NewString(ctx, url.c_str());
}

static JSValue blob_revoke_url_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc > 0)
    {
        std::string url = js_to_string(ctx, argv[0]);
        std::lock_guard<std::mutex> lock(g_blob_mutex);
        g_blobs.erase(url);
    }
    return JS_UNDEFINED;
}

static bool worker_has_scheme(const std::string& s)
{
    return s.compare(0, 7, "http://") == 0 || s.compare(0, 8, "https://") == 0 ||
           s.compare(0, 7, "file://") == 0 || s.compare(0, 5, "data:") == 0 ||
           s.compare(0, 5, "blob:") == 0;
}

static std::string worker_origin_of(const std::string& url)
{
    size_t p = url.find("://");
    if(p == std::string::npos) return "";
    size_t end = url.find_first_of("/?#", p + 3);
    if(end == std::string::npos) end = url.size();
    return url.substr(0, end);
}

static std::string worker_normalize_path(const std::string& in)
{
    std::string        path = in;
    for(char& c : path)
        if(c == '\\') c = '/';
    bool               absolute = !path.empty() && path[0] == '/';
    std::vector<std::string> segs;
    size_t             start = 0;
    while(start <= path.size())
    {
        size_t end = path.find('/', start);
        if(end == std::string::npos) end = path.size();
        std::string seg = path.substr(start, end - start);
        if(!seg.empty() && seg != ".")
        {
            if(seg == "..")
            {
                if(!segs.empty() && segs.back() != ".." && segs.back().find(':') == std::string::npos) segs.pop_back();
                else if(!absolute) segs.push_back(seg);
            }
            else
                segs.push_back(seg);
        }
        start = end + 1;
    }
    std::string out = absolute ? "/" : "";
    for(size_t i = 0; i < segs.size(); ++i)
    {
        if(i) out += "/";
        out += segs[i];
    }
    return out;
}

static std::string worker_resolve_url(const std::string& base, const std::string& spec)
{
    if(worker_has_scheme(spec)) return spec;
    std::string b = base.empty() ? "file://webglance" : base;
    if(b.find("://") != std::string::npos)
    {
        std::string origin = worker_origin_of(b);
        std::string scheme = origin.substr(0, origin.find("://"));
        if(spec.compare(0, 2, "//") == 0) return scheme + ":" + spec;
        if(!spec.empty() && (spec[0] == '/' || spec[0] == '\\')) return origin + worker_normalize_path(spec);
        size_t q = b.find_first_of("?#");
        std::string path = b.substr(origin.size(), q == std::string::npos ? std::string::npos : q - origin.size());
        size_t slash = path.find_last_of('/');
        std::string dir = slash == std::string::npos ? "/" : path.substr(0, slash + 1);
        return origin + worker_normalize_path(dir + spec);
    }
    std::filesystem::path bp(b);
    std::filesystem::path sp(spec);
    std::filesystem::path joined = sp.is_absolute() ? sp : (bp.parent_path() / sp);
    return joined.lexically_normal().generic_string();
}

static std::string worker_percent_decode(const std::string& in)
{
    std::string out;
    for(size_t i = 0; i < in.size(); ++i)
    {
        if(in[i] == '%' && i + 2 < in.size())
        {
            auto hex = [](char c) -> int {
                if(c >= '0' && c <= '9') return c - '0';
                if(c >= 'a' && c <= 'f') return c - 'a' + 10;
                if(c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            int a = hex(in[i + 1]), b = hex(in[i + 2]);
            if(a >= 0 && b >= 0)
            {
                out.push_back((char) ((a << 4) | b));
                i += 2;
                continue;
            }
        }
        out.push_back(in[i]);
    }
    return out;
}

static std::string worker_base64_decode(const std::string& in)
{
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int               vals[256];
    for(int& v : vals) v = -1;
    for(int i = 0; i < 64; ++i) vals[(unsigned char) tbl[i]] = i;
    std::string out;
    int         acc = 0, bits = 0;
    for(char c : in)
    {
        if(c == '=') break;
        int v = vals[(unsigned char) c];
        if(v < 0) continue;
        acc = (acc << 6) | v;
        bits += 6;
        if(bits >= 8)
        {
            bits -= 8;
            out.push_back((char) ((acc >> bits) & 0xFF));
        }
    }
    return out;
}

static bool worker_read_url(const std::string& url, std::string* out, std::string* err)
{
    if(url.compare(0, 5, "blob:") == 0)
    {
        std::lock_guard<std::mutex> lock(g_blob_mutex);
        auto it = g_blobs.find(url);
        if(it == g_blobs.end())
        {
            if(err) *err = "Blob URL 不存在或已 revoke";
            return false;
        }
        *out = it->second.first;
        return true;
    }
    if(url.compare(0, 5, "data:") == 0)
    {
        size_t comma = url.find(',');
        if(comma == std::string::npos)
        {
            if(err) *err = "非法 data: URL";
            return false;
        }
        std::string meta = url.substr(5, comma - 5);
        std::string body = url.substr(comma + 1);
        *out = meta.find(";base64") != std::string::npos ? worker_base64_decode(body) : worker_percent_decode(body);
        return true;
    }
    char* body     = nullptr;
    int   len      = 0;
    char  req_err[512] = {0};
    int   status   = 0;
    char* headers  = nullptr;
    int   rc       = -1;
    if(url.compare(0, 7, "http://") == 0 || url.compare(0, 8, "https://") == 0)
        rc = mini_ele_http_request(url.c_str(), "GET", nullptr, nullptr, 0, 15000, &body, &len, &status, &headers,
                                   nullptr, req_err, (int) sizeof req_err);
    else
        rc = mini_ele_file_request("", url.c_str(), &body, &len, &status, &headers, req_err, (int) sizeof req_err);
    if(headers) mini_ele_bytes_free(headers);
    if(rc != 0 || !body || (status < 200 || status >= 300))
    {
        if(body) mini_ele_bytes_free(body);
        if(err) *err = req_err[0] ? req_err : "脚本读取失败";
        return false;
    }
    out->assign(body, (size_t) len);
    mini_ele_bytes_free(body);
    return true;
}

struct Worker
{
    int                       id = -1;
    std::thread               thread;
    std::mutex                mutex;
    std::condition_variable   cv;
    std::deque<std::string>   in;
    std::deque<std::string>   out;
    bool                      stop = false;
    bool                      ready = false;
    bool                      failed = false;
    bool                      module = false;
    std::string               base_url;

    JSRuntime* rt = nullptr;
    JSContext* ctx = nullptr;
    std::map<std::string, JSModuleDef*> modules;
};

static Worker* worker_of(JSContext* ctx)
{
    return (Worker*) JS_GetContextOpaque(ctx);
}

static void worker_enqueue(Worker* w, const std::string& message)
{
    std::lock_guard<std::mutex> lock(w->mutex);
    w->out.push_back(message);
}

// Worker message structured cloning: browser postmessage walk structured cloning, ArrayBuffer / TypedArray
// Right across the bridge. Only JSON.stringify, ArrayBuffer used to be the whole package received by Worker
// Enter RaycasterWorker of all empty objects (electroShock) so no message is returned and the page is stopped
// "Initializing workers."QuickJS Sequenced object support with belt TypedArray / ArrayBuffer /
// Date / RegExp / Map / Set, which can be used directly as structured cloning; serialization failed (e.g. with DOM quoted
// Object) returns JSON text mode. Message First byte tag encoding: 1=Sequenced binary, 0= JSON text.
// Worker 消息的结构化克隆：浏览器 postMessage 走结构化克隆，ArrayBuffer / TypedArray
// 原样过桥。过去这里只做 JSON.stringify，ArrayBuffer 直接变成 {}，Worker 收到的整包
// 输入全是空对象（electroShock 的 RaycasterWorker 因此一条消息都不回、页面停在
// “Initializing workers.”）。QuickJS 自带的对象序列化支持 TypedArray / ArrayBuffer /
// Date / RegExp / Map / Set，可以直接拿来当结构化克隆；序列化失败（例如带 DOM 引用的
// 对象）再退回 JSON 文本模式。消息首字节标记编码方式：1=序列化二进制，0=JSON 文本。
static std::string worker_encode(JSContext* ctx, JSValueConst v)
{
    std::string out;
    size_t  len  = 0;
    uint8_t* blob = JS_WriteObject(ctx, &len, v, JS_WRITE_OBJ_REFERENCE);
    if(blob)
    {
        out.push_back('\x01');
        out.append((const char*) blob, len);
        js_free(ctx, blob);
        return out;
    }
    JS_FreeValue(ctx, JS_GetException(ctx));

    std::string text = "null";
    JSValue     json = JS_JSONStringify(ctx, v, JS_UNDEFINED, JS_UNDEFINED);
    if(JS_IsException(json))
        JS_FreeValue(ctx, JS_GetException(ctx));
    else
    {
        const char* s = JS_ToCString(ctx, json);
        if(s) { text = s; JS_FreeCString(ctx, s); }
        JS_FreeValue(ctx, json);
    }
    out.push_back('\x00');
    out += text;
    return out;
}

static JSValue worker_decode(JSContext* ctx, const std::string& payload)
{
    if(payload.empty()) return JS_NULL;
    if(payload[0] == '\x01')
    {
        JSValue v = JS_ReadObject(ctx, (const uint8_t*) payload.data() + 1, payload.size() - 1,
                                  JS_READ_OBJ_REFERENCE);
        if(!JS_IsException(v)) return v;
        JS_FreeValue(ctx, JS_GetException(ctx));
        return JS_NULL;
    }
    JSValue v = JS_ParseJSON(ctx, payload.c_str() + 1, payload.size() - 1, "<worker-message>");
    if(!JS_IsException(v)) return v;
    JS_FreeValue(ctx, JS_GetException(ctx));
    return JS_NULL;
}

static JSValue worker_post_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    Worker* w = worker_of(ctx);
    if(!w || argc < 1) return JS_UNDEFINED;
    std::string msg = worker_encode(ctx, argv[0]);
    if(std::getenv("WEBGLANCE_DEBUG_WK"))
    {
        static int s_wkpost = 0;
        if(s_wkpost++ < 40)
            std::fprintf(stderr, "[wk-post] worker=%d mode=%d size=%zu\n", w->id,
                         msg.empty() ? -1 : (int) msg[0], msg.size());
    }
    worker_enqueue(w, msg);
    return JS_UNDEFINED;
}

// Console.log from Worker has also received postmessage in the past, which will use the log as a message sent to the home page.
// Open a single scripter for realization.
// Worker 里的 console.log 过去也接到 postMessage，会把日志当成一条 message 派发给主页。
// 单独开一个只写 stderr 的实现。
static JSValue worker_console_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    std::fprintf(stderr, "[wk-log]");
    for(int i = 0; i < argc; ++i)
    {
        const char* s = JS_ToCString(ctx, argv[i]);
        std::fprintf(stderr, " %s", s ? s : "?");
        if(s) JS_FreeCString(ctx, s);
    }
    std::fprintf(stderr, "\n");
    return JS_UNDEFINED;
}

static void worker_dispatch(Worker* w, const char* type, const char* message)
{
    if(!w || !w->ctx) return;
    JSContext* ctx    = w->ctx;
    JSValue    global = JS_GetGlobalObject(ctx);
    JSValue    fn     = JS_GetPropertyStr(ctx, global, "__miniWorkerDispatch");
    JSValue    self   = JS_GetPropertyStr(ctx, global, "self");
    if(JS_IsFunction(ctx, fn))
    {
        JSValue event = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, event, "type", JS_NewString(ctx, type));
        JS_SetPropertyStr(ctx, event, "message", JS_NewString(ctx, message ? message : ""));
        JSValue args[2] = {JS_NewString(ctx, type), event};
        JSValue r = JS_Call(ctx, fn, self, 2, args);
        JS_FreeValue(ctx, args[0]);
        JS_FreeValue(ctx, event);
        if(JS_IsException(r)) JS_FreeValue(ctx, JS_GetException(ctx));
        JS_FreeValue(ctx, r);
    }
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, self);
    JS_FreeValue(ctx, global);
}

static void worker_error(Worker* w, const char* message)
{
    std::string body;
    if(w && w->ctx)
    {
        JSValue o = JS_NewObject(w->ctx);
        JS_SetPropertyStr(w->ctx, o, "__workerError", JS_NewString(w->ctx, message ? message : "worker error"));
        body = worker_encode(w->ctx, o);
        JS_FreeValue(w->ctx, o);
    }
    else
    {
        std::string msg = "{\"__workerError\":";
        msg += json_quote(message ? message : "worker error");
        msg += "}";
        body.push_back('\x00');
        body += msg;
    }
    worker_enqueue(w, body);
    if(std::getenv("WEBGLANCE_DEBUG_WK"))
        std::fprintf(stderr, "[wk-err] worker=%d %s\n", w ? w->id : -1, message ? message : "worker error");
    worker_dispatch(w, "error", message ? message : "worker error");
}

static char* worker_module_normalize(JSContext* ctx, const char* base_name, const char* module_name, void* opaque)
{
    Worker*     w    = (Worker*) opaque;
    std::string base = base_name && *base_name ? base_name : (w ? w->base_url : "");
    std::string abs  = worker_resolve_url(base, module_name ? module_name : "");
    char*       out  = (char*) js_malloc(ctx, abs.size() + 1);
    if(!out) return nullptr;
    std::memcpy(out, abs.c_str(), abs.size() + 1);
    return out;
}

static void worker_dynamic_import(JSContext* ctx, const char* base_name, const char* module_name,
                                  JSValue token, JSValueConst attributes, void* opaque)
{
    (void) opaque;
    JSValue promise = JS_LoadModule(ctx, base_name && *base_name ? base_name : "<worker>",
                                    module_name ? module_name : "", attributes);
    JSValue exception = JS_UNDEFINED;
    if(JS_IsException(promise)) exception = JS_GetException(ctx);
    JS_FinishDynamicImport(ctx, token, promise, exception);
}

static JSModuleDef* worker_module_load(JSContext* ctx, const char* module_name, void* opaque)
{
    Worker*     w = (Worker*) opaque;
    std::string name = module_name ? module_name : "";
    if(w)
    {
        auto it = w->modules.find(name);
        if(it != w->modules.end()) return it->second;
    }
    std::string code, err;
    if(!worker_read_url(name, &code, &err))
    {
        JS_ThrowReferenceError(ctx, "Worker 模块读取失败（%s）：%s", name.c_str(), err.c_str());
        return nullptr;
    }
    if(code.empty())
    {
        JS_ThrowReferenceError(ctx, "Worker 模块是空文件（%s）", name.c_str());
        return nullptr;
    }
    JSValue val = JS_Eval(ctx, code.c_str(), code.size(), name.c_str(), JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if(JS_IsException(val))
    {
        JSValue e = JS_GetException(ctx);
        std::fprintf(stderr, "[worker] 模块编译失败（%s）：%s\n", name.c_str(), js_to_string(ctx, e).c_str());
        JS_FreeValue(ctx, e);
        return nullptr;
    }
    JSModuleDef* m = (JSModuleDef*) JS_VALUE_GET_PTR(val);
    JS_FreeValue(ctx, val);
    if(w) w->modules[name] = m;
    return m;
}

static void worker_drain_jobs(Worker* w)
{
    if(!w || !w->rt) return;
    int guard = 0;
    while(guard++ < 1000)
    {
        JSContext* ctx = nullptr;
        int        r   = JS_ExecutePendingJob(w->rt, &ctx);
        if(r == 0) break;
        if(r < 0)
        {
            if(ctx) JS_FreeValue(ctx, JS_GetException(ctx));
            break;
        }
    }
}

static JSValue worker_import_scripts_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    Worker* w = worker_of(ctx);
    if(!w) return JS_ThrowTypeError(ctx, "importScripts 只能在 Worker 内调用");
    for(int i = 0; i < argc; ++i)
    {
        std::string spec = js_to_string(ctx, argv[i]);
        std::string url  = worker_resolve_url(w->base_url, spec);
        std::string code, err;
        if(!worker_read_url(url, &code, &err))
        {
            return JS_ThrowReferenceError(ctx, "importScripts 读取失败（%s）：%s", url.c_str(), err.c_str());
        }
        JSValue r = JS_Eval(ctx, code.c_str(), code.size(), url.c_str(), JS_EVAL_TYPE_GLOBAL);
        if(JS_IsException(r)) return JS_EXCEPTION;
        JS_FreeValue(ctx, r);
    }
    return JS_UNDEFINED;
}

static JSValue worker_close_c(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    Worker* w = worker_of(ctx);
    if(w)
    {
        std::lock_guard<std::mutex> lock(w->mutex);
        w->stop = true;
        w->cv.notify_all();
    }
    return JS_UNDEFINED;
}

static void worker_main(Worker* w, std::string code)
{
    w->rt  = JS_NewRuntime();
    w->ctx = JS_NewContext(w->rt);
    if(!w->rt || !w->ctx)
    {
        worker_error(w, "JSRuntime 创建失败");
        std::lock_guard<std::mutex> lock(w->mutex);
        w->ready  = true;
        w->failed = true;
        w->cv.notify_all();
        return;
    }
    JS_SetContextOpaque(w->ctx, w);
    JS_SetModuleLoaderFunc(w->rt, worker_module_normalize, worker_module_load, w);
    JS_SetDynamicImportFunc(w->rt, worker_dynamic_import, w);

    JSValue global = JS_GetGlobalObject(w->ctx);
    JSValue post   = JS_NewCFunction(w->ctx, worker_post_c, "postMessage", 1);
    JS_SetPropertyStr(w->ctx, global, "postMessage", JS_DupValue(w->ctx, post));
    JS_SetPropertyStr(w->ctx, global, "importScripts",
                      JS_NewCFunction(w->ctx, worker_import_scripts_c, "importScripts", 1));
    JS_SetPropertyStr(w->ctx, global, "close", JS_NewCFunction(w->ctx, worker_close_c, "close", 0));

    // Self must be the global object itself: the real worker's self = = global This.
    // A large number of UMD bags (cannon.js, etc.) go `f = self; f.CANNON = factory()` this branch,
    // Once upon a time, self was an independent, ordinary object, CANNON hung on to that object and was never seen at all.
    // (WorkerImport.js in THREE yes, CANNON no, PhysicsWorker / RaycasterWorker all hung).
    // self 必须就是全局对象本身：真实 Worker 里 self === globalThis，
    // 大量 UMD 包（cannon.js 等）走 `f = self; f.CANNON = factory()` 这条分支，
    // 以前 self 是个独立普通对象，CANNON 就挂到了那个对象上，全局永远看不见
    // （WorkerImport.js 里 THREE 有、CANNON 没，PhysicsWorker/RaycasterWorker 全挂）。
    JS_SetPropertyStr(w->ctx, global, "self", JS_DupValue(w->ctx, global));
    JS_SetPropertyStr(w->ctx, global, "onmessage", JS_NULL);
    JS_FreeValue(w->ctx, post);

    // Very small console, avoid working scripts because console does not define direct error.
    // 极小的 console，避免 worker 脚本因为 console 未定义直接抛错。
    JSValue console = JS_NewObject(w->ctx);
    JS_SetPropertyStr(w->ctx, console, "log", JS_NewCFunction(w->ctx, worker_console_c, "log", 1));
    JS_SetPropertyStr(w->ctx, console, "error", JS_NewCFunction(w->ctx, worker_console_c, "error", 1));
    JS_SetPropertyStr(w->ctx, console, "warn", JS_NewCFunction(w->ctx, worker_console_c, "warn", 1));
    JS_SetPropertyStr(w->ctx, global, "console", console);

    // Worker also often reads navigator, giving a minimum shell.
    // worker 里也常常读 navigator（cannon/three 的兼容分支），给个最小壳。
    JSValue nav = JS_NewObject(w->ctx);
    JS_SetPropertyStr(w->ctx, nav, "userAgent",
                      JS_NewString(w->ctx, "Mozilla/5.0 (Windows NT 10.0; Win64; x64) webglance"));
    JS_SetPropertyStr(w->ctx, nav, "platform", JS_NewString(w->ctx, "Win32"));
    JS_SetPropertyStr(w->ctx, nav, "language", JS_NewString(w->ctx, "zh-CN"));
    JS_SetPropertyStr(w->ctx, nav, "hardwareConcurrency", JS_NewInt32(w->ctx, 8));
    JS_SetPropertyStr(w->ctx, nav, "onLine", JS_TRUE);
    JS_SetPropertyStr(w->ctx, global, "navigator", nav);

    static const char* kBootstrap =
        "var __miniWorkerListeners = { message: [], error: [], messageerror: [] };\n"
        "function addEventListener(type, fn) { var l = __miniWorkerListeners[type]; if (l && typeof fn === 'function' && l.indexOf(fn) < 0) l.push(fn); }\n"
        "function removeEventListener(type, fn) { var l = __miniWorkerListeners[type]; if (!l) return; var i = l.indexOf(fn); if (i >= 0) l.splice(i, 1); }\n"
        "function __miniWorkerDispatch(type, ev) { var l = (__miniWorkerListeners[type] || []).slice(); for (var i = 0; i < l.length; i++) l[i].call(self, ev); }\n"
        "self.addEventListener = addEventListener; self.removeEventListener = removeEventListener;\n";
    JSValue boot = JS_Eval(w->ctx, kBootstrap, std::strlen(kBootstrap), "<worker-bootstrap>", JS_EVAL_TYPE_GLOBAL);
    if(JS_IsException(boot))
    {
        JSValue e = JS_GetException(w->ctx);
        worker_error(w, js_to_string(w->ctx, e).c_str());
        JS_FreeValue(w->ctx, e);
    }
    JS_FreeValue(w->ctx, boot);
    JS_FreeValue(w->ctx, global);

    JSValue r = JS_Eval(w->ctx, code.c_str(), code.size(), w->base_url.c_str(),
                        w->module ? JS_EVAL_TYPE_MODULE : JS_EVAL_TYPE_GLOBAL);
    if(JS_IsException(r))
    {
        JSValue e = JS_GetException(w->ctx);
        std::string msg = js_to_string(w->ctx, e);
        worker_error(w, msg.c_str());
        JS_FreeValue(w->ctx, e);
        w->failed = true;
    }
    JS_FreeValue(w->ctx, r);
    worker_drain_jobs(w);

    {
        std::lock_guard<std::mutex> lock(w->mutex);
        w->ready = true;
        w->cv.notify_all();
    }

    while(true)
    {
        std::string message;
        {
            std::unique_lock<std::mutex> lock(w->mutex);
            w->cv.wait(lock, [&] { return w->stop || !w->in.empty(); });
            if(w->stop) break;
            message = std::move(w->in.front());
            w->in.pop_front();
        }

        JSContext* ctx = w->ctx;
        JSValue    parsed = worker_decode(ctx, message);
        if(JS_IsNull(parsed) && message.size() > 1 && message[0] == '\x00')
        {
            worker_error(w, "worker 收到的消息不是合法 JSON");
            continue;
        }

        JSValue event = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, event, "data", parsed);
        JS_SetPropertyStr(ctx, event, "type", JS_NewString(ctx, "message"));

        JSValue global = JS_GetGlobalObject(ctx);
        JSValue self   = JS_GetPropertyStr(ctx, global, "self");
        JSValue fn     = JS_GetPropertyStr(ctx, global, "onmessage");
        if(!JS_IsFunction(ctx, fn))
        {
            JS_FreeValue(ctx, fn);
            fn = JS_GetPropertyStr(ctx, self, "onmessage");
        }
        if(JS_IsFunction(ctx, fn))
        {
            JSValue r = JS_Call(ctx, fn, self, 1, &event);
            if(JS_IsException(r))
            {
                JSValue e = JS_GetException(ctx);
                std::string msg = js_to_string(ctx, e);
                worker_error(w, msg.c_str());
                JS_FreeValue(ctx, e);
            }
            JS_FreeValue(ctx, r);
        }
        JSValue dispatch = JS_GetPropertyStr(ctx, global, "__miniWorkerDispatch");
        if(JS_IsFunction(ctx, dispatch))
        {
            JSValue args[2] = {JS_NewString(ctx, "message"), event};
            JSValue r = JS_Call(ctx, dispatch, self, 2, args);
            JS_FreeValue(ctx, args[0]);
            if(JS_IsException(r))
            {
                JSValue e = JS_GetException(ctx);
                std::string msg = js_to_string(ctx, e);
                worker_error(w, msg.c_str());
                JS_FreeValue(ctx, e);
            }
            JS_FreeValue(ctx, r);
        }
        JS_FreeValue(ctx, dispatch);
        JS_FreeValue(ctx, fn);
        JS_FreeValue(ctx, self);
        JS_FreeValue(ctx, global);
        JS_FreeValue(ctx, event);
        worker_drain_jobs(w);
    }

    if(w->ctx)
    {
        JS_FreeContext(w->ctx);
        w->ctx = nullptr;
    }
    if(w->rt)
    {
        JS_FreeRuntime(w->rt);
        w->rt = nullptr;
    }
}

static Worker* worker_find(WebApiImpl* st, int id)
{
    for(auto& w : st->workers)
        if(w && w->id == id) return w.get();
    return nullptr;
}

static JSValue worker_create_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 1) return JS_NewInt32(ctx, -1);
    std::string spec   = js_to_string(ctx, argv[0]);
    bool        module = argc > 1 && js_to_int(ctx, argv[1], 0) != 0;
    std::string base   = st->origin.empty() ? "file://webglance" : st->origin;
    std::string url    = worker_resolve_url(base, spec);

    std::string code, err;
    if(!worker_read_url(url, &code, &err))
        return JS_ThrowTypeError(ctx, "Worker 脚本读取失败（%s）：%s", url.c_str(), err.c_str());

    std::unique_ptr<Worker> w(new Worker());
    w->id       = (int) st->workers.size();
    w->base_url = url;
    w->module   = module;
    Worker* raw = w.get();
    st->workers.push_back(std::move(w));
    try
    {
        raw->thread = std::thread(worker_main, raw, code);
    }
    catch(...)
    {
        worker_error(raw, "Worker 线程创建失败");
        return JS_NewInt32(ctx, -1);
    }

    {
        std::unique_lock<std::mutex> lock(raw->mutex);
        raw->cv.wait(lock, [&] { return raw->ready; });
    }
    return JS_NewInt32(ctx, raw->id);
}

static JSValue worker_post_message_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 2) return JS_UNDEFINED;
    int id = js_to_int(ctx, argv[0], -1);
    Worker* w = worker_find(st, id);
    if(!w) return JS_UNDEFINED;
    std::string msg = worker_encode(ctx, argv[1]);
    if(std::getenv("WEBGLANCE_DEBUG_WK"))
    {
        static int s_wkin = 0;
        if(s_wkin++ < 40)
            std::fprintf(stderr, "[wk-in] worker=%d mode=%d size=%zu\n", id,
                         msg.empty() ? -1 : (int) msg[0], msg.size());
    }
    {
        std::lock_guard<std::mutex> lock(w->mutex);
        if(w->stop) return JS_UNDEFINED;
        w->in.push_back(msg);
    }
    w->cv.notify_one();
    return JS_UNDEFINED;
}

// Returns undefined (not nuld) when there is no pending message because nuld is itself a legitimate source.
// 没有待取消息时返回 undefined（不是 null），因为 null 本身是合法消息体。
static JSValue worker_poll_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 1) return JS_UNDEFINED;
    Worker* w = worker_find(st, js_to_int(ctx, argv[0], -1));
    if(!w) return JS_UNDEFINED;
    std::string msg;
    {
        std::lock_guard<std::mutex> lock(w->mutex);
        if(w->out.empty()) return JS_UNDEFINED;
        msg = std::move(w->out.front());
        w->out.pop_front();
    }
    if(std::getenv("WEBGLANCE_DEBUG_WK"))
        std::fprintf(stderr, "[wk-poll] id=%d mode=%d size=%zu\n", w->id,
                     msg.empty() ? -1 : (int) msg[0], msg.size());
    JSValue v = worker_decode(ctx, msg);
    if(std::getenv("WEBGLANCE_DEBUG_WK"))
    {
        std::string s = js_to_string(ctx, v);
        if(s.size() > 200) s.resize(200);
        std::fprintf(stderr, "[wk-poll] decoded=%s\n", s.c_str());
    }
    return v;
}

static JSValue worker_terminate_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || argc < 1) return JS_UNDEFINED;
    Worker* w = worker_find(st, js_to_int(ctx, argv[0], -1));
    if(!w) return JS_UNDEFINED;
    {
        std::lock_guard<std::mutex> lock(w->mutex);
        w->stop = true;
    }
    w->cv.notify_all();
    if(w->thread.joinable()) w->thread.join();
    return JS_UNDEFINED;
}

/* ---------------------------------------------------------------- WebAudio C 出口 */

static JSValue audio_init_c(JSContext*, JSValueConst, int, JSValueConst*)
{
    return wg_audio_init() ? JS_TRUE : JS_FALSE;
}

static JSValue audio_alloc_c(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_NewInt32(ctx, wg_audio_alloc_voice());
}

static JSValue audio_free_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc > 0) wg_audio_free_voice(js_to_int(ctx, argv[0], -1));
    return JS_UNDEFINED;
}

static JSValue audio_tone_start_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 3) return JS_FALSE;
    float f = (float) js_to_double(ctx, argv[1], 440.0);
    float g = (float) js_to_double(ctx, argv[2], 1.0);
    return wg_audio_tone_start(js_to_int(ctx, argv[0], -1), f, g) ? JS_TRUE : JS_FALSE;
}

static JSValue audio_tone_stop_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc > 0) wg_audio_tone_stop(js_to_int(ctx, argv[0], -1));
    return JS_UNDEFINED;
}

static JSValue audio_set_gain_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc >= 2) wg_audio_tone_set_gain(js_to_int(ctx, argv[0], -1), (float) js_to_double(ctx, argv[1], 1.0));
    return JS_UNDEFINED;
}

static JSValue audio_set_freq_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc >= 2) wg_audio_tone_set_freq(js_to_int(ctx, argv[0], -1), (float) js_to_double(ctx, argv[1], 440.0));
    return JS_UNDEFINED;
}

/* ---------------------------------------------------------------- 安装 */

} // namespace

static const char* kWebApiJs = R"WEBGLANCE(
(function () {
  const G = globalThis;

  function later(fn) {
    if (typeof queueMicrotask === 'function') queueMicrotask(fn);
    else setTimeout(fn, 0);
  }

  function fire(target, handler, event) {
    target.__lastEvent = event;
    try {
      if (typeof handler === 'function') handler.call(target, event);
    } catch (e) {
      if (typeof console !== 'undefined' && console.error) console.error('IDB 回调异常:', e);
    }
    const list = target.__listeners && target.__listeners[event.type];
    if (list) {
      for (const fn of list.slice()) {
        try { fn.call(target, event); }
        catch (e) { if (typeof console !== 'undefined' && console.error) console.error('IDB 监听器异常:', e); }
      }
    }
  }

  function addEventListener(type, fn) {
    if (!this.__listeners) this.__listeners = {};
    (this.__listeners[type] || (this.__listeners[type] = [])).push(fn);
  }

  function removeEventListener(type, fn) {
    const list = this.__listeners && this.__listeners[type];
    if (!list) return;
    const i = list.indexOf(fn);
    if (i >= 0) list.splice(i, 1);
  }

  function encodeKey(key) {
    if (key === undefined || key === null) return '';
    if (typeof key === 'number' && Number.isFinite(key)) {
      const sign = key < 0 ? '-' : '+';
      return 'n:' + sign + String(Math.abs(key)).padStart(20, '0');
    }
    if (key instanceof Date) return 'd:' + String(key.getTime());
    return 's:' + String(key);
  }

  function decodeKey(key) {
    if (typeof key !== 'string') return key;
    if (key.startsWith('n:')) return Number(key.slice(2));
    if (key.startsWith('d:')) return new Date(Number(key.slice(2)));
    if (key.startsWith('s:')) return key.slice(2);
    return key;
  }

  function keyValue(obj, path) {
    if (path === undefined || path === null || path === '') return undefined;
    const parts = String(path).split('.');
    let v = obj;
    for (const p of parts) {
      if (v === undefined || v === null) return undefined;
      v = v[p];
    }
    return v;
  }

  function idbError(name, message) {
    const e = new Error(message);
    e.name = name;
    return e;
  }

  class IDBRequest {
    constructor() {
      this.result = undefined;
      this.error = null;
      this.readyState = 'pending';
      this.onsuccess = null;
      this.onerror = null;
      this.__listeners = {};
    }
    addEventListener(t, f) { addEventListener.call(this, t, f); }
    removeEventListener(t, f) { removeEventListener.call(this, t, f); }
    _success(value) {
      this.result = value;
      this.error = null;
      this.readyState = 'done';
      fire(this, this.onsuccess, { type: 'success', target: this });
    }
    _error(error) {
      this.error = error instanceof Error ? error : new Error(String(error));
      this.readyState = 'done';
      fire(this, this.onerror, { type: 'error', target: this });
    }
  }

  class IDBOpenDBRequest extends IDBRequest {
    constructor() {
      super();
      this.onupgradeneeded = null;
      this.onblocked = null;
    }
  }

  function keyType(key) {
    if (typeof key === 'number') return 0;
    if (typeof key === 'string') return 1;
    if (key instanceof Date) return 2;
    return 3;
  }

  function compareKeys(a, b) {
    if (a === b) return 0;
    const ta = keyType(a), tb = keyType(b);
    if (ta !== tb) return ta < tb ? -1 : 1;
    if (ta === 0) return a < b ? -1 : (a > b ? 1 : 0);
    if (ta === 2) return compareKeys(a.getTime(), b.getTime());
    const sa = String(a), sb = String(b);
    return sa < sb ? -1 : (sa > sb ? 1 : 0);
  }

  class IDBKeyRange {
    constructor(lower, upper, lowerOpen, upperOpen) {
      this.lower = lower;
      this.upper = upper;
      this.lowerOpen = !!lowerOpen;
      this.upperOpen = !!upperOpen;
      this._hasLower = lower !== undefined && lower !== null;
      this._hasUpper = upper !== undefined && upper !== null;
    }
    static only(value) { return new IDBKeyRange(value, value, false, false); }
    static lowerBound(lower, open) { return new IDBKeyRange(lower, undefined, !!open, true); }
    static upperBound(upper, open) { return new IDBKeyRange(undefined, upper, true, !!open); }
    static bound(lower, upper, lowerOpen, upperOpen) { return new IDBKeyRange(lower, upper, !!lowerOpen, !!upperOpen); }
    includes(key) {
      if (this._hasLower) {
        const c = compareKeys(key, this.lower);
        if (c < 0 || (c === 0 && this.lowerOpen)) return false;
      }
      if (this._hasUpper) {
        const c = compareKeys(key, this.upper);
        if (c > 0 || (c === 0 && this.upperOpen)) return false;
      }
      return true;
    }
  }

  function matchQuery(query) {
    return function (key) {
      if (query === undefined || query === null) return true;
      if (query instanceof IDBKeyRange) return query.includes(key);
      return compareKeys(key, query) === 0;
    };
  }

  function queryLimit(query, count) {
    return typeof count === 'number' ? count : -1;
  }

  class IDBCursor {
    constructor(source, entries, direction, request) {
      this.source = source;
      this._entries = entries;
      this._dir = direction || 'next';
      this._pos = 0;
      this._done = false;
      this.request = request;
      this.key = undefined;
      this.primaryKey = undefined;
      this.value = undefined;
    }
    _step() {
      while (this._pos >= 0 && this._pos < this._entries.length) {
        const e = this._entries[this._pos];
        return e;
      }
      return null;
    }
    _skipUnique(fromPos) {
      if (this._dir !== 'nextunique' && this._dir !== 'prevunique') return;
      const d = this._dir === 'prevunique' ? -1 : 1;
      const key = this._entries[fromPos].key;
      let i = fromPos + d;
      while (i >= 0 && i < this._entries.length && compareKeys(this._entries[i].key, key) === 0) i += d;
      this._pos = i;
    }
    _emit() {
      if (this._done) return;
      const e = this._step();
      if (!e) {
        this._done = true;
        this.request._success(null);
        return;
      }
      this.key = e.key;
      this.primaryKey = e.primaryKey === undefined ? e.key : e.primaryKey;
      this.value = e.value;
      this.request._success(this);
    }
    _advance(n) {
      const d = this._dir === 'prev' || this._dir === 'prevunique' ? -1 : 1;
      this._pos += d * (n || 1);
      if (this._pos < 0 || this._pos >= this._entries.length) {
        this._done = true;
        this.request._success(null);
        return;
      }
      this._skipUnique(this._pos);
      this._emit();
    }
    continue(key) {
      if (this._done) return;
      const cur = this._entries[this._pos];
      if (key !== undefined) {
        const d = this._dir === 'prev' || this._dir === 'prevunique' ? -1 : 1;
        let i = this._pos + d;
        while (i >= 0 && i < this._entries.length) {
          const c = compareKeys(this._entries[i].key, key);
          if ((d > 0 && c > 0) || (d < 0 && c < 0)) break;
          i += d;
        }
        this._pos = i;
      } else {
        const prev = this._pos;
        this._pos += (this._dir === 'prev' || this._dir === 'prevunique') ? -1 : 1;
        if (this._dir === 'nextunique' || this._dir === 'prevunique') this._skipUnique(prev);
      }
      later(() => this._emit());
    }
    advance(n) {
      if (this._done) return;
      later(() => this._advance(n));
    }
    update(value) {
      const s = this.source && this.source.objectStore ? this.source.objectStore : this.source;
      return s.put(value, this.primaryKey);
    }
    delete() {
      const s = this.source && this.source.objectStore ? this.source.objectStore : this.source;
      return s.delete(this.primaryKey);
    }
  }

  class IDBIndex {
    constructor(store, name, keyPath, unique) {
      this.objectStore = store;
      this.name = name;
      this.keyPath = keyPath;
      this.unique = !!unique;
      this.multiEntry = false;
    }
    _raw() {
      const out = [];
      for (const e of this.objectStore._entries()) {
        const k = keyValue(e.value, this.keyPath);
        if (k !== undefined) out.push({ key: k, primaryKey: e.key, value: e.value });
      }
      return out;
    }
    _match(query) {
      let out = this._raw().filter((e) => matchQuery(query)(e.key));
      out.sort((a, b) => compareKeys(a.key, b.key) || compareKeys(a.primaryKey, b.primaryKey));
      if (this._uniqueRet && out.length > 1) {
        const seen = [];
        out = out.filter((e) => {
          if (seen.some((k) => compareKeys(k, e.key) === 0)) return false;
          seen.push(e.key);
          return true;
        });
      }
      return out;
    }
    get(key) {
      return this.objectStore._request(() => {
        const e = this._raw().filter((x) => compareKeys(x.key, key) === 0)[0];
        return e ? e.value : undefined;
      });
    }
    getAll(query, count) {
      return this.objectStore._request(() => {
        const limit = queryLimit(query, count);
        const out = this._match(query).map((e) => e.value);
        return limit >= 0 ? out.slice(0, limit) : out;
      });
    }
    getAllKeys(query, count) {
      return this.objectStore._request(() => {
        const limit = queryLimit(query, count);
        const out = this._match(query).map((e) => e.primaryKey);
        return limit >= 0 ? out.slice(0, limit) : out;
      });
    }
    count(query) { return this.objectStore._request(() => this._match(query).length); }
    openCursor(query, direction) {
      const store = this.objectStore;
      return store._cursorRequest(this._match(query), direction, this);
    }
  }

  class IDBObjectStore {
    constructor(db, name, transaction, keyPath, autoIncrement) {
      this.db = db;
      this.name = name;
      this.transaction = transaction || null;
      this.keyPath = keyPath || '';
      this.autoIncrement = !!autoIncrement;
      let names = [];
      try { names = JSON.parse(__miniIdbIndexNames(db.name, name)); } catch (e) {}
      this._indexNames = names.slice();
      const self = this;
      this.indexNames = {
        get length() { return self._indexNames.length; },
        contains: (n) => self._indexNames.indexOf(n) >= 0,
        item: (i) => self._indexNames[i] || null
      };
    }
    _begin() { if (this.transaction) this.transaction._begin(); }
    _end() { if (this.transaction) this.transaction._end(); }
    _request(fn) {
      const req = new IDBRequest();
      this._begin();
      later(() => {
        try {
          if (this.transaction && this.transaction._aborted) throw idbError('AbortError', '事务已中止');
          req._success(fn());
        }
        catch (e) { req._error(e); }
        finally { this._end(); }
      });
      return req;
    }
    _cursorRequest(entries, direction, source) {
      const req = new IDBRequest();
      this._begin();
      later(() => {
        try {
          if (!entries.length) { req._success(null); return; }
          const c = new IDBCursor(source || this, entries, direction || 'next', req);
          if (c._dir === 'prev' || c._dir === 'prevunique') c._pos = entries.length - 1;
          c._emit();
        } catch (e) { req._error(e); }
        finally { this._end(); }
      });
      return req;
    }
    _entries() {
      const keys = JSON.parse(__miniIdbKeys(this.db.name, this.name, -1)).map(decodeKey);
      const vals = JSON.parse(__miniIdbGetAll(this.db.name, this.name, -1));
      return keys.map((key, i) => ({ key: key, value: vals[i] }));
    }
    _indexes() {
      const out = [];
      for (const n of this._indexNames) {
        try {
          const s = __miniIdbIndexMeta(this.db.name, this.name, n);
          if (s) out.push(JSON.parse(s));
        } catch (e) {}
      }
      return out;
    }
    _checkUnique(key, value) {
      const entries = this._entries();
      for (const meta of this._indexes()) {
        if (!meta.unique) continue;
        const ik = keyValue(value, meta.keyPath);
        if (ik === undefined) continue;
        for (const e of entries) {
          if (compareKeys(e.key, key) === 0) continue;
          const other = keyValue(e.value, meta.keyPath);
          if (other !== undefined && compareKeys(other, ik) === 0)
            throw idbError('ConstraintError', '唯一索引冲突: ' + meta.keyPath);
        }
      }
    }
    _match(query, direction) {
      let out = this._entries().filter((e) => matchQuery(query)(e.key));
      out.sort((a, b) => compareKeys(a.key, b.key));
      if (direction === 'prev' || direction === 'prevunique') out.reverse();
      return out;
    }
    _write(value, key, add) {
      let k = key;
      if (k === undefined && this.keyPath) k = keyValue(value, this.keyPath);
      const enc = encodeKey(k);
      const json = value === undefined ? 'null' : JSON.stringify(value);
      const req = new IDBRequest();
      this._begin();
      later(() => {
        try {
          if (this.transaction && this.transaction._aborted) throw idbError('AbortError', '事务已中止');
          this._checkUnique(k, value);
          const out = add
            ? __miniIdbAdd(this.db.name, this.name, enc, json)
            : __miniIdbPut(this.db.name, this.name, enc, json);
          if (out === null || out === undefined) throw new Error(add ? 'add 失败：键已存在' : 'put 失败');
          req._success(decodeKey(out));
        } catch (e) { req._error(e); }
        finally { this._end(); }
      });
      return req;
    }
    put(value, key) { return this._write(value, key, false); }
    add(value, key) { return this._write(value, key, true); }
    get(key) {
      const enc = encodeKey(key);
      return this._request(() => {
        const s = __miniIdbGet(this.db.name, this.name, enc);
        return s === null ? undefined : JSON.parse(s);
      });
    }
    getAll(query, count) {
      const limit = queryLimit(query, count);
      return this._request(() => {
        const out = this._match(query).map((e) => e.value);
        return limit >= 0 ? out.slice(0, limit) : out;
      });
    }
    getAllKeys(query, count) {
      const limit = queryLimit(query, count);
      return this._request(() => {
        const out = this._match(query).map((e) => e.key);
        return limit >= 0 ? out.slice(0, limit) : out;
      });
    }
    delete(key) {
      const enc = encodeKey(key);
      return this._request(() => { __miniIdbDelete(this.db.name, this.name, enc); return undefined; });
    }
    clear() { return this._request(() => { __miniIdbClear(this.db.name, this.name); return undefined; }); }
    count(query) { return this._request(() => this._match(query).length); }
    openCursor(query, direction) { return this._cursorRequest(this._match(query, direction), direction, this); }
    openKeyCursor(query, direction) { return this.openCursor(query, direction); }
    createIndex(name, keyPath, options) {
      const opts = options || {};
      if (opts.unique) {
        const seen = [];
        for (const e of this._entries()) {
          const k = keyValue(e.value, String(keyPath));
          if (k === undefined) continue;
          if (seen.some((x) => compareKeys(x, k) === 0))
            throw idbError('ConstraintError', '现有数据违反唯一索引: ' + name);
          seen.push(k);
        }
      }
      const ok = __miniIdbCreateIndex(this.db.name, this.name, String(name), String(keyPath), opts.unique ? 1 : 0);
      if (!ok) throw new Error('index 已存在或创建失败: ' + name);
      if (this._indexNames.indexOf(String(name)) < 0) this._indexNames.push(String(name));
      return new IDBIndex(this, String(name), String(keyPath), !!opts.unique);
    }
    deleteIndex(name) {
      if (!__miniIdbDeleteIndex(this.db.name, this.name, String(name))) throw new Error('index 不存在: ' + name);
      const i = this._indexNames.indexOf(String(name));
      if (i >= 0) this._indexNames.splice(i, 1);
    }
    index(name) {
      const s = __miniIdbIndexMeta(this.db.name, this.name, String(name));
      if (!s) throw new Error('index 不存在: ' + name);
      const meta = JSON.parse(s);
      return new IDBIndex(this, String(name), meta.keyPath, meta.unique);
    }
  }

  class IDBTransaction {
    constructor(db, names, mode) {
      this.db = db;
      this.mode = mode || 'readonly';
      this.objectStoreNames = { contains: (n) => names.indexOf(n) >= 0 };
      this.oncomplete = null;
      this.onerror = null;
      this.onabort = null;
      this._names = names;
      this._pending = 0;
      this._done = false;
      this._aborted = false;
      this._listeners = {};
    }
    addEventListener(t, f) { addEventListener.call(this, t, f); }
    removeEventListener(t, f) { removeEventListener.call(this, t, f); }
    _begin() {
      if (this._aborted) throw idbError('AbortError', '事务已中止');
      this._pending++;
    }
    _end() {
      this._pending--;
      if (this._pending <= 0) {
        this._pending = 0;
        if (!this._done && !this._aborted) {
          this._done = true;
          later(() => fire(this, this.oncomplete, { type: 'complete', target: this }));
        }
      }
    }
    objectStore(name) {
      if (this._aborted) throw idbError('TransactionInactiveError', '事务已中止');
      if (this._names.indexOf(name) < 0) throw new Error('store 不在事务范围内: ' + name);
      let meta = null;
      try {
        const s = __miniIdbStoreMeta(this.db.name, name);
        if (s) meta = JSON.parse(s);
      } catch (e) {}
      return new IDBObjectStore(this.db, name, this,
                                meta ? meta.keyPath : '',
                                meta ? !!meta.autoIncrement : false);
    }
    abort() {
      if (this._done) return;
      this._aborted = true;
      this._done = true;
      this._pending = 0;
      fire(this, this.onabort, { type: 'abort', target: this });
    }
  }

  class IDBDatabase {
    constructor(name, version) {
      this.name = name;
      this.version = version;
      this.onclose = null;
      this.onversionchange = null;
      this._closed = false;
      const names = JSON.parse(__miniIdbStoreNames(name));
      this._storeNames = names.slice();
      const self = this;
      this.objectStoreNames = {
        get length() { return self._storeNames.length; },
        contains: (n) => self._storeNames.indexOf(n) >= 0,
        item: (i) => self._storeNames[i] || null
      };
    }
    createObjectStore(name, options) {
      const opts = options || {};
      const ok = __miniIdbCreateStore(this.name, name, opts.keyPath || '', opts.autoIncrement ? 1 : 0);
      if (!ok) throw new Error('object store 已存在或创建失败: ' + name);
      if (this._storeNames.indexOf(name) < 0) this._storeNames.push(name);
      return new IDBObjectStore(this, name, null, opts.keyPath || '', !!opts.autoIncrement);
    }
    deleteObjectStore(name) {
      if (!__miniIdbDeleteStore(this.name, String(name))) throw new Error('object store 不存在: ' + name);
      const i = this._storeNames.indexOf(String(name));
      if (i >= 0) this._storeNames.splice(i, 1);
    }
    transaction(storeNames, mode) {
      const names = Array.isArray(storeNames) ? storeNames.map(String) : [String(storeNames)];
      return new IDBTransaction(this, names, mode);
    }
    close() { this._closed = true; }
  }

  const indexedDB = {
    open(name, version) {
      const req = new IDBOpenDBRequest();
      later(() => {
        try {
          const info = JSON.parse(__miniIdbOpen(String(name), version || 1));
          if (!info) throw new Error('indexedDB.open 失败');
          const db = new IDBDatabase(String(name), info.version);
          req.result = db;
          req.readyState = 'done';
          if (info.created || (version && version > info.oldVersion)) {
            fire(req, req.onupgradeneeded, {
              type: 'upgradeneeded', target: req, oldVersion: info.oldVersion, newVersion: info.version
            });
          }
          fire(req, req.onsuccess, { type: 'success', target: req });
        } catch (e) { req._error(e); }
      });
      return req;
    },
    deleteDatabase(name) {
      const req = new IDBRequest();
      later(() => {
        try { __miniIdbDeleteDb(String(name)); req._success(undefined); }
        catch (e) { req._error(e); }
      });
      return req;
    },
    cmp(a, b) {
      return compareKeys(a, b);
    }
  };

  G.indexedDB = indexedDB;
  G.IDBRequest = IDBRequest;
  G.IDBOpenDBRequest = IDBOpenDBRequest;
  G.IDBDatabase = IDBDatabase;
  G.IDBTransaction = IDBTransaction;
  G.IDBObjectStore = IDBObjectStore;
  G.IDBIndex = IDBIndex;
  G.IDBCursor = IDBCursor;
  G.IDBKeyRange = IDBKeyRange;

  class AudioParam {
    constructor(value, onSet) { this._value = value; this._onSet = onSet; }
    get value() { return this._value; }
    set value(v) { this._value = Number(v); if (this._onSet) this._onSet(this._value); }
    setValueAtTime(v) { this.value = v; }
  }

  class AudioNode {
    constructor() { this._out = null; }
    connect(node) { this._out = node; return node; }
    disconnect() { this._out = null; }
  }

  class GainNode extends AudioNode {
    constructor() {
      super();
      this.gain = new AudioParam(1, (v) => { if (this._osc && this._osc._slot >= 0) __miniAudioSetGain(this._osc._slot, v); });
    }
  }

  class OscillatorNode extends AudioNode {
    constructor(context) {
      super();
      this.context = context;
      this._slot = -1;
      this._gain = 1;
      this.type = 'sine';
      this.frequency = new AudioParam(440, (v) => { if (this._slot >= 0) __miniAudioSetFreq(this._slot, v); });
    }
    start() {
      if (this._slot >= 0) return;
      if (!__miniAudioInit()) return;
      this._slot = __miniAudioAlloc();
      if (this._slot < 0) return;
      if (this._out && this._out.gain) {
        this._out._osc = this;
        this._gain = this._out.gain.value;
      }
      __miniAudioToneStart(this._slot, this.frequency.value, this._gain);
    }
    stop() {
      if (this._slot < 0) return;
      __miniAudioToneStop(this._slot);
      __miniAudioFree(this._slot);
      this._slot = -1;
    }
  }

  class AudioContext {
    constructor() {
      this.sampleRate = 48000;
      this.state = 'running';
      this.destination = new AudioNode();
      this._start = Date.now();
    }
    get currentTime() { return (Date.now() - this._start) / 1000; }
    createOscillator() { return new OscillatorNode(this); }
    createGain() { return new GainNode(); }
    resume() { this.state = 'running'; __miniAudioInit(); return Promise.resolve(); }
    suspend() { this.state = 'suspended'; return Promise.resolve(); }
    close() { this.state = 'closed'; return Promise.resolve(); }
  }

  G.AudioContext = AudioContext;
  G.webkitAudioContext = AudioContext;

  const workerSlots = [];
  function dispatchWorker(w, type, event) {
    event.type = type;
    const h = w['on' + type];
    if (typeof h === 'function') {
      try { h.call(w, event); } catch (e) { if (typeof console !== 'undefined' && console.error) console.error('Worker ' + type + ' 回调异常:', e); }
    }
    const list = w._listeners[type];
    if (list) {
      for (const fn of list.slice()) {
        try { fn.call(w, event); }
        catch (e) { if (typeof console !== 'undefined' && console.error) console.error('Worker ' + type + ' 监听器异常:', e); }
      }
    }
  }

  class Worker {
    constructor(url, options) {
      let abs = String(url);
      if (!abs.startsWith('data:')) {
        try {
          const base = (typeof location !== 'undefined' && location.href) ? location.href : '';
          abs = new URL(abs, base).href;
        } catch (e) {}
      }
      const module = !!(options && options.type === 'module');
      this._id = __miniWorkerCreate(abs, module ? 1 : 0);
      if (this._id < 0) throw new Error('Worker 创建失败');
      this.onmessage = null;
      this.onerror = null;
      this.onmessageerror = null;
      this._listeners = { message: [], error: [], messageerror: [] };
      workerSlots.push(this);
    }
    addEventListener(type, fn) {
      const list = this._listeners[type];
      if (list && typeof fn === 'function' && list.indexOf(fn) < 0) list.push(fn);
    }
    removeEventListener(type, fn) {
      const list = this._listeners[type];
      if (!list) return;
      const i = list.indexOf(fn);
      if (i >= 0) list.splice(i, 1);
    }
    postMessage(data) {
      if (this._id < 0) return;
      try { __miniWorkerPost(this._id, data === undefined ? null : data); }
      catch (e) { dispatchWorker(this, 'messageerror', { message: String(e), error: e }); }
    }
    terminate() {
      if (this._id < 0) return;
      __miniWorkerTerminate(this._id);
      this._id = -1;
    }
  }
  G.Worker = Worker;

  G.__miniWebApiTick = function () {
    for (const w of workerSlots) {
      if (w._id < 0) continue;
      let data;
      while ((data = __miniWorkerPoll(w._id)) !== undefined) {
        if (data && data.__workerError) {
          dispatchWorker(w, 'error', { message: data.__workerError, error: new Error(data.__workerError) });
        } else {
          dispatchWorker(w, 'message', { data: data });
        }
      }
    }
  };
})();
)WEBGLANCE";

int web_api_install(JSContext* ctx, const mini_ele::js_host* host)
{
    if(!ctx) return 0;
    WebApiImpl* st = new WebApiImpl();
    st->host = host;
    if(host && host->page_url)
    {
        char buf[1024] = {0};
        if(host->page_url(host->user, buf, (int) sizeof buf) > 0) st->origin = buf;
    }
    if(st->origin.empty()) st->origin = "file://webglance";
    JS_SetContextOpaque(ctx, st);

    JSValue global = JS_GetGlobalObject(ctx);

    JS_SetPropertyStr(ctx, global, "__miniIdbOpen", JS_NewCFunction(ctx, idb_open_c, "__miniIdbOpen", 2));
    JS_SetPropertyStr(ctx, global, "__miniIdbDeleteDb", JS_NewCFunction(ctx, idb_delete_db_c, "__miniIdbDeleteDb", 1));
    JS_SetPropertyStr(ctx, global, "__miniIdbCreateStore",
                      JS_NewCFunction(ctx, idb_create_store_c, "__miniIdbCreateStore", 4));
    JS_SetPropertyStr(ctx, global, "__miniIdbDeleteStore",
                      JS_NewCFunction(ctx, idb_delete_store_c, "__miniIdbDeleteStore", 2));
    JS_SetPropertyStr(ctx, global, "__miniIdbStoreNames",
                      JS_NewCFunction(ctx, idb_store_names_c, "__miniIdbStoreNames", 1));
    JS_SetPropertyStr(ctx, global, "__miniIdbStoreMeta",
                      JS_NewCFunction(ctx, idb_store_meta_c, "__miniIdbStoreMeta", 2));
    JS_SetPropertyStr(ctx, global, "__miniIdbCreateIndex",
                      JS_NewCFunction(ctx, idb_create_index_c, "__miniIdbCreateIndex", 5));
    JS_SetPropertyStr(ctx, global, "__miniIdbDeleteIndex",
                      JS_NewCFunction(ctx, idb_delete_index_c, "__miniIdbDeleteIndex", 3));
    JS_SetPropertyStr(ctx, global, "__miniIdbIndexNames",
                      JS_NewCFunction(ctx, idb_index_names_c, "__miniIdbIndexNames", 2));
    JS_SetPropertyStr(ctx, global, "__miniIdbIndexMeta",
                      JS_NewCFunction(ctx, idb_index_meta_c, "__miniIdbIndexMeta", 3));
    JS_SetPropertyStr(ctx, global, "__miniIdbPut", JS_NewCFunction(ctx, idb_put_c, "__miniIdbPut", 5));
    JS_SetPropertyStr(ctx, global, "__miniIdbAdd", JS_NewCFunction(ctx, idb_put_c, "__miniIdbAdd", 5));
    JS_SetPropertyStr(ctx, global, "__miniIdbGet", JS_NewCFunction(ctx, idb_get_c, "__miniIdbGet", 3));
    JS_SetPropertyStr(ctx, global, "__miniIdbGetAll", JS_NewCFunction(ctx, idb_get_all_c, "__miniIdbGetAll", 3));
    JS_SetPropertyStr(ctx, global, "__miniIdbKeys", JS_NewCFunction(ctx, idb_keys_c, "__miniIdbKeys", 3));
    JS_SetPropertyStr(ctx, global, "__miniIdbDelete", JS_NewCFunction(ctx, idb_delete_c, "__miniIdbDelete", 3));
    JS_SetPropertyStr(ctx, global, "__miniIdbClear", JS_NewCFunction(ctx, idb_clear_c, "__miniIdbClear", 2));
    JS_SetPropertyStr(ctx, global, "__miniIdbCount", JS_NewCFunction(ctx, idb_count_c, "__miniIdbCount", 2));

    JS_SetPropertyStr(ctx, global, "__miniWorkerCreate",
                      JS_NewCFunction(ctx, worker_create_c, "__miniWorkerCreate", 2));
    JS_SetPropertyStr(ctx, global, "__miniBlobCreateURL",
                      JS_NewCFunction(ctx, blob_create_url_c, "__miniBlobCreateURL", 2));
    JS_SetPropertyStr(ctx, global, "__miniBlobRevokeURL",
                      JS_NewCFunction(ctx, blob_revoke_url_c, "__miniBlobRevokeURL", 1));
    JS_SetPropertyStr(ctx, global, "__miniWorkerPost",
                      JS_NewCFunction(ctx, worker_post_message_c, "__miniWorkerPost", 2));
    JS_SetPropertyStr(ctx, global, "__miniWorkerPoll",
                      JS_NewCFunction(ctx, worker_poll_c, "__miniWorkerPoll", 1));
    JS_SetPropertyStr(ctx, global, "__miniWorkerTerminate",
                      JS_NewCFunction(ctx, worker_terminate_c, "__miniWorkerTerminate", 1));

    JS_SetPropertyStr(ctx, global, "__miniAudioInit", JS_NewCFunction(ctx, audio_init_c, "__miniAudioInit", 0));
    JS_SetPropertyStr(ctx, global, "__miniAudioAlloc", JS_NewCFunction(ctx, audio_alloc_c, "__miniAudioAlloc", 0));
    JS_SetPropertyStr(ctx, global, "__miniAudioFree", JS_NewCFunction(ctx, audio_free_c, "__miniAudioFree", 1));
    JS_SetPropertyStr(ctx, global, "__miniAudioToneStart",
                      JS_NewCFunction(ctx, audio_tone_start_c, "__miniAudioToneStart", 3));
    JS_SetPropertyStr(ctx, global, "__miniAudioToneStop",
                      JS_NewCFunction(ctx, audio_tone_stop_c, "__miniAudioToneStop", 1));
    JS_SetPropertyStr(ctx, global, "__miniAudioSetGain",
                      JS_NewCFunction(ctx, audio_set_gain_c, "__miniAudioSetGain", 2));
    JS_SetPropertyStr(ctx, global, "__miniAudioSetFreq",
                      JS_NewCFunction(ctx, audio_set_freq_c, "__miniAudioSetFreq", 2));

    JS_FreeValue(ctx, global);

    JSValue r = JS_Eval(ctx, kWebApiJs, std::strlen(kWebApiJs), "web_api.js", JS_EVAL_TYPE_GLOBAL);
    if(JS_IsException(r))
    {
        JSValue e = JS_GetException(ctx);
        std::fprintf(stderr, "[webapi] JS shim 安装失败: %s\n", js_to_string(ctx, e).c_str());
        JS_FreeValue(ctx, e);
        JS_FreeValue(ctx, r);
        return 0;
    }
    JS_FreeValue(ctx, r);

    JSValue g2 = JS_GetGlobalObject(ctx);
    st->tick_fn = JS_GetPropertyStr(ctx, g2, "__miniWebApiTick");
    JS_FreeValue(ctx, g2);
    return 1;
}

void web_api_tick(JSContext* ctx)
{
    WebApiImpl* st = state_of(ctx);
    if(!st || JS_IsUndefined(st->tick_fn)) return;
    JSValue r = JS_Call(ctx, st->tick_fn, JS_UNDEFINED, 0, nullptr);
    if(JS_IsException(r))
    {
        JSValue e = JS_GetException(ctx);
        std::fprintf(stderr, "[webapi] tick 异常: %s\n", js_to_string(ctx, e).c_str());
        JS_FreeValue(ctx, e);
    }
    JS_FreeValue(ctx, r);
}

void web_api_destroy(JSContext* ctx)
{
    WebApiImpl* st = state_of(ctx);
    if(!st) return;

    for(auto& w : st->workers)
    {
        if(!w) continue;
        {
            std::lock_guard<std::mutex> lock(w->mutex);
            w->stop = true;
        }
        w->cv.notify_all();
        if(w->thread.joinable()) w->thread.join();
    }
    st->workers.clear();

    if(!JS_IsUndefined(st->tick_fn))
    {
        JS_FreeValue(ctx, st->tick_fn);
        st->tick_fn = JS_UNDEFINED;
    }
    for(auto& kv : st->dbs)
    {
        if(kv.second.db) sqlite3_close(kv.second.db);
    }
    st->dbs.clear();

    JS_SetContextOpaque(ctx, nullptr);
    delete st;
}

