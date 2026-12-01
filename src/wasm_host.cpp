#include "wasm_host.h"

#include <quickjs.h>

extern "C" {
#include "wasm_export.h"
#if defined(WASM_ENABLE_GC) && WASM_ENABLE_GC != 0
#include "gc_export.h"
#endif
#include "wasm_host_access.h"
}

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace mini_ele {

struct wasm_host {
    JSContext* ctx = nullptr;
    JSClassID  module_class = 0;
    JSClassID  instance_class = 0;
    JSClassID  memory_class = 0;
    JSClassID  table_class = 0;
    JSClassID  global_class = 0;
};

// Raw native returns the C link in WAMR registration form.
// raw native 回调在 WAMR 注册表里用 C 链接。
extern "C" void js_import_trampoline(wasm_exec_env_t exec_env, uint64_t* args);

namespace {

/* ------------------------------------------------------------------ 基础结构 */

struct import_desc {
    std::string        module_name;
    std::string        name;
    wasm_import_export_kind_t kind = WASM_IMPORT_EXPORT_KIND_FUNC;
    // Serial number in the same import
    // 同类导入里的序号
    uint32_t           kind_index = 0;
    std::vector<wasm_valkind_t> params;
    std::vector<wasm_valkind_t> results;
    // WAMR Raw native:"(ii)i"this
    // WAMR raw native："(ii)i" 这种
    std::string        signature;
    bool               registered = false;

    // Other limits are counted in pages and elements
    // 其余限制的单位分别是页与元素
    uint32_t           min_count = 0;
    uint32_t           max_count = 0;
    bool               has_max = false;
    bool               shared = false;

    /* global */
    wasm_valkind_t     global_kind = WASM_I32;
    bool               global_mutable = false;
};

struct export_desc {
    std::string        name;
    wasm_import_export_kind_t kind = WASM_IMPORT_EXPORT_KIND_FUNC;
    std::vector<wasm_valkind_t> params;
    std::vector<wasm_valkind_t> results;
    wasm_valkind_t     global_kind = WASM_I32;
    bool               global_mutable = false;
};

struct instance_box {
    JSContext*                ctx  = nullptr;
    wasm_module_inst_t        inst = nullptr;
    wasm_exec_env_t           env  = nullptr;
    JSValue                   module_obj = JS_UNDEFINED;
    std::map<const import_desc*, JSValue> bindings;
    // Export function packaging: function index-> JS, table.get to use
    // 导出函数包装：function index -> JS 函数，table.get 用
    std::map<uint32_t, JSValue> func_wrappers;
};

// Export WebAssembly.Memory / Import bound memory:
// -Standalone: One piece of yourself, butffer is external ArrayBuffer;
// - sound: memory, buffer pointing to WAMR is WAMR linear memory;
// Grow while detach old buffer, consistent with browser syntax.
// 导出的 WebAssembly.Memory / 导入后绑定的 Memory：
// - standalone：自己 malloc 一块，buffer 是外部 ArrayBuffer；
// - bound：指向 WAMR 的 memory，buffer 是 WAMR 线性内存；
// grow 时 detach 旧 buffer，和浏览器语义一致。
struct memory_box {
    JSContext*   ctx = nullptr;
    // Instance Object, make sure the example is alive
    // Instance 对象，保证实例活着
    JSValue      owner_obj = JS_UNDEFINED;
    std::string  name;
    JSValue      buffer = JS_UNDEFINED;
    wasm_memory_inst_t mem = nullptr;
    uint8_t*     own_data = nullptr;
    uint32_t     own_pages = 0;
    uint32_t     own_max_pages = 65536;
    bool         has_max = false;
    bool         shared = false;
};

// WebAssembly.Table : Standalone is JS array; bound after import to WAMR table.
// WAMR 2.4.5 table elements are indexed to this module function, not any JS function, so
// Base mode. Set accepts only the export function packaging for this instance.
// WebAssembly.Table：standalone 是 JS 数组；导入后绑定到 WAMR table。
// WAMR 2.4.5 的 table 元素是本模块函数索引，不是任意 JS 函数，所以
// bound 模式下 set 只接受本实例的导出函数包装。
struct table_box {
    JSContext*   ctx = nullptr;
    JSValue      owner_obj = JS_UNDEFINED;
    std::string  name;
    // Used in standalone builds
    // standalone 构建使用
    std::vector<JSValue> elems;
    wasm_table_inst_t view{};
    bool         bound = false;
    uint32_t     max_size = 0;
    bool         has_max = false;
};

// WebAssembly.Global :standalone save JS values; after import/ export point WAMR
// Global_data Get/set read and write the memory directly.
// WebAssembly.Global：standalone 保存 JS 值；导入/导出后指向 WAMR
// global_data，get/set 直接读写那块内存。
struct global_box {
    JSContext*   ctx = nullptr;
    JSValue      owner_obj = JS_UNDEFINED;
    std::string  name;
    // Used in standalone builds
    // standalone 构建使用
    JSValue      value = JS_UNDEFINED;
    // bound：WAMR global_data
    // 绑定: WAMR 全局数据
    void*        data = nullptr;
    wasm_valkind_t kind = WASM_I32;
    bool         mutable_ = false;
    bool         bound = false;
};

struct data_segment {
    uint32_t offset = 0;
    std::vector<uint8_t> bytes;
};

struct module_box {
    uint8_t*        bytes = nullptr;
    uint32_t        size  = 0;
    wasm_module_t   module = nullptr;
    std::vector<import_desc*> imports;
    // Function Index -> Type Index for function references in GC mode recreate table
    // 函数索引 -> 类型索引，供 GC 模式重建 table 里的函数引用
    std::vector<uint32_t> func_type_indices;
    std::vector<export_desc>  exports;
    std::vector<data_segment> data_segments;
};

// WAMR native registration forms are process-level: the same (module, name) only once,
// NativeSymbol The array and string shall live until the end of the process. Here it is intended to be.
// WAMR 的 native 注册表是进程级的：同一个 (module,name) 只注册一次，
// NativeSymbol 数组与字符串必须一直活到进程结束。这里有意保留。
std::map<std::string, import_desc*> g_imports;

// Currently in the instantiate instance box: start call the import function, module_inst
// Probably hasn't gone into the map yet, using it to go to the bottom. One-way, enough.
// 当前正在 instantiate 的实例盒：start 段里调用导入函数时，module_inst
// 可能还没有进入映射表，用它兜底。单线程，足够。
instance_box* g_pending_instance = nullptr;

// Module_inst → instance_box Counter-checklist
// module_inst → instance_box 反查表
std::map<wasm_module_inst_t, instance_box*> g_instance_map;

JSClassID g_module_class = 0;
JSClassID g_instance_class = 0;
JSClassID g_memory_class = 0;
JSClassID g_table_class = 0;
JSClassID g_global_class = 0;
bool g_wamr_runtime_inited = false;

// WAMR table empty reference value at GC = 0, see wasm.h NULL_REF.
// WAMR 在 GC=0 时的 table 空引用值，见 wasm.h 的 NULL_REF。
constexpr uintptr_t NULL_REF_VALUE = static_cast<uintptr_t>(0xFFFFFFFFu);

wasm_host* host_of(JSContext* ctx)
{
    return static_cast<wasm_host*>(JS_GetContextOpaque(ctx));
}

instance_box* find_instance(wasm_module_inst_t inst)
{
    if(!inst) return g_pending_instance;
    auto it = g_instance_map.find(inst);
    return it == g_instance_map.end() ? g_pending_instance : it->second;
}

const char* kind_char(wasm_valkind_t kind)
{
    switch(kind)
    {
        case WASM_I32: return "i";
        case WASM_I64: return "I";
        case WASM_F32: return "f";
        case WASM_F64: return "F";
        default:       return nullptr;
    }
}

bool make_signature(const std::vector<wasm_valkind_t>& params,
                    const std::vector<wasm_valkind_t>& results,
                    std::string* out)
{
    std::string s = "(";
    for(wasm_valkind_t k : params)
    {
        const char* c = kind_char(k);
        if(!c) return false;
        s += c;
    }
    s += ")";
    if(results.size() > 1) return false;
    if(!results.empty())
    {
        const char* c = kind_char(results[0]);
        if(!c) return false;
        s += c;
    }
    *out = std::move(s);
    return true;
}

JSValue error_value(JSContext* ctx, const char* name, const std::string& message)
{
    JSValue err = JS_NewError(ctx);
    if(JS_IsException(err)) return err;
    JS_DefinePropertyValueStr(ctx, err, "name", JS_NewString(ctx, name),
                              JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
    JS_DefinePropertyValueStr(ctx, err, "message", JS_NewString(ctx, message.c_str()),
                              JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
    return err;
}

JSValue throw_error(JSContext* ctx, const char* name, const std::string& message)
{
    return JS_Throw(ctx, error_value(ctx, name, message));
}

JSValue promise_with(JSContext* ctx, bool resolve, JSValueConst value)
{
    JSValue resolving[2];
    JSValue promise = JS_NewPromiseCapability(ctx, resolving);
    if(JS_IsException(promise)) return promise;

    JSValue arg = JS_DupValue(ctx, value);
    JSValue out = JS_Call(ctx, resolving[resolve ? 0 : 1], JS_UNDEFINED, 1, &arg);
    if(JS_IsException(out))
    {
        JSValue ex = JS_GetException(ctx);
        JS_FreeValue(ctx, ex);
    }
    JS_FreeValue(ctx, out);
    JS_FreeValue(ctx, arg);
    JS_FreeValue(ctx, resolving[0]);
    JS_FreeValue(ctx, resolving[1]);
    return promise;
}

void free_instance_box(JSContext* ctx, instance_box* box)
{
    if(!box) return;
    if(box->env)
    {
        wasm_runtime_destroy_exec_env(box->env);
        box->env = nullptr;
    }
    if(box->inst)
    {
        wasm_runtime_deinstantiate(box->inst);
        box->inst = nullptr;
    }
    for(auto& kv : box->bindings) JS_FreeValue(ctx, kv.second);
    box->bindings.clear();
    for(auto& kv : box->func_wrappers) JS_FreeValue(ctx, kv.second);
    box->func_wrappers.clear();
    if(!JS_IsUndefined(box->module_obj)) JS_FreeValue(ctx, box->module_obj);
    box->module_obj = JS_UNDEFINED;
    delete box;
}

void free_module_box(module_box* box)
{
    if(!box) return;
    if(box->module)
    {
        wasm_runtime_unload(box->module);
        box->module = nullptr;
    }
    delete[] box->bytes;
    box->bytes = nullptr;
    delete box;
}

/* ------------------------------------------------------------------ 输入字节 */

bool get_bytes(JSContext* ctx, JSValueConst value, std::vector<uint8_t>* out, std::string* err)
{
    if(JS_IsArrayBuffer(value))
    {
        size_t len = 0;
        uint8_t* data = JS_GetArrayBuffer(ctx, &len, value);
        if(!data) { *err = "读取 ArrayBuffer 失败"; return false; }
        if(len > 64u * 1024u * 1024u) { *err = "模块超过 64 MB"; return false; }
        out->assign(data, data + len);
        return true;
    }

    size_t off = 0, len = 0, bpe = 1;
    JSValue ab = JS_GetTypedArrayBuffer(ctx, value, &off, &len, &bpe);
    if(JS_IsException(ab))
    {
        JSValue ex = JS_GetException(ctx);
        const char* s = JS_ToCString(ctx, ex);
        *err = s ? s : "既不是 ArrayBuffer 也不是 TypedArray";
        if(s) JS_FreeCString(ctx, s);
        JS_FreeValue(ctx, ex);
        return false;
    }
    size_t alen = 0;
    uint8_t* p = JS_GetArrayBuffer(ctx, &alen, ab);
    if(!p || off > alen || len > alen - off)
    {
        JS_FreeValue(ctx, ab);
        *err = "TypedArray 视图越界";
        return false;
    }
    if(len > 64u * 1024u * 1024u)
    {
        JS_FreeValue(ctx, ab);
        *err = "模块超过 64 MB";
        return false;
    }
    out->assign(p + off, p + off + len);
    JS_FreeValue(ctx, ab);
    return true;
}

/* ------------------------------------------------------------------ 模块描述 */

// ------------------------------------ -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- asm import pre scan
// WAMR Try to tie the import function to the native registration form at the wasm_runtime_load stage;
// If you wait until you register, the module will be marked unlinked.
// "failed to call unlinked effect fire."So we have to read the binary first.
// Type/import, two sections, pre-registered native, then load. It's just a minimal analysis.
// Bad module is still submitted to WAMR for error reporting.
// --------------------------------------------------------------- wasm 导入预扫描
// WAMR 在 wasm_runtime_load 阶段就尝试把导入函数绑到 native 注册表；
// 如果等到 load 之后再注册，模块会被标成 unlinked，实例化后一调用就抛
// "failed to call unlinked import function"。所以必须先读 wasm 二进制的
// type/import 两节，把 native 提前注册，再 load。这里只做最小解析，
// 坏模块仍交给 WAMR 报错。

struct import_spec {
    std::string module_name;
    std::string name;
    wasm_import_export_kind_t kind = WASM_IMPORT_EXPORT_KIND_FUNC;
    std::vector<wasm_valkind_t> params;
    std::vector<wasm_valkind_t> results;

    uint32_t min_count = 0;
    uint32_t max_count = 0;
    bool     has_max = false;
    bool     shared = false;

    wasm_valkind_t global_kind = WASM_I32;
    bool     global_mutable = false;
};

bool read_u32(const uint8_t* b, size_t len, size_t* pos, uint32_t* out)
{
    uint32_t v = 0;
    uint32_t shift = 0;
    for(int i = 0; i < 5; i++)
    {
        if(*pos >= len) return false;
        uint8_t byte = b[(*pos)++];
        v |= static_cast<uint32_t>(byte & 0x7f) << shift;
        if(!(byte & 0x80)) { *out = v; return true; }
        shift += 7;
    }
    return false;
}

bool read_name(const uint8_t* b, size_t len, size_t* pos, std::string* out)
{
    uint32_t n = 0;
    if(!read_u32(b, len, pos, &n)) return false;
    if(n > len - *pos) return false;
    out->assign(reinterpret_cast<const char*>(b + *pos), n);
    *pos += n;
    return true;
}

bool valkind_from_byte(uint8_t b, wasm_valkind_t* out)
{
    switch(b)
    {
        case 0x7f: *out = WASM_I32; return true;
        case 0x7e: *out = WASM_I64; return true;
        case 0x7d: *out = WASM_F32; return true;
        case 0x7c: *out = WASM_F64; return true;
        default: return false;
    }
}

// GC Type sections include not only 0x60 function types, but also 0x5f struct, 0x5e aray and
// Sub/rec packaging for 0x50/0x4e. Here only do"jump and keep type index alignment".
// The true semantic is still given to WAMR; the function type is still parsed by the original path.
// GC 的类型节不只含 0x60 函数类型，还有 0x5f struct、0x5e array 和
// 0x50/0x4e 的 sub/rec 包装。这里只做“跳过并保持类型索引对齐”，
// 真正的语义仍交给 WAMR；函数类型仍按原路径解析。
bool skip_sleb(const uint8_t* b, size_t end, size_t* pos)
{
    for(int i = 0; i < 5; i++)
    {
        if(*pos >= end) return false;
        if(!(b[(*pos)++] & 0x80)) return true;
    }
    return false;
}

bool skip_valtype(const uint8_t* b, size_t end, size_t* pos)
{
    if(*pos >= end) return false;
    uint8_t t = b[(*pos)++];
    if(t == 0x7f || t == 0x7e || t == 0x7d || t == 0x7c || t == 0x7b) return true;
    // Packed i8 / i16 (array/strutt field)
    // packed i8 / i16（array/struct 字段）
    if(t == 0x78 || t == 0x77) return true;
    if(t == 0x70 || t == 0x6f || t == 0x6e || t == 0x6d || t == 0x6c ||
       t == 0x6b || t == 0x6a || t == 0x71 || t == 0x72 || t == 0x73) return true;
    if(t == 0x63 || t == 0x64) return skip_sleb(b, end, pos);
    return false;
}

bool skip_type_entry(const uint8_t* b, size_t end, size_t* pos);

bool skip_storage_type(const uint8_t* b, size_t end, size_t* pos)
{
    if(!skip_valtype(b, end, pos)) return false;
    if(*pos >= end) return false;
    uint8_t mut = b[(*pos)++];
    return mut == 0x00 || mut == 0x01;
}

bool skip_type_entry(const uint8_t* b, size_t end, size_t* pos)
{
    if(*pos >= end) return false;
    uint8_t tag = b[(*pos)++];
    uint32_t n = 0;
    if(tag == 0x60)
    {
        if(!read_u32(b, end, pos, &n)) return false;
        for(uint32_t i = 0; i < n; i++)
            if(!skip_valtype(b, end, pos)) return false;
        if(!read_u32(b, end, pos, &n)) return false;
        for(uint32_t i = 0; i < n; i++)
            if(!skip_valtype(b, end, pos)) return false;
        return true;
    }
    if(tag == 0x5f)
    {
        if(!read_u32(b, end, pos, &n)) return false;
        for(uint32_t i = 0; i < n; i++)
            if(!skip_storage_type(b, end, pos)) return false;
        return true;
    }
    if(tag == 0x5e)
        return skip_storage_type(b, end, pos);
    if(tag == 0x50 || tag == 0x4f)
    {
        if(!read_u32(b, end, pos, &n)) return false;
        for(uint32_t i = 0; i < n; i++)
        {
            uint32_t super = 0;
            if(!read_u32(b, end, pos, &super)) return false;
        }
        return skip_type_entry(b, end, pos);
    }
    if(tag == 0x4e)
    {
        if(!read_u32(b, end, pos, &n)) return false;
        for(uint32_t i = 0; i < n; i++)
            if(!skip_type_entry(b, end, pos)) return false;
        return true;
    }
    return false;
}

bool read_limits(const uint8_t* b, size_t end, size_t* pos, import_spec* spec)
{
    uint32_t flags = 0, min = 0, max = 0;
    if(!read_u32(b, end, pos, &flags) || !read_u32(b, end, pos, &min))
        return false;
    spec->has_max = (flags & 1u) != 0;
    spec->shared = (flags & 2u) != 0;
    if(spec->has_max)
    {
        if(!read_u32(b, end, pos, &max)) return false;
    }
    // Memory64: Current construction is not open
    // memory64/table64：当前构建没开
    if((flags & 4u) != 0) return false;
    spec->min_count = min;
    spec->max_count = max;
    return true;
}

bool parse_import_section(const uint8_t* b, size_t len, std::vector<import_spec>* out,
                          std::vector<uint32_t>* func_type_indices, std::string* err)
{    struct functype { std::vector<wasm_valkind_t> params, results; };
    std::vector<functype> types;
    std::vector<bool> type_is_func;
    bool have_type = false;
    bool have_import = false;

    if(len < 8 || std::memcmp(b, "\0asm", 4) != 0)
    {
        *err = "不是 wasm 二进制（magic 不匹配）";
        return false;
    }
    size_t pos = 8;
    while(pos < len)
    {
        uint8_t id = b[pos++];
        uint32_t size = 0;
        if(!read_u32(b, len, &pos, &size) || size > len - pos)
        {
            *err = "wasm 节长度越界";
            return false;
        }
        size_t end = pos + size;
        size_t p = pos;

        if(id == 1)
        {
            uint32_t count = 0;
            if(!read_u32(b, end, &p, &count) || count > 4096)
            {
                *err = "wasm type 节损坏";
                return false;
            }
            for(uint32_t i = 0; i < count; i++)
            {
                if(p >= end) { *err = "wasm 类型节损坏"; return false; }
                if(b[p] != 0x60)
                {
                    if(!skip_type_entry(b, end, &p))
                    {
                        *err = "不支持的 wasm 类型";
                        return false;
                    }
                    types.push_back(functype{});
                    type_is_func.push_back(false);
                    continue;
                }
                p++;
                functype ft;
                uint32_t n = 0;
                if(!read_u32(b, end, &p, &n) || n > 64) { *err = "wasm 参数个数异常"; return false; }
                for(uint32_t j = 0; j < n; j++)
                {
                    if(p >= end) { *err = "wasm 参数类型越界"; return false; }
                    wasm_valkind_t k = 0;
                    if(!valkind_from_byte(b[p++], &k)) { *err = "不支持的 wasm 参数类型"; return false; }
                    ft.params.push_back(k);
                }
                if(!read_u32(b, end, &p, &n) || n > 64) { *err = "wasm 结果个数异常"; return false; }
                for(uint32_t j = 0; j < n; j++)
                {
                    if(p >= end) { *err = "wasm 结果类型越界"; return false; }
                    wasm_valkind_t k = 0;
                    if(!valkind_from_byte(b[p++], &k)) { *err = "不支持的 wasm 结果类型"; return false; }
                    ft.results.push_back(k);
                }
                types.push_back(std::move(ft));
                type_is_func.push_back(true);
            }
            have_type = true;
        }
        else if(id == 2)
        {
            uint32_t count = 0;
            if(!read_u32(b, end, &p, &count) || count > 4096)
            {
                *err = "wasm import 节损坏";
                return false;
            }
            for(uint32_t i = 0; i < count; i++)
            {
                import_spec spec;
                if(!read_name(b, end, &p, &spec.module_name) ||
                   !read_name(b, end, &p, &spec.name) || p >= end)
                {
                    *err = "wasm import 项损坏";
                    return false;
                }
                uint8_t kind = b[p++];
                if(kind == 0)
                {
                    uint32_t typeidx = 0;
                    if(!read_u32(b, end, &p, &typeidx) || (!have_type && types.empty()) ||
                       typeidx >= types.size() || !type_is_func[typeidx])
                    {
                        *err = "wasm 导入的函数类型越界";
                        return false;
                    }
                    spec.kind = WASM_IMPORT_EXPORT_KIND_FUNC;
                    spec.params = types[typeidx].params;
                    spec.results = types[typeidx].results;
                    if(func_type_indices) func_type_indices->push_back(typeidx);
                }
                else if(kind == 1)
                {
                    // Table: elem type + reports. Only funcref (0x70) is currently accepted.
                    // table：elem type + limits。当前只接受 funcref(0x70)。
                    if(p >= end || b[p++] != 0x70)
                    {
                        *err = "暂不支持非 funcref 的 table 导入";
                        return false;
                    }
                    if(!read_limits(b, end, &p, &spec))
                    {
                        *err = "wasm table 导入的 limits 损坏";
                        return false;
                    }
                    spec.kind = WASM_IMPORT_EXPORT_KIND_TABLE;
                }
                else if(kind == 2)
                {
                    if(!read_limits(b, end, &p, &spec))
                    {
                        *err = "wasm memory 导入的 limits 损坏";
                        return false;
                    }
                    spec.kind = WASM_IMPORT_EXPORT_KIND_MEMORY;
                }
                else if(kind == 3)
                {
                    if(p + 2 > end)
                    {
                        *err = "wasm global 导入损坏";
                        return false;
                    }
                    uint8_t vt = b[p++];
                    uint8_t mut = b[p++];
                    if(!valkind_from_byte(vt, &spec.global_kind))
                    {
                        *err = "暂不支持该类型的 global 导入";
                        return false;
                    }
                    if(mut > 1)
                    {
                        *err = "wasm global 可变性字段非法";
                        return false;
                    }
                    spec.global_mutable = (mut == 1);
                    spec.kind = WASM_IMPORT_EXPORT_KIND_GLOBAL;
                }
                else
                {
                    *err = "未知 wasm 导入 kind";
                    return false;
                }
                out->push_back(std::move(spec));
            }
            have_import = true;
        }
        else if(id == 3)
        {
            uint32_t count = 0;
            if(!read_u32(b, end, &p, &count) || count > 4096)
            {
                *err = "wasm function 节损坏";
                return false;
            }
            for(uint32_t i = 0; i < count; i++)
            {
                uint32_t typeidx = 0;
                if(!read_u32(b, end, &p, &typeidx) || typeidx >= types.size() ||
                   !type_is_func[typeidx])
                {
                    *err = "wasm 函数类型索引越界";
                    return false;
                }
                if(func_type_indices) func_type_indices->push_back(typeidx);
            }
        }
        pos = end;
    }
    (void) have_import;
    return true;
}

bool read_s32(const uint8_t* b, size_t len, size_t* pos, int32_t* out)
{
    int32_t v = 0;
    uint32_t shift = 0;
    while(*pos < len && shift < 32)
    {
        uint8_t byte = b[(*pos)++];
        v |= static_cast<int32_t>(byte & 0x7f) << shift;
        shift += 7;
        if(!(byte & 0x80))
        {
            if(shift < 32 && (byte & 0x40)) v |= -(1 << shift);
            *out = v;
            return true;
        }
    }
    return false;
}

// Active 0 will need to be replayed once after the host binds
// Byte will overwrite the module data segment. Only flags=0/2 active segment here; passive segment Here.
// The module is for its own use memory.init.
// 主动数据段（memory 0）在 host memory 绑定后需要重放一次，否则宿主预填的
// 字节会把模块 data 段覆盖掉。这里只收 flags=0/2 的主动段；passive 段留给
// 模块自己用 memory.init。
bool parse_data_segments(const uint8_t* b, size_t len, std::vector<data_segment>* out,
                         std::string* err)
{
    size_t pos = 8;
    while(pos < len)
    {
        uint8_t id = b[pos++];
        uint32_t size = 0;
        if(!read_u32(b, len, &pos, &size) || size > len - pos) return false;
        size_t end = pos + size;
        size_t p = pos;
        if(id == 11)
        {
            uint32_t count = 0;
            if(!read_u32(b, end, &p, &count) || count > 4096)
            {
                *err = "wasm data 节损坏";
                return false;
            }
            for(uint32_t i = 0; i < count; i++)
            {
                uint32_t flags = 0;
                if(!read_u32(b, end, &p, &flags)) { *err = "data 段 flags 损坏"; return false; }
                data_segment seg;
                if(flags == 0 || flags == 2)
                {
                    uint32_t memidx = 0;
                    if(flags == 2 && !read_u32(b, end, &p, &memidx))
                    {
                        *err = "data 段 memidx 损坏";
                        return false;
                    }
                    if(memidx != 0) { *err = "暂不支持 memory index != 0 的 data 段"; return false; }
                    if(p >= end || b[p++] != 0x41)
                    {
                        *err = "data 段 offset 不是 i32.const";
                        return false;
                    }
                    int32_t offset = 0;
                    if(!read_s32(b, end, &p, &offset) || p >= end || b[p++] != 0x0b)
                    {
                        *err = "data 段 offset 表达式损坏";
                        return false;
                    }
                    if(offset < 0) { *err = "data 段 offset 为负"; return false; }
                    seg.offset = static_cast<uint32_t>(offset);
                }
                else if(flags == 1)
                {
                    seg.offset = 0;
                }
                else
                {
                    *err = "未知 data 段 flags";
                    return false;
                }
                uint32_t n = 0;
                if(!read_u32(b, end, &p, &n) || n > end - p)
                {
                    *err = "data 段字节长度损坏";
                    return false;
                }
                seg.bytes.assign(b + p, b + p + n);
                p += n;
                if(flags == 0 || flags == 2) out->push_back(std::move(seg));
            }
        }
        pos = end;
    }
    return true;
}

import_desc* ensure_import_desc(const import_spec& spec, std::string* err)
{
    std::string key = spec.module_name + std::string(1, '\x1f') + spec.name;
    auto it = g_imports.find(key);
    if(it != g_imports.end())
    {
        import_desc* d = it->second;
        if(spec.kind != d->kind)
        {
            *err = "同名导入的 kind 不一致：" + key;
            return nullptr;
        }
        if(spec.kind == WASM_IMPORT_EXPORT_KIND_FUNC &&
           (spec.params != d->params || spec.results != d->results))
        {
            *err = "同名导入的签名不一致：" + key;
            return nullptr;
        }
        if(spec.kind == WASM_IMPORT_EXPORT_KIND_GLOBAL &&
           (spec.global_kind != d->global_kind ||
            spec.global_mutable != d->global_mutable))
        {
            *err = "同名 global 导入的类型不一致：" + key;
            return nullptr;
        }
        return d;
    }
    import_desc* d = new import_desc();
    d->module_name = spec.module_name;
    d->name = spec.name;
    d->kind = spec.kind;
    d->params = spec.params;
    d->results = spec.results;
    d->min_count = spec.min_count;
    d->max_count = spec.max_count;
    d->has_max = spec.has_max;
    d->shared = spec.shared;
    d->global_kind = spec.global_kind;
    d->global_mutable = spec.global_mutable;
    if(spec.kind == WASM_IMPORT_EXPORT_KIND_FUNC)
    {
        if(!make_signature(d->params, d->results, &d->signature))
        {
            delete d;
            *err = "不支持的导入函数签名：" + key;
            return nullptr;
        }
    }
    g_imports[key] = d;
    return d;
}

bool register_import_desc(import_desc* d, std::string* err)
{
    if(d->kind != WASM_IMPORT_EXPORT_KIND_FUNC) return true;
    if(d->registered) return true;
    NativeSymbol* sym = new NativeSymbol[1];
    sym[0].symbol = d->name.c_str();
    sym[0].func_ptr = reinterpret_cast<void*>(js_import_trampoline);
    sym[0].signature = d->signature.c_str();
    sym[0].attachment = d;
    if(!wasm_runtime_register_natives_raw(d->module_name.c_str(), sym, 1))
    {
        delete[] sym;
        *err = "注册导入函数失败：" + d->module_name + "." + d->name;
        return false;
    }
    d->registered = true;
    return true;
}

bool collect_imports(module_box* box, std::vector<import_spec>& specs, std::string* err)
{
    uint32_t func_idx = 0, table_idx = 0, memory_idx = 0, global_idx = 0;
    for(const import_spec& spec : specs)
    {
        std::string key = spec.module_name + std::string(1, '\x1f') + spec.name;
        auto it = g_imports.find(key);
        if(it == g_imports.end())
        {
            *err = "导入描述未准备：" + key;
            return false;
        }
        import_desc* d = it->second;
        switch(spec.kind)
        {
            case WASM_IMPORT_EXPORT_KIND_FUNC:   d->kind_index = func_idx++; break;
            case WASM_IMPORT_EXPORT_KIND_TABLE:  d->kind_index = table_idx++; break;
            case WASM_IMPORT_EXPORT_KIND_MEMORY: d->kind_index = memory_idx++; break;
            case WASM_IMPORT_EXPORT_KIND_GLOBAL: d->kind_index = global_idx++; break;
            default: *err = "未知导入 kind"; return false;
        }
        box->imports.push_back(d);
    }
    return true;
}

bool collect_exports(module_box* box, std::string* err)
{
    int32_t n = wasm_runtime_get_export_count(box->module);
    if(n < 0) { *err = "读取导出表失败"; return false; }
    for(int32_t i = 0; i < n; i++)
    {
        wasm_export_t ex{};
        wasm_runtime_get_export_type(box->module, i, &ex);
        export_desc d;
        d.name = ex.name ? ex.name : "";
        d.kind = ex.kind;
        if(ex.kind == WASM_IMPORT_EXPORT_KIND_FUNC)
        {
            for(uint32_t p = 0; p < wasm_func_type_get_param_count(ex.u.func_type); p++)
                d.params.push_back(wasm_func_type_get_param_valkind(ex.u.func_type, p));
            for(uint32_t r = 0; r < wasm_func_type_get_result_count(ex.u.func_type); r++)
                d.results.push_back(wasm_func_type_get_result_valkind(ex.u.func_type, r));
        }
        else if(ex.kind == WASM_IMPORT_EXPORT_KIND_GLOBAL)
        {
            d.global_kind = wasm_global_type_get_valkind(ex.u.global_type);
            d.global_mutable = wasm_global_type_get_mutable(ex.u.global_type);
        }
        box->exports.push_back(std::move(d));
    }
    return true;
}

/* ------------------------------------------------------------------ 编译模块 */

JSValue compile_bytes(JSContext* ctx, JSValueConst input, std::string* err)
{
    std::vector<uint8_t> bytes;
    if(!get_bytes(ctx, input, &bytes, err)) return JS_EXCEPTION;
    if(bytes.empty())
    {
        *err = "wasm 模块为空";
        return JS_EXCEPTION;
    }
    uint32_t size = static_cast<uint32_t>(bytes.size());

    // Scan it pre-scan first, register the native to WAMR, then load...
    // WAMR The link will be tried at the load stage and the late-registered module will become unlinked.
    // 先按 wasm 二进制预扫描导入，把 native 注册到 WAMR，再 load——
    // WAMR 在 load 阶段就会尝试 link，晚注册的模块会变成 unlinked。
    std::vector<import_spec> specs;
    std::vector<uint32_t> func_type_indices;
    if(!parse_import_section(bytes.data(), bytes.size(), &specs, &func_type_indices, err))
        return JS_EXCEPTION;
    for(const import_spec& spec : specs)
    {
        import_desc* d = ensure_import_desc(spec, err);
        if(!d || !register_import_desc(d, err)) return JS_EXCEPTION;
    }

    uint8_t* copy = new uint8_t[size];
    std::memcpy(copy, bytes.data(), size);

    char wamr_err[256] = {0};
    wasm_module_t module = wasm_runtime_load(copy, size, wamr_err, sizeof(wamr_err));
    if(!module)
    {
        delete[] copy;
        *err = std::string("WAMR: ") + (wamr_err[0] ? wamr_err : "load 失败");
        return JS_EXCEPTION;
    }

    module_box* box = new module_box();
    box->bytes = copy;
    box->size = size;
    box->module = module;
    box->func_type_indices = std::move(func_type_indices);

    if(!parse_data_segments(bytes.data(), bytes.size(), &box->data_segments, err))
    {
        free_module_box(box);
        return JS_EXCEPTION;
    }

    // WAMR 2.4.5 The import of memory/tables is only an internal module name; the non-functional import is changed to
    // After an env it'll be assigned by its own choices. Global also needs an instantiate before writing a link value.
    // This step is done in instantiate_module.
    // WAMR 2.4.5 对 memory/table 导入只认内置模块名；把非函数导入改成
    // env 后它会按 limits 自己分配。global 还需要 instantiate 前写入链接值，
    // 这一步在 instantiate_module 里做。
    if(!miniwasm_prepare_imports(module))
    {
        free_module_box(box);
        *err = "WAMR: 准备导入表失败";
        return JS_EXCEPTION;
    }

    if(!collect_imports(box, specs, err) || !collect_exports(box, err))
    {
        free_module_box(box);
        return JS_EXCEPTION;
    }

    JSValue obj = JS_NewObjectClass(ctx, g_module_class);
    if(JS_IsException(obj))
    {
        free_module_box(box);
        *err = "创建 Module 对象失败";
        return JS_EXCEPTION;
    }
    JS_SetOpaque(obj, box);
    return obj;
}

/* ------------------------------------------------------------------ 类型转换 */

int32_t js_to_wasm_result(wasm_valkind_t kind, JSContext* ctx, JSValueConst ret, uint64_t* args)
{
    switch(kind)
    {
        case WASM_I32:
        {
            int32_t v = 0;
            if(JS_ToInt32(ctx, &v, ret) < 0) return -1;
            args[0] = static_cast<uint32_t>(v);
            return 0;
        }
        case WASM_I64:
        {
            int64_t v = 0;
            if(JS_ToInt64Ext(ctx, &v, ret) < 0) return -1;
            args[0] = static_cast<uint64_t>(v);
            return 0;
        }
        case WASM_F32:
        {
            double d = 0;
            if(JS_ToFloat64(ctx, &d, ret) < 0) return -1;
            float f = static_cast<float>(d);
            uint32_t bits = 0;
            std::memcpy(&bits, &f, sizeof(bits));
            args[0] = bits;
            return 0;
        }
        case WASM_F64:
        {
            double d = 0;
            if(JS_ToFloat64(ctx, &d, ret) < 0) return -1;
            std::memcpy(args, &d, sizeof(d));
            return 0;
        }
        default:
            return -1;
    }
}

JSValue wasm_to_js(wasm_valkind_t kind, JSContext* ctx, const uint64_t* args)
{
    switch(kind)
    {
        case WASM_I32: return JS_NewInt32(ctx, static_cast<int32_t>(args[0]));
        case WASM_I64: return JS_NewBigInt64(ctx, static_cast<int64_t>(args[0]));
        case WASM_F32:
        {
            uint32_t bits = static_cast<uint32_t>(args[0]);
            float f = 0;
            std::memcpy(&f, &bits, sizeof(f));
            return JS_NewFloat64(ctx, static_cast<double>(f));
        }
        case WASM_F64:
        {
            double d = 0;
            std::memcpy(&d, args, sizeof(d));
            return JS_NewFloat64(ctx, d);
        }
        default: return JS_UNDEFINED;
    }
}

}  // namespace

// The real import callback
// 真正的导入回调
extern "C" void js_import_trampoline(wasm_exec_env_t exec_env, uint64_t* args)
{
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    instance_box* box = find_instance(inst);
    if(!box || !box->ctx) return;
    import_desc* d = static_cast<import_desc*>(wasm_runtime_get_function_attachment(exec_env));
    if(!d) return;
    auto it = box->bindings.find(d);
    if(it == box->bindings.end()) return;

    JSContext* ctx = box->ctx;
    std::vector<JSValue> argv(d->params.size());
    uint32_t idx = 0;
    for(size_t i = 0; i < d->params.size(); i++)
    {
        switch(d->params[i])
        {
            case WASM_I32:
                argv[i] = JS_NewInt32(ctx, static_cast<int32_t>(static_cast<uint32_t>(args[idx++])));
                break;
            case WASM_I64:
                argv[i] = JS_NewBigInt64(ctx, static_cast<int64_t>(args[idx++]));
                break;
            case WASM_F32:
            {
                float f = 0;
                uint32_t u = static_cast<uint32_t>(args[idx++]);
                std::memcpy(&f, &u, sizeof(f));
                argv[i] = JS_NewFloat64(ctx, static_cast<double>(f));
                break;
            }
            case WASM_F64:
            {
                double v = 0;
                std::memcpy(&v, &args[idx], sizeof(v));
                idx += 1;
                argv[i] = JS_NewFloat64(ctx, v);
                break;
            }
            default: argv[i] = JS_UNDEFINED; break;
        }
    }

    JSValue ret = JS_Call(ctx, it->second, JS_UNDEFINED, static_cast<int>(argv.size()),
                          argv.empty() ? nullptr : argv.data());
    for(JSValue& v : argv) JS_FreeValue(ctx, v);

    if(JS_IsException(ret))
    {
        JSValue ex = JS_GetException(ctx);
        const char* s = JS_ToCString(ctx, ex);
        if(box->inst) wasm_runtime_set_exception(box->inst, s ? s : "JS 导入函数抛出异常");
        if(s) JS_FreeCString(ctx, s);
        JS_FreeValue(ctx, ex);
        return;
    }

    if(!d->results.empty() && box->inst)
    {
        if(js_to_wasm_result(d->results[0], ctx, ret, args) < 0)
        {
            JSValue ex = JS_GetException(ctx);
            const char* s = JS_ToCString(ctx, ex);
            wasm_runtime_set_exception(box->inst, s ? s : "导入函数返回值转换失败");
            if(s) JS_FreeCString(ctx, s);
            JS_FreeValue(ctx, ex);
        }
    }
    JS_FreeValue(ctx, ret);
}

namespace {

/* ------------------------------------------------------------------ 导出函数 */

JSValue build_exports(JSContext* ctx, JSValueConst instance_obj, instance_box* box);

module_box* module_of(JSValueConst value)
{
    return static_cast<module_box*>(JS_GetOpaque(value, g_module_class));
}

instance_box* instance_of(JSValueConst value)
{
    return static_cast<instance_box*>(JS_GetOpaque(value, g_instance_class));
}

memory_box* memory_of(JSValueConst value)
{
    return static_cast<memory_box*>(JS_GetOpaque(value, g_memory_class));
}

JSValue wasm_export_call(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic,
                         JSValueConst* data)
{
    if(!data || JS_IsUndefined(data[0])) return throw_error(ctx, "RuntimeError", "坏的导出函数");
    instance_box* box = instance_of(data[0]);
    if(!box || !box->inst) return throw_error(ctx, "RuntimeError", "实例已销毁");
    module_box* mod = module_of(box->module_obj);
    if(!mod || magic < 0 || static_cast<size_t>(magic) >= mod->exports.size())
        return throw_error(ctx, "RuntimeError", "导出函数越界");
    const export_desc& d = mod->exports[static_cast<size_t>(magic)];
    if(d.kind != WASM_IMPORT_EXPORT_KIND_FUNC)
        return throw_error(ctx, "RuntimeError", "导出项不是函数");

    wasm_function_inst_t fn = wasm_runtime_lookup_function(box->inst, d.name.c_str());
    if(!fn) return throw_error(ctx, "RuntimeError", "找不到导出函数 " + d.name);

    std::vector<wasm_val_t> args(d.params.size());
    for(size_t i = 0; i < d.params.size(); i++)
    {
        if(static_cast<int>(i) >= argc)
            return throw_error(ctx, "TypeError", d.name + " 参数不足");
        wasm_val_t& v = args[i];
        v.kind = d.params[i];
        switch(v.kind)
        {
            case WASM_I32:
            {
                int32_t n = 0;
                if(JS_ToInt32(ctx, &n, argv[i]) < 0) return JS_EXCEPTION;
                v.of.i32 = n;
                break;
            }
            case WASM_I64:
            {
                int64_t n = 0;
                if(JS_ToInt64Ext(ctx, &n, argv[i]) < 0) return JS_EXCEPTION;
                v.of.i64 = n;
                break;
            }
            case WASM_F32:
            {
                double n = 0;
                if(JS_ToFloat64(ctx, &n, argv[i]) < 0) return JS_EXCEPTION;
                v.of.f32 = static_cast<float>(n);
                break;
            }
            case WASM_F64:
            {
                double n = 0;
                if(JS_ToFloat64(ctx, &n, argv[i]) < 0) return JS_EXCEPTION;
                v.of.f64 = n;
                break;
            }
            default:
                return throw_error(ctx, "TypeError", "不支持的参数类型");
        }
    }

    std::vector<wasm_val_t> results(d.results.size());
    for(size_t i = 0; i < results.size(); i++) results[i].kind = d.results[i];
    if(!wasm_runtime_call_wasm_a(box->env, fn, static_cast<uint32_t>(results.size()),
                                 results.empty() ? nullptr : results.data(),
                                 static_cast<uint32_t>(args.size()),
                                 args.empty() ? nullptr : args.data()))
    {
        const char* ex = wasm_runtime_get_exception(box->inst);
        std::string msg = ex && ex[0] ? ex : "wasm 执行失败";
        if(ex) wasm_runtime_clear_exception(box->inst);
        return throw_error(ctx, "RuntimeError", msg);
    }

    if(results.empty()) return JS_UNDEFINED;
    if(results.size() == 1)
    {
        uint64_t bits[2] = {0, 0};
        switch(results[0].kind)
        {
            case WASM_I32: bits[0] = static_cast<uint32_t>(results[0].of.i32); break;
            case WASM_I64: bits[0] = static_cast<uint64_t>(results[0].of.i64); break;
            case WASM_F32:
            {
                float f = results[0].of.f32;
                uint32_t u = 0;
                std::memcpy(&u, &f, sizeof(u));
                bits[0] = u;
                break;
            }
            case WASM_F64: std::memcpy(bits, &results[0].of.f64, sizeof(double)); break;
            default: return JS_UNDEFINED;
        }
        return wasm_to_js(results[0].kind, ctx, bits);
    }

    JSValue arr = JS_NewArray(ctx);
    for(size_t i = 0; i < results.size(); i++)
    {
        uint64_t bits[2] = {0, 0};
        switch(results[i].kind)
        {
            case WASM_I32: bits[0] = static_cast<uint32_t>(results[i].of.i32); break;
            case WASM_I64: bits[0] = static_cast<uint64_t>(results[i].of.i64); break;
            case WASM_F32:
            {
                float f = results[i].of.f32;
                uint32_t u = 0;
                std::memcpy(&u, &f, sizeof(u));
                bits[0] = u;
                break;
            }
            case WASM_F64: std::memcpy(bits, &results[i].of.f64, sizeof(double)); break;
            default: continue;
        }
        JS_SetPropertyUint32(ctx, arr, static_cast<uint32_t>(i),
                             wasm_to_js(results[i].kind, ctx, bits));
    }
    return arr;
}

/* ------------------------------------------------------------------ Memory */

bool memory_info(memory_box* mb, uint8_t** base, size_t* len, uint32_t* pages,
                 uint32_t* max_pages)
{
    if(mb->mem)
    {
        uint8_t* p = static_cast<uint8_t*>(wasm_memory_get_base_address(mb->mem));
        size_t page_count = wasm_memory_get_cur_page_count(mb->mem);
        size_t bpp = wasm_memory_get_bytes_per_page(mb->mem);
        *base = p;
        *len = page_count * bpp;
        *pages = static_cast<uint32_t>(page_count);
        *max_pages = static_cast<uint32_t>(wasm_memory_get_max_page_count(mb->mem));
        return true;
    }
    if(mb->own_data)
    {
        *base = mb->own_data;
        *len = static_cast<size_t>(mb->own_pages) * 65536u;
        *pages = mb->own_pages;
        *max_pages = mb->own_max_pages;
        return true;
    }
    return false;
}

JSValue memory_buffer_get(JSContext* ctx, JSValueConst this_val)
{
    memory_box* mb = memory_of(this_val);
    if(!mb) return throw_error(ctx, "TypeError", "不是 WebAssembly.Memory");
    if(!JS_IsUndefined(mb->buffer)) return JS_DupValue(ctx, mb->buffer);

    uint8_t* base = nullptr;
    size_t len = 0;
    uint32_t pages = 0, max_pages = 0;
    if(!memory_info(mb, &base, &len, &pages, &max_pages) || !base)
        return throw_error(ctx, "RuntimeError", "内存没有后备存储");
    (void) pages; (void) max_pages;

    JSValue buffer = JS_NewArrayBuffer(ctx, base, len, 0, nullptr, nullptr, false);
    if(JS_IsException(buffer)) return buffer;
    mb->buffer = JS_DupValue(ctx, buffer);
    return buffer;
}

JSValue memory_grow(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    memory_box* mb = memory_of(this_val);
    if(!mb) return throw_error(ctx, "TypeError", "不是 WebAssembly.Memory");
    uint32_t delta = 0;
    if(argc < 1 || JS_ToUint32(ctx, &delta, argv[0]) < 0)
        return throw_error(ctx, "TypeError", "grow 需要页数");

    uint32_t old = 0;
    if(mb->mem)
    {
        old = static_cast<uint32_t>(wasm_memory_get_cur_page_count(mb->mem));
        if(!wasm_memory_enlarge(mb->mem, delta)) return JS_NewInt32(ctx, -1);
    }
    else
    {
        old = mb->own_pages;
        uint64_t next = static_cast<uint64_t>(old) + delta;
        if(next > mb->own_max_pages) return JS_NewInt32(ctx, -1);
        uint8_t* p = static_cast<uint8_t*>(std::realloc(mb->own_data,
                                                        static_cast<size_t>(next) * 65536u));
        if(!p && next != 0) return JS_NewInt32(ctx, -1);
        if(next > old)
            std::memset(p + static_cast<size_t>(old) * 65536u, 0,
                        static_cast<size_t>(next - old) * 65536u);
        mb->own_data = p;
        mb->own_pages = static_cast<uint32_t>(next);
    }

    // Browser syntax: the old buffer after the grow is detach, next time take buffer get a new view.
    // 浏览器语义：grow 之后旧 buffer 被 detach，下次取 buffer 得到新视图。
    if(!JS_IsUndefined(mb->buffer))
    {
        JS_DetachArrayBuffer(ctx, mb->buffer);
        JS_FreeValue(ctx, mb->buffer);
        mb->buffer = JS_UNDEFINED;
    }
    return JS_NewInt64(ctx, static_cast<int64_t>(old));
}

/* ------------------------------------------------------------------ Table */

table_box* table_of(JSValueConst value)
{
    return static_cast<table_box*>(JS_GetOpaque(value, g_table_class));
}

global_box* global_of(JSValueConst value)
{
    return static_cast<global_box*>(JS_GetOpaque(value, g_global_class));
}

JSValue table_length_get(JSContext* ctx, JSValueConst this_val)
{
    table_box* tb = table_of(this_val);
    if(!tb) return throw_error(ctx, "TypeError", "不是 WebAssembly.Table");
    uint32_t n = tb->bound ? tb->view.cur_size : static_cast<uint32_t>(tb->elems.size());
    return JS_NewUint32(ctx, n);
}

JSValue table_get(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    table_box* tb = table_of(this_val);
    if(!tb) return throw_error(ctx, "TypeError", "不是 WebAssembly.Table");
    uint32_t idx = 0;
    if(argc < 1 || JS_ToUint32(ctx, &idx, argv[0]) < 0)
        return throw_error(ctx, "TypeError", "get 需要索引");
    if(tb->bound)
    {
        if(!tb->view.elems || idx >= tb->view.cur_size) return JS_NULL;
#if defined(WASM_ENABLE_GC) && WASM_ENABLE_GC != 0
        void* v = static_cast<void**>(tb->view.elems)[idx];
        if(!v) return JS_NULL;
        uint32_t fidx = wasm_func_obj_get_func_idx_bound((wasm_func_obj_t)v);
#else
        uintptr_t v = static_cast<uintptr_t*>(tb->view.elems)[idx];
        if(v == static_cast<uintptr_t>(NULL_REF_VALUE)) return JS_NULL;
        uint32_t fidx = static_cast<uint32_t>(v);
#endif
        instance_box* box = instance_of(tb->owner_obj);
        if(box)
        {
            auto it = box->func_wrappers.find(fidx);
            if(it != box->func_wrappers.end()) return JS_DupValue(ctx, it->second);
        }
        return JS_NULL;
    }
    if(idx >= tb->elems.size()) return JS_NULL;
    return JS_DupValue(ctx, tb->elems[idx]);
}

JSValue table_set(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    table_box* tb = table_of(this_val);
    if(!tb) return throw_error(ctx, "TypeError", "不是 WebAssembly.Table");
    uint32_t idx = 0;
    if(argc < 2 || JS_ToUint32(ctx, &idx, argv[0]) < 0)
        return throw_error(ctx, "TypeError", "set 需要索引和值");

    if(tb->bound)
    {
        if(!tb->view.elems || idx >= tb->view.cur_size)
            return throw_error(ctx, "RangeError", "table.set 越界");
#if defined(WASM_ENABLE_GC) && WASM_ENABLE_GC != 0
        if(JS_IsNull(argv[1]) || JS_IsUndefined(argv[1]))
        {
            static_cast<void**>(tb->view.elems)[idx] = nullptr;
            return JS_UNDEFINED;
        }
        JSValue fi = JS_GetPropertyStr(ctx, argv[1], "__wasm_func_index");
        if(JS_IsException(fi)) return fi;
        int32_t n = -1;
        if(JS_ToInt32(ctx, &n, fi) < 0 || n < 0)
        {
            JS_FreeValue(ctx, fi);
            return throw_error(ctx, "TypeError",
                               "WAMR table 只接受本模块的导出函数或 null");
        }
        JS_FreeValue(ctx, fi);
        instance_box* box = instance_of(tb->owner_obj);
        module_box* mod = box ? module_of(box->module_obj) : nullptr;
        if(!mod || static_cast<uint32_t>(n) >= mod->func_type_indices.size() ||
           !box->env)
            return throw_error(ctx, "TypeError", "table.set 找不到函数类型");
        wasm_func_obj_t obj = wasm_func_obj_new_with_typeidx(
            box->env, mod->func_type_indices[static_cast<uint32_t>(n)],
            static_cast<uint32_t>(n));
        if(!obj) return throw_error(ctx, "RuntimeError", "table.set 创建函数引用失败");
        static_cast<void**>(tb->view.elems)[idx] = obj;
        return JS_UNDEFINED;
#else
        uintptr_t v = static_cast<uintptr_t>(NULL_REF_VALUE);
        if(!JS_IsNull(argv[1]) && !JS_IsUndefined(argv[1]))
        {
            JSValue fi = JS_GetPropertyStr(ctx, argv[1], "__wasm_func_index");
            if(JS_IsException(fi)) return fi;
            int32_t n = -1;
            if(JS_ToInt32(ctx, &n, fi) < 0 || n < 0)
            {
                JS_FreeValue(ctx, fi);
                return throw_error(ctx, "TypeError",
                                   "WAMR table 只接受本模块的导出函数或 null");
            }
            JS_FreeValue(ctx, fi);
            v = static_cast<uintptr_t>(static_cast<uint32_t>(n));
        }
        static_cast<uintptr_t*>(tb->view.elems)[idx] = v;
        return JS_UNDEFINED;
#endif
    }

    if(idx >= tb->elems.size()) return throw_error(ctx, "RangeError", "table.set 越界");
    if(!JS_IsNull(argv[1]) && !JS_IsUndefined(argv[1]) && !JS_IsFunction(ctx, argv[1]))
        return throw_error(ctx, "TypeError", "table.set 只接受函数或 null");
    JS_FreeValue(ctx, tb->elems[idx]);
    tb->elems[idx] = JS_DupValue(ctx, argv[1]);
    return JS_UNDEFINED;
}

JSValue table_grow(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    table_box* tb = table_of(this_val);
    if(!tb) return throw_error(ctx, "TypeError", "不是 WebAssembly.Table");
    if(tb->bound)
        return throw_error(ctx, "Error", "WAMR 导入/导出 table 的 grow 暂不支持");
    uint32_t delta = 0;
    if(argc < 1 || JS_ToUint32(ctx, &delta, argv[0]) < 0)
        return throw_error(ctx, "TypeError", "grow 需要元素个数");
    uint32_t old = static_cast<uint32_t>(tb->elems.size());
    uint64_t next = static_cast<uint64_t>(old) + delta;
    if(tb->has_max && next > tb->max_size) return JS_NewInt32(ctx, -1);
    if(next > 1000000u) return JS_NewInt32(ctx, -1);
    tb->elems.resize(static_cast<size_t>(next), JS_NULL);
    if(argc > 1 && !JS_IsUndefined(argv[1]))
    {
        for(uint32_t i = old; i < next; i++)
        {
            JS_FreeValue(ctx, tb->elems[i]);
            tb->elems[i] = JS_DupValue(ctx, argv[1]);
        }
    }
    return JS_NewInt64(ctx, static_cast<int64_t>(old));
}

/* ------------------------------------------------------------------ Global */

JSValue global_value_get(JSContext* ctx, JSValueConst this_val)
{
    global_box* gb = global_of(this_val);
    if(!gb) return throw_error(ctx, "TypeError", "不是 WebAssembly.Global");
    if(!gb->bound) return JS_DupValue(ctx, gb->value);
    if(!gb->data) return throw_error(ctx, "RuntimeError", "global 没有后备存储");
    switch(gb->kind)
    {
        case WASM_I32: return JS_NewInt32(ctx, *static_cast<int32_t*>(gb->data));
        case WASM_I64: return JS_NewBigInt64(ctx, *static_cast<int64_t*>(gb->data));
        case WASM_F32: return JS_NewFloat64(ctx, *static_cast<float*>(gb->data));
        case WASM_F64: return JS_NewFloat64(ctx, *static_cast<double*>(gb->data));
        default: return throw_error(ctx, "TypeError", "不支持的 global 类型");
    }
}

JSValue global_value_set(JSContext* ctx, JSValueConst this_val, JSValueConst val)
{
    global_box* gb = global_of(this_val);
    if(!gb) return throw_error(ctx, "TypeError", "不是 WebAssembly.Global");
    if(!gb->mutable_)
        return throw_error(ctx, "TypeError", "不可变 Global 不能赋值");
    if(!gb->bound)
    {
        JS_FreeValue(ctx, gb->value);
        gb->value = JS_DupValue(ctx, val);
        return JS_UNDEFINED;
    }
    if(!gb->data) return throw_error(ctx, "RuntimeError", "global 没有后备存储");
    switch(gb->kind)
    {
        case WASM_I32:
        {
            int32_t n = 0;
            if(JS_ToInt32(ctx, &n, val) < 0) return JS_EXCEPTION;
            *static_cast<int32_t*>(gb->data) = n;
            break;
        }
        case WASM_I64:
        {
            int64_t n = 0;
            if(JS_ToInt64Ext(ctx, &n, val) < 0) return JS_EXCEPTION;
            *static_cast<int64_t*>(gb->data) = n;
            break;
        }
        case WASM_F32:
        {
            double n = 0;
            if(JS_ToFloat64(ctx, &n, val) < 0) return JS_EXCEPTION;
            *static_cast<float*>(gb->data) = static_cast<float>(n);
            break;
        }
        case WASM_F64:
        {
            double n = 0;
            if(JS_ToFloat64(ctx, &n, val) < 0) return JS_EXCEPTION;
            *static_cast<double*>(gb->data) = n;
            break;
        }
        default: return throw_error(ctx, "TypeError", "不支持的 global 类型");
    }
    return JS_UNDEFINED;
}

JSValue global_value_of(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    return global_value_get(ctx, this_val);
}

/* ------------------------------------------------------------------ 包装对象 */

template<class F>
JSCFunction* cfunc_cast(F f)
{
    return reinterpret_cast<JSCFunction*>(f);
}

JSValue attach_memory_object(JSContext* ctx, memory_box* mb)
{
    JSValue mem = JS_NewObjectClass(ctx, g_memory_class);
    if(JS_IsException(mem)) { delete mb; return mem; }
    JS_SetOpaque(mem, mb);

    JSValue getter = JS_NewCFunction2(ctx, cfunc_cast(memory_buffer_get), "buffer", 0,
                                      JS_CFUNC_getter, 0);
    if(JS_IsException(getter)) { JS_FreeValue(ctx, mem); return getter; }
    JSAtom atom = JS_NewAtom(ctx, "buffer");
    JS_DefinePropertyGetSet(ctx, mem, atom, getter, JS_UNDEFINED,
                            JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE);
    JS_FreeAtom(ctx, atom);

    JSValue grow = JS_NewCFunction2(ctx, memory_grow, "grow", 1,
                                    JS_CFUNC_generic, 0);
    if(JS_IsException(grow)) { JS_FreeValue(ctx, mem); return grow; }
    JS_SetPropertyStr(ctx, mem, "grow", grow);
    return mem;
}

JSValue attach_table_object(JSContext* ctx, table_box* tb)
{
    JSValue obj = JS_NewObjectClass(ctx, g_table_class);
    if(JS_IsException(obj)) { delete tb; return obj; }
    JS_SetOpaque(obj, tb);

    JSValue len = JS_NewCFunction2(ctx, cfunc_cast(table_length_get), "length", 0,
                                   JS_CFUNC_getter, 0);
    if(JS_IsException(len)) { JS_FreeValue(ctx, obj); return len; }
    JSAtom atom = JS_NewAtom(ctx, "length");
    JS_DefinePropertyGetSet(ctx, obj, atom, len, JS_UNDEFINED,
                            JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE);
    JS_FreeAtom(ctx, atom);

    JS_SetPropertyStr(ctx, obj, "get",
                      JS_NewCFunction2(ctx, table_get, "get", 1, JS_CFUNC_generic, 0));
    JS_SetPropertyStr(ctx, obj, "set",
                      JS_NewCFunction2(ctx, table_set, "set", 2, JS_CFUNC_generic, 0));
    JS_SetPropertyStr(ctx, obj, "grow",
                      JS_NewCFunction2(ctx, table_grow, "grow", 1, JS_CFUNC_generic, 0));
    return obj;
}

JSValue attach_global_object(JSContext* ctx, global_box* gb)
{
    JSValue obj = JS_NewObjectClass(ctx, g_global_class);
    if(JS_IsException(obj)) { delete gb; return obj; }
    JS_SetOpaque(obj, gb);

    JSValue getter = JS_NewCFunction2(ctx, cfunc_cast(global_value_get), "value", 0,
                                      JS_CFUNC_getter, 0);
    if(JS_IsException(getter)) { JS_FreeValue(ctx, obj); return getter; }
    JSValue setter = JS_NewCFunction2(ctx, cfunc_cast(global_value_set), "value", 1,
                                      JS_CFUNC_setter, 0);
    if(JS_IsException(setter)) { JS_FreeValue(ctx, getter); JS_FreeValue(ctx, obj); return setter; }
    JSAtom atom = JS_NewAtom(ctx, "value");
    JS_DefinePropertyGetSet(ctx, obj, atom, getter, setter,
                            JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE);
    JS_FreeAtom(ctx, atom);
    JS_SetPropertyStr(ctx, obj, "valueOf",
                      JS_NewCFunction2(ctx, global_value_of, "valueOf", 0,
                                       JS_CFUNC_generic, 0));
    return obj;
}

/* ------------------------------------------------------------------ 导入绑定 */

bool import_value_to_wasm(JSContext* ctx, wasm_valkind_t kind, JSValueConst value,
                          wasm_val_t* out)
{
    out->kind = kind;
    switch(kind)
    {
        case WASM_I32:
        {
            int32_t n = 0;
            if(JS_ToInt32(ctx, &n, value) < 0) return false;
            out->of.i32 = n;
            return true;
        }
        case WASM_I64:
        {
            int64_t n = 0;
            if(JS_ToInt64Ext(ctx, &n, value) < 0) return false;
            out->of.i64 = n;
            return true;
        }
        case WASM_F32:
        {
            double n = 0;
            if(JS_ToFloat64(ctx, &n, value) < 0) return false;
            out->of.f32 = static_cast<float>(n);
            return true;
        }
        case WASM_F64:
        {
            double n = 0;
            if(JS_ToFloat64(ctx, &n, value) < 0) return false;
            out->of.f64 = n;
            return true;
        }
        default: return false;
    }
}

bool bind_import_memory(JSContext* ctx, JSValueConst instance_obj, instance_box* box,
                        import_desc* d, memory_box* mb, std::string* err)
{
    uint32_t pages = mb->mem ? static_cast<uint32_t>(wasm_memory_get_cur_page_count(mb->mem))
                             : mb->own_pages;
    uint32_t max_pages = mb->mem ? static_cast<uint32_t>(wasm_memory_get_max_page_count(mb->mem))
                                 : mb->own_max_pages;
    if(pages < d->min_count)
    {
        *err = "导入 memory 的 initial 太小：" + d->name;
        return false;
    }
    if(d->has_max && max_pages > d->max_count)
    {
        *err = "导入 memory 的 maximum 太大：" + d->name;
        return false;
    }
    if(d->shared || mb->shared)
    {
        *err = "共享内存（shared）没有启用：" + d->name;
        return false;
    }

    wasm_memory_inst_t mem = wasm_runtime_get_memory(box->inst, d->kind_index);
    if(!mem)
    {
        *err = "WAMR 没有分配的导入 memory：" + d->name;
        return false;
    }

    size_t target_pages = wasm_memory_get_cur_page_count(mem);
    size_t target_bytes = target_pages * wasm_memory_get_bytes_per_page(mem);
    if(pages > target_pages)
    {
        if(!wasm_memory_enlarge(mem, pages - static_cast<uint32_t>(target_pages)))
        {
            *err = "导入 memory 扩容到 JS 页数失败：" + d->name;
            return false;
        }
        target_pages = wasm_memory_get_cur_page_count(mem);
        target_bytes = target_pages * wasm_memory_get_bytes_per_page(mem);
    }

    if(mb->own_data)
    {
        uint8_t* base = static_cast<uint8_t*>(wasm_memory_get_base_address(mem));
        size_t copy = static_cast<size_t>(mb->own_pages) * 65536u;
        if(copy > target_bytes) copy = target_bytes;
        if(base && copy) std::memcpy(base, mb->own_data, copy);
        if(!JS_IsUndefined(mb->buffer))
        {
            JS_DetachArrayBuffer(ctx, mb->buffer);
            JS_FreeValue(ctx, mb->buffer);
            mb->buffer = JS_UNDEFINED;
        }
        std::free(mb->own_data);
        mb->own_data = nullptr;
        mb->own_pages = 0;
    }

    // WAMR Instantiate has written the data segment into its own import memory; host memory
    // The late copy will cover these bytes, so replay them by the active data segment of the module.
    // WAMR instantiate 时已经把 data 段写进它自己的导入 memory；宿主内存
    // 后拷贝会覆盖这些字节，所以按模块的主动 data 段再重放一次。
    module_box* mod = module_of(box->module_obj);
    uint8_t* target_base = static_cast<uint8_t*>(wasm_memory_get_base_address(mem));
    if(mod && target_base)
    {
        for(const data_segment& seg : mod->data_segments)
        {
            if(static_cast<size_t>(seg.offset) > target_bytes ||
               seg.bytes.size() > target_bytes - seg.offset)
            {
                *err = "导入 memory 的 data 段越界：" + d->name;
                return false;
            }
            std::memcpy(target_base + seg.offset, seg.bytes.data(), seg.bytes.size());
        }
    }
    if(!JS_IsUndefined(mb->buffer))
    {
        JS_DetachArrayBuffer(ctx, mb->buffer);
        JS_FreeValue(ctx, mb->buffer);
        mb->buffer = JS_UNDEFINED;
    }
    mb->mem = mem;
    JS_FreeValue(ctx, mb->owner_obj);
    mb->owner_obj = JS_DupValue(ctx, instance_obj);
    return true;
}

bool bind_import_table(JSContext* ctx, JSValueConst instance_obj, instance_box* box,
                       import_desc* d, table_box* tb, std::string* err)
{
    if(tb->elems.size() < d->min_count)
    {
        *err = "导入 table 的 initial 太小：" + d->name;
        return false;
    }
    if(d->has_max && tb->max_size > d->max_count)
    {
        *err = "导入 table 的 maximum 太大：" + d->name;
        return false;
    }
    wasm_table_inst_t view{};
    if(!miniwasm_get_instance_table(box->inst, d->kind_index, &view))
    {
        *err = "WAMR 没有分配的导入 table：" + d->name;
        return false;
    }
    tb->view = view;
    tb->bound = true;
    tb->max_size = view.max_size;
    tb->has_max = true;
    JS_FreeValue(ctx, tb->owner_obj);
    tb->owner_obj = JS_DupValue(ctx, instance_obj);
    return true;
}

bool bind_import_global(JSContext* ctx, JSValueConst instance_obj, instance_box* box,
                        import_desc* d, global_box* gb, std::string* err)
{
    if(gb->kind != d->global_kind || gb->mutable_ != d->global_mutable)
    {
        *err = "导入 global 的类型/可变性不匹配：" + d->name;
        return false;
    }
    wasm_global_inst_t gi{};
    if(!miniwasm_get_instance_global(box->inst, d->kind_index, &gi))
    {
        *err = "WAMR 没有分配的导入 global：" + d->name;
        return false;
    }
    gb->data = gi.global_data;
    gb->kind = gi.kind;
    gb->mutable_ = gi.is_mutable;
    gb->bound = true;
    JS_FreeValue(ctx, gb->owner_obj);
    gb->owner_obj = JS_DupValue(ctx, instance_obj);
    return true;
}

bool set_import_global_value(JSContext* ctx, module_box* mod, import_desc* d,
                             global_box* gb, std::string* err)
{
    wasm_val_t value{};
    value.kind = d->global_kind;
    if(gb->bound && gb->data)
    {
        switch(d->global_kind)
        {
            case WASM_I32: value.of.i32 = *static_cast<int32_t*>(gb->data); break;
            case WASM_I64: value.of.i64 = *static_cast<int64_t*>(gb->data); break;
            case WASM_F32: value.of.f32 = *static_cast<float*>(gb->data); break;
            case WASM_F64: value.of.f64 = *static_cast<double*>(gb->data); break;
            default: *err = "不支持的导入 global 类型：" + d->name; return false;
        }
    }
    else if(!import_value_to_wasm(ctx, d->global_kind, gb->value, &value))
    {
        *err = "导入 global 初值转换失败：" + d->name;
        return false;
    }
    if(!miniwasm_set_import_global(mod->module, d->kind_index, &value))
    {
        *err = "写入 WAMR 导入 global 失败：" + d->name;
        return false;
    }
    return true;
}

/* ------------------------------------------------------------------ 实例构建 */

JSValue build_exports(JSContext* ctx, JSValueConst instance_obj, instance_box* box)
{
    module_box* mod = module_of(box->module_obj);
    if(!mod) return throw_error(ctx, "RuntimeError", "实例没有模块");

    JSValue obj = JS_NewObject(ctx);
    if(JS_IsException(obj)) return obj;

    for(size_t i = 0; i < mod->exports.size(); i++)
    {
        const export_desc& d = mod->exports[i];
        if(d.kind == WASM_IMPORT_EXPORT_KIND_FUNC)
        {
            JSValue data = JS_DupValue(ctx, instance_obj);
            JSValue fn = JS_NewCFunctionData2(ctx, wasm_export_call, d.name.c_str(),
                                              static_cast<int>(d.params.size()),
                                              static_cast<int>(i), 1, &data);
            if(JS_IsException(fn))
            {
                JS_FreeValue(ctx, data);
                JS_FreeValue(ctx, obj);
                return fn;
            }
            // Table.get /set needs a stable function index; export functions may not be on table,
            // But it still works.
            // table.get/set 需要一个稳定的函数索引；导出函数可能不在 table，
            // 但记下来仍然有用。
            uint32_t func_index = 0;
            if(miniwasm_get_export_function_index(box->inst, d.name.c_str(), &func_index))
            {
                JS_DefinePropertyValueStr(ctx, fn, "__wasm_func_index",
                                          JS_NewInt32(ctx, static_cast<int32_t>(func_index)),
                                          JS_PROP_CONFIGURABLE);
                box->func_wrappers[func_index] = JS_DupValue(ctx, fn);
            }
            // JS_NewCFunctionData2 Take over the ownership of the Data.
            // JS_NewCFunctionData2 接管 data 的所有权。
            JS_SetPropertyStr(ctx, obj, d.name.c_str(), fn);
        }
        else if(d.kind == WASM_IMPORT_EXPORT_KIND_MEMORY)
        {
            wasm_memory_inst_t mem = wasm_runtime_lookup_memory(box->inst, d.name.c_str());
            if(!mem) continue;
            memory_box* mb = new memory_box();
            mb->ctx = ctx;
            mb->owner_obj = JS_DupValue(ctx, instance_obj);
            mb->name = d.name;
            mb->mem = mem;
            JSValue mem_obj = attach_memory_object(ctx, mb);
            if(JS_IsException(mem_obj))
            {
                JS_FreeValue(ctx, obj);
                return mem_obj;
            }
            JS_SetPropertyStr(ctx, obj, d.name.c_str(), mem_obj);
        }
        else if(d.kind == WASM_IMPORT_EXPORT_KIND_TABLE)
        {
            wasm_table_inst_t view{};
            if(!wasm_runtime_get_export_table_inst(box->inst, d.name.c_str(), &view))
                continue;
            table_box* tb = new table_box();
            tb->ctx = ctx;
            tb->owner_obj = JS_DupValue(ctx, instance_obj);
            tb->name = d.name;
            tb->view = view;
            tb->bound = true;
            tb->max_size = view.max_size;
            tb->has_max = true;
            JSValue table_obj = attach_table_object(ctx, tb);
            if(JS_IsException(table_obj))
            {
                JS_FreeValue(ctx, obj);
                return table_obj;
            }
            JS_SetPropertyStr(ctx, obj, d.name.c_str(), table_obj);
        }
        else if(d.kind == WASM_IMPORT_EXPORT_KIND_GLOBAL)
        {
            wasm_global_inst_t gi{};
            if(!wasm_runtime_get_export_global_inst(box->inst, d.name.c_str(), &gi))
                continue;
            global_box* gb = new global_box();
            gb->ctx = ctx;
            gb->owner_obj = JS_DupValue(ctx, instance_obj);
            gb->name = d.name;
            gb->data = gi.global_data;
            gb->kind = gi.kind;
            gb->mutable_ = gi.is_mutable;
            gb->bound = true;
            JSValue global_obj = attach_global_object(ctx, gb);
            if(JS_IsException(global_obj))
            {
                JS_FreeValue(ctx, obj);
                return global_obj;
            }
            JS_SetPropertyStr(ctx, obj, d.name.c_str(), global_obj);
        }
    }
    return obj;
}

JSValue instantiate_module(JSContext* ctx, JSValueConst module_obj, JSValueConst imports,
                           std::string* err)
{
    module_box* mod = module_of(module_obj);
    if(!mod || !mod->module)
    {
        *err = "参数不是 WebAssembly.Module";
        return JS_EXCEPTION;
    }

    instance_box* box = new instance_box();
    box->ctx = ctx;
    box->module_obj = JS_DupValue(ctx, module_obj);

    JSValue imports_obj = JS_UNDEFINED;
    if(!JS_IsUndefined(imports))
    {
        if(!JS_IsObject(imports))
        {
            free_instance_box(ctx, box);
            *err = "imports 必须是对象";
            return JS_EXCEPTION;
        }
        imports_obj = JS_DupValue(ctx, imports);
    }
    else
    {
        imports_obj = JS_NewObject(ctx);
    }

    for(import_desc* d : mod->imports)
    {
        JSValue ns = JS_GetPropertyStr(ctx, imports_obj, d->module_name.c_str());
        if(JS_IsException(ns))
        {
            JS_FreeValue(ctx, imports_obj);
            free_instance_box(ctx, box);
            *err = "读取 imports 失败";
            return JS_EXCEPTION;
        }
        JSValue value = JS_IsObject(ns) ? JS_GetPropertyStr(ctx, ns, d->name.c_str())
                                        : JS_UNDEFINED;
        JS_FreeValue(ctx, ns);
        if(JS_IsException(value))
        {
            JS_FreeValue(ctx, imports_obj);
            free_instance_box(ctx, box);
            *err = "读取 imports 失败";
            return JS_EXCEPTION;
        }

        bool ok = false;
        if(d->kind == WASM_IMPORT_EXPORT_KIND_FUNC)
            ok = JS_IsFunction(ctx, value);
        else if(d->kind == WASM_IMPORT_EXPORT_KIND_MEMORY)
            ok = memory_of(value) != nullptr;
        else if(d->kind == WASM_IMPORT_EXPORT_KIND_TABLE)
            ok = table_of(value) != nullptr;
        else if(d->kind == WASM_IMPORT_EXPORT_KIND_GLOBAL)
            ok = global_of(value) != nullptr;

        if(!ok)
        {
            JS_FreeValue(ctx, value);
            JS_FreeValue(ctx, imports_obj);
            free_instance_box(ctx, box);
            const char* what = d->kind == WASM_IMPORT_EXPORT_KIND_FUNC ? "函数" :
                               d->kind == WASM_IMPORT_EXPORT_KIND_MEMORY ? "Memory" :
                               d->kind == WASM_IMPORT_EXPORT_KIND_TABLE ? "Table" : "Global";
            *err = std::string("缺少导入 ") + what + "：" + d->module_name + "." + d->name;
            return JS_EXCEPTION;
        }

        // Validation/writing of global; memoory/table's reports before instantiate
        // Here's to block it for once and avoid the distribution of WAMR to half to report errors.
        // 先在 instantiate 前校验/写入 global；memory/table 的 limits 也在
        // 这里先挡一次，避免 WAMR 分配到一半才报错。
        if(d->kind == WASM_IMPORT_EXPORT_KIND_GLOBAL)
        {
            global_box* gb = global_of(value);
            if(gb->kind != d->global_kind || gb->mutable_ != d->global_mutable)
            {
                JS_FreeValue(ctx, value);
                JS_FreeValue(ctx, imports_obj);
                free_instance_box(ctx, box);
                *err = "导入 global 的类型/可变性不匹配：" + d->name;
                return JS_EXCEPTION;
            }
            if(!set_import_global_value(ctx, mod, d, gb, err))
            {
                JS_FreeValue(ctx, value);
                JS_FreeValue(ctx, imports_obj);
                free_instance_box(ctx, box);
                return JS_EXCEPTION;
            }
        }
        else if(d->kind == WASM_IMPORT_EXPORT_KIND_MEMORY)
        {
            memory_box* mb = memory_of(value);
            uint32_t pages = mb->mem ? static_cast<uint32_t>(wasm_memory_get_cur_page_count(mb->mem))
                                     : mb->own_pages;
            uint32_t max_pages = mb->mem
                                     ? static_cast<uint32_t>(wasm_memory_get_max_page_count(mb->mem))
                                     : mb->own_max_pages;
            if(pages < d->min_count || (d->has_max && max_pages > d->max_count) ||
               d->shared || mb->shared)
            {
                JS_FreeValue(ctx, value);
                JS_FreeValue(ctx, imports_obj);
                free_instance_box(ctx, box);
                *err = "导入 memory 的 limits 不匹配：" + d->name;
                return JS_EXCEPTION;
            }
        }
        else if(d->kind == WASM_IMPORT_EXPORT_KIND_TABLE)
        {
            table_box* tb = table_of(value);
            uint32_t n = tb->bound ? tb->view.cur_size : static_cast<uint32_t>(tb->elems.size());
            if(n < d->min_count || (d->has_max && tb->max_size > d->max_count))
            {
                JS_FreeValue(ctx, value);
                JS_FreeValue(ctx, imports_obj);
                free_instance_box(ctx, box);
                *err = "导入 table 的 limits 不匹配：" + d->name;
                return JS_EXCEPTION;
            }
        }

        // Take over the buffer ownership
        // 接管缓冲区所有权
        box->bindings[d] = value;
    }
    JS_FreeValue(ctx, imports_obj);

    g_pending_instance = box;
    char wamr_err[256] = {0};
    // Most-managed heap.
    // The exported memory.buffer will add several pages to the space, which does not correspond to the browser syntax.
    // host-managed heap 传 0：WAMR 会把 host heap 拼进 linear memory，
    // 导出的 memory.buffer 就会凭空多出几页，跟浏览器语义不符。
    box->inst = wasm_runtime_instantiate(mod->module, 64 * 1024, 0,
                                         wamr_err, sizeof(wamr_err));
    g_pending_instance = nullptr;
    if(!box->inst)
    {
        std::string e = wamr_err[0] ? wamr_err : "instantiate 失败";
        free_instance_box(ctx, box);
        *err = "WAMR: " + e;
        return JS_EXCEPTION;
    }
    box->env = wasm_runtime_create_exec_env(box->inst, 64 * 1024);
    if(!box->env)
    {
        free_instance_box(ctx, box);
        *err = "创建 wasm 执行环境失败";
        return JS_EXCEPTION;
    }

    g_instance_map[box->inst] = box;

    JSValue obj = JS_NewObjectClass(ctx, g_instance_class);
    if(JS_IsException(obj))
    {
        g_instance_map.erase(box->inst);
        free_instance_box(ctx, box);
        *err = "创建 Instance 对象失败";
        return JS_EXCEPTION;
    }
    JS_SetOpaque(obj, box);

    // Example created: binding import of WAMR to memoory/table/global
    // JS Packaging objects. memory/table by WAMR, JS only view; global pointing
    // Example global_data, reading and writing is a live reference.
    // 实例已经创建：把 WAMR 自己分配的导入 memory/table/global 绑定到
    // JS 包装对象。memory/table 由 WAMR 持有，JS 只是视图；global 指向
    // 实例的 global_data，读写是活引用。
    for(auto& kv : box->bindings)
    {
        import_desc* d = const_cast<import_desc*>(kv.first);
        if(d->kind == WASM_IMPORT_EXPORT_KIND_MEMORY)
        {
            if(!bind_import_memory(ctx, obj, box, d, memory_of(kv.second), err))
            {
                JS_FreeValue(ctx, obj);
                return JS_EXCEPTION;
            }
        }
        else if(d->kind == WASM_IMPORT_EXPORT_KIND_TABLE)
        {
            if(!bind_import_table(ctx, obj, box, d, table_of(kv.second), err))
            {
                JS_FreeValue(ctx, obj);
                return JS_EXCEPTION;
            }
        }
        else if(d->kind == WASM_IMPORT_EXPORT_KIND_GLOBAL)
        {
            if(!bind_import_global(ctx, obj, box, d, global_of(kv.second), err))
            {
                JS_FreeValue(ctx, obj);
                return JS_EXCEPTION;
            }
        }
    }

    JSValue exports = build_exports(ctx, obj, box);
    if(JS_IsException(exports))
    {
        JS_FreeValue(ctx, obj);
        *err = "构建 exports 失败";
        return JS_EXCEPTION;
    }
    JS_SetPropertyStr(ctx, obj, "exports", exports);
    return obj;
}

/* ------------------------------------------------------------------ finalizer */

void module_finalizer(JSRuntime*, JSValue val)
{
    module_box* box = static_cast<module_box*>(JS_GetOpaque(val, g_module_class));
    if(box) free_module_box(box);
}

void instance_finalizer(JSRuntime*, JSValue val)
{
    instance_box* box = static_cast<instance_box*>(JS_GetOpaque(val, g_instance_class));
    if(!box) return;
    if(box->inst) g_instance_map.erase(box->inst);
    free_instance_box(box->ctx, box);
}

void memory_finalizer(JSRuntime*, JSValue val)
{
    memory_box* mb = static_cast<memory_box*>(JS_GetOpaque(val, g_memory_class));
    if(!mb) return;
    if(mb->own_data)
    {
        if(!JS_IsUndefined(mb->buffer)) JS_DetachArrayBuffer(mb->ctx, mb->buffer);
        std::free(mb->own_data);
        mb->own_data = nullptr;
    }
    JS_FreeValue(mb->ctx, mb->buffer);
    JS_FreeValue(mb->ctx, mb->owner_obj);
    delete mb;
}

void table_finalizer(JSRuntime*, JSValue val)
{
    table_box* tb = static_cast<table_box*>(JS_GetOpaque(val, g_table_class));
    if(!tb) return;
    for(JSValue& v : tb->elems) JS_FreeValue(tb->ctx, v);
    tb->elems.clear();
    JS_FreeValue(tb->ctx, tb->owner_obj);
    delete tb;
}

void global_finalizer(JSRuntime*, JSValue val)
{
    global_box* gb = static_cast<global_box*>(JS_GetOpaque(val, g_global_class));
    if(!gb) return;
    JS_FreeValue(gb->ctx, gb->value);
    JS_FreeValue(gb->ctx, gb->owner_obj);
    delete gb;
}

/* ------------------------------------------------------------------ 构造与静态方法 */

JSValue module_ctor(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_ThrowTypeError(ctx, "WebAssembly.Module 需要 ArrayBuffer 或 TypedArray");
    std::string err;
    JSValue m = compile_bytes(ctx, argv[0], &err);
    if(JS_IsException(m))
        return throw_error(ctx, "CompileError", err.empty() ? "模块编译失败" : err);
    return m;
}

JSValue instance_ctor(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_ThrowTypeError(ctx, "WebAssembly.Instance 需要 Module");
    std::string err;
    JSValue inst = instantiate_module(ctx, argv[0],
                                      argc > 1 ? argv[1] : JS_UNDEFINED, &err);
    if(JS_IsException(inst))
        return throw_error(ctx, "LinkError", err.empty() ? "实例化失败" : err);
    return inst;
}

bool get_prop_u32(JSContext* ctx, JSValueConst obj, const char* name, uint32_t* out,
                  bool required, bool* found = nullptr)
{
    JSValue v = JS_GetPropertyStr(ctx, obj, name);
    if(JS_IsException(v)) return false;
    bool present = !JS_IsUndefined(v);
    if(found) *found = present;
    if(!present)
    {
        JS_FreeValue(ctx, v);
        return !required;
    }
    uint32_t n = 0;
    int rc = JS_ToUint32(ctx, &n, v);
    JS_FreeValue(ctx, v);
    if(rc < 0) return false;
    *out = n;
    return true;
}

bool get_prop_bool(JSContext* ctx, JSValueConst obj, const char* name, bool* out)
{
    JSValue v = JS_GetPropertyStr(ctx, obj, name);
    if(JS_IsException(v)) return false;
    *out = JS_ToBool(ctx, v) > 0;
    JS_FreeValue(ctx, v);
    return true;
}

JSValue memory_ctor(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1 || !JS_IsObject(argv[0]))
        return JS_ThrowTypeError(ctx, "WebAssembly.Memory 需要描述对象");
    uint32_t initial = 0, maximum = 65536;
    if(!get_prop_u32(ctx, argv[0], "initial", &initial, true))
        return JS_ThrowTypeError(ctx, "Memory 描述缺少 initial");
    bool has_max = false;
    if(!get_prop_u32(ctx, argv[0], "maximum", &maximum, false, &has_max))
        return JS_EXCEPTION;
    bool shared = false;
    if(!get_prop_bool(ctx, argv[0], "shared", &shared)) return JS_EXCEPTION;
    if(shared) return JS_ThrowTypeError(ctx, "暂不支持 shared Memory（WAMR 未开 SHARED_MEMORY）");
    if(maximum > 65536) return JS_ThrowRangeError(ctx, "Memory maximum 不能超过 65536 页");
    if(has_max && initial > maximum) return JS_ThrowRangeError(ctx, "Memory initial 大于 maximum");

    memory_box* mb = new memory_box();
    mb->ctx = ctx;
    mb->own_pages = initial;
    mb->own_max_pages = has_max ? maximum : 65536;
    mb->has_max = has_max;
    size_t bytes = static_cast<size_t>(initial) * 65536u;
    mb->own_data = static_cast<uint8_t*>(std::calloc(bytes ? bytes : 1, 1));
    if(!mb->own_data)
    {
        delete mb;
        return JS_ThrowInternalError(ctx, "无法分配 Memory 后备存储");
    }
    JSValue obj = attach_memory_object(ctx, mb);
    if(JS_IsException(obj)) return obj;
    return obj;
}

JSValue table_ctor(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1 || !JS_IsObject(argv[0]))
        return JS_ThrowTypeError(ctx, "WebAssembly.Table 需要描述对象");
    JSValue elem = JS_GetPropertyStr(ctx, argv[0], "element");
    if(JS_IsException(elem)) return elem;
    const char* elem_s = JS_ToCString(ctx, elem);
    std::string elem_name = elem_s ? elem_s : "";
    if(elem_s) JS_FreeCString(ctx, elem_s);
    JS_FreeValue(ctx, elem);
    if(elem_name != "anyfunc" && elem_name != "funcref")
        return JS_ThrowTypeError(ctx, "Table 只支持 element: 'anyfunc'/'funcref'");

    uint32_t initial = 0, maximum = 1000000;
    if(!get_prop_u32(ctx, argv[0], "initial", &initial, true))
        return JS_ThrowTypeError(ctx, "Table 描述缺少 initial");
    bool has_max = false;
    if(!get_prop_u32(ctx, argv[0], "maximum", &maximum, false, &has_max))
        return JS_EXCEPTION;
    if(has_max && initial > maximum) return JS_ThrowRangeError(ctx, "Table initial 大于 maximum");

    table_box* tb = new table_box();
    tb->ctx = ctx;
    tb->max_size = has_max ? maximum : 1000000;
    tb->has_max = has_max;
    tb->elems.resize(initial, JS_NULL);
    JSValue obj = attach_table_object(ctx, tb);
    if(JS_IsException(obj)) return obj;
    return obj;
}

JSValue global_ctor(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1 || !JS_IsObject(argv[0]))
        return JS_ThrowTypeError(ctx, "WebAssembly.Global 需要描述对象");
    JSValue kind_v = JS_GetPropertyStr(ctx, argv[0], "value");
    if(JS_IsException(kind_v)) return kind_v;
    const char* kind_s = JS_ToCString(ctx, kind_v);
    std::string kind_name = kind_s ? kind_s : "";
    if(kind_s) JS_FreeCString(ctx, kind_s);
    JS_FreeValue(ctx, kind_v);

    wasm_valkind_t kind = WASM_I32;
    if(kind_name == "i32") kind = WASM_I32;
    else if(kind_name == "i64") kind = WASM_I64;
    else if(kind_name == "f32") kind = WASM_F32;
    else if(kind_name == "f64") kind = WASM_F64;
    else return JS_ThrowTypeError(ctx, "Global 只支持 i32/i64/f32/f64");

    bool mutable_ = false;
    if(!get_prop_bool(ctx, argv[0], "mutable", &mutable_)) return JS_EXCEPTION;

    JSValue initial = JS_UNDEFINED;
    if(argc > 1) initial = JS_DupValue(ctx, argv[1]);
    else
    {
        switch(kind)
        {
            case WASM_I64: initial = JS_NewBigInt64(ctx, 0); break;
            case WASM_F32:
            case WASM_F64: initial = JS_NewFloat64(ctx, 0); break;
            default: initial = JS_NewInt32(ctx, 0); break;
        }
    }

    global_box* gb = new global_box();
    gb->ctx = ctx;
    gb->kind = kind;
    gb->mutable_ = mutable_;
    gb->value = initial;
    JSValue obj = attach_global_object(ctx, gb);
    if(JS_IsException(obj)) return obj;
    return obj;
}

JSValue validate_fn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_ThrowTypeError(ctx, "WebAssembly.validate 需要模块字节");
    std::vector<uint8_t> bytes;
    std::string err;
    if(!get_bytes(ctx, argv[0], &bytes, &err)) return JS_NewBool(ctx, false);
    if(bytes.empty()) return JS_NewBool(ctx, false);
    char wamr_err[256] = {0};
    wasm_module_t m = wasm_runtime_load(bytes.data(), static_cast<uint32_t>(bytes.size()),
                                        wamr_err, sizeof(wamr_err));
    if(!m) return JS_NewBool(ctx, false);
    wasm_runtime_unload(m);
    return JS_NewBool(ctx, true);
}

JSValue compile_fn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1)
    {
        JSValue e = error_value(ctx, "TypeError", "WebAssembly.compile 需要模块字节");
        JSValue p = promise_with(ctx, false, e);
        JS_FreeValue(ctx, e);
        return p;
    }
    std::string err;
    JSValue m = compile_bytes(ctx, argv[0], &err);
    if(JS_IsException(m))
    {
        JSValue ex = JS_GetException(ctx);
        std::string msg = err;
        if(msg.empty())
        {
            const char* s = JS_ToCString(ctx, ex);
            if(s) { msg = s; JS_FreeCString(ctx, s); }
        }
        JS_FreeValue(ctx, ex);
        JSValue e = error_value(ctx, "CompileError", msg.empty() ? "编译失败" : msg);
        JSValue p = promise_with(ctx, false, e);
        JS_FreeValue(ctx, e);
        return p;
    }
    JSValue p = promise_with(ctx, true, m);
    JS_FreeValue(ctx, m);
    return p;
}

JSValue instantiate_fn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1)
    {
        JSValue e = error_value(ctx, "TypeError", "WebAssembly.instantiate 需要模块或字节");
        JSValue p = promise_with(ctx, false, e);
        JS_FreeValue(ctx, e);
        return p;
    }

    std::string err;
    JSValue module = JS_UNDEFINED;
    bool from_bytes = false;
    if(module_of(argv[0]))
    {
        module = JS_DupValue(ctx, argv[0]);
    }
    else
    {
        module = compile_bytes(ctx, argv[0], &err);
        if(JS_IsException(module))
        {
            JSValue ex = JS_GetException(ctx);
            std::string msg = err;
            if(msg.empty())
            {
                const char* s = JS_ToCString(ctx, ex);
                if(s) { msg = s; JS_FreeCString(ctx, s); }
            }
            JS_FreeValue(ctx, ex);
            JSValue e = error_value(ctx, "CompileError", msg.empty() ? "编译失败" : msg);
            JSValue p = promise_with(ctx, false, e);
            JS_FreeValue(ctx, e);
            return p;
        }
        from_bytes = true;
    }

    JSValue inst = instantiate_module(ctx, module, argc > 1 ? argv[1] : JS_UNDEFINED, &err);
    if(JS_IsException(inst))
    {
        JS_FreeValue(ctx, module);
        JSValue ex = JS_GetException(ctx);
        std::string msg = err;
        if(msg.empty())
        {
            const char* s = JS_ToCString(ctx, ex);
            if(s) { msg = s; JS_FreeCString(ctx, s); }
        }
        JS_FreeValue(ctx, ex);
        JSValue e = error_value(ctx, "LinkError", msg.empty() ? "实例化失败" : msg);
        JSValue p = promise_with(ctx, false, e);
        JS_FreeValue(ctx, e);
        return p;
    }

    JSValue result = inst;
    if(from_bytes)
    {
        result = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, result, "module", module);
        JS_SetPropertyStr(ctx, result, "instance", inst);
    }
    else
    {
        JS_FreeValue(ctx, module);
    }
    JSValue p = promise_with(ctx, true, result);
    JS_FreeValue(ctx, result);
    return p;
}

// InstantiateStreaming (response, reports): Only most common
// Path. The setch of this project is synchronized, Promise has been filled at fetch() return,
// So here you can check the Promise state on a case-by-case basis; return to one project pending settlement,
// Instead of pretending to have read bytes.
// instantiateStreaming(response, imports)：只做最常见的 Response/Promise<Response>
// 路径。本项目的 fetch 是同步实现，Promise 在 fetch() 返回时已经 fulfilled，
// 所以这里可以逐个检查 Promise 状态；尚未结算就返回一个 rejected Promise，
// 而不是假装已经读过字节。
JSValue instantiate_streaming_fn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1)
    {
        JSValue e = error_value(ctx, "TypeError", "WebAssembly.instantiateStreaming 需要 Response");
        JSValue p = promise_with(ctx, false, e);
        JS_FreeValue(ctx, e);
        return p;
    }

    JSValue response = JS_DupValue(ctx, argv[0]);
    if(JS_IsPromise(response))
    {
        JSPromiseStateEnum state = JS_PromiseState(ctx, response);
        if(state == JS_PROMISE_REJECTED)
        {
            JSValue reason = JS_PromiseResult(ctx, response);
            JS_FreeValue(ctx, response);
            JSValue p = promise_with(ctx, false, reason);
            JS_FreeValue(ctx, reason);
            return p;
        }
        if(state != JS_PROMISE_FULFILLED)
        {
            JS_FreeValue(ctx, response);
            JSValue e = error_value(ctx, "TypeError",
                                    "instantiateStreaming 的 Response Promise 还没结算");
            JSValue p = promise_with(ctx, false, e);
            JS_FreeValue(ctx, e);
            return p;
        }
        JSValue fulfilled = JS_PromiseResult(ctx, response);
        JS_FreeValue(ctx, response);
        response = fulfilled;
    }

    JSValue array_buffer_fn = JS_GetPropertyStr(ctx, response, "arrayBuffer");
    if(JS_IsException(array_buffer_fn))
    {
        JS_FreeValue(ctx, response);
        return array_buffer_fn;
    }
    if(!JS_IsFunction(ctx, array_buffer_fn))
    {
        JS_FreeValue(ctx, array_buffer_fn);
        JS_FreeValue(ctx, response);
        JSValue e = error_value(ctx, "TypeError", "Response 缺少 arrayBuffer()");
        JSValue p = promise_with(ctx, false, e);
        JS_FreeValue(ctx, e);
        return p;
    }

    JSValue buffer = JS_Call(ctx, array_buffer_fn, response, 0, nullptr);
    JS_FreeValue(ctx, array_buffer_fn);
    JS_FreeValue(ctx, response);
    if(JS_IsException(buffer)) return buffer;

    if(JS_IsPromise(buffer))
    {
        JSPromiseStateEnum state = JS_PromiseState(ctx, buffer);
        if(state == JS_PROMISE_REJECTED)
        {
            JSValue reason = JS_PromiseResult(ctx, buffer);
            JS_FreeValue(ctx, buffer);
            JSValue p = promise_with(ctx, false, reason);
            JS_FreeValue(ctx, reason);
            return p;
        }
        if(state != JS_PROMISE_FULFILLED)
        {
            JS_FreeValue(ctx, buffer);
            JSValue e = error_value(ctx, "TypeError",
                                    "Response.arrayBuffer() 还没结算");
            JSValue p = promise_with(ctx, false, e);
            JS_FreeValue(ctx, e);
            return p;
        }
        JSValue fulfilled = JS_PromiseResult(ctx, buffer);
        JS_FreeValue(ctx, buffer);
        buffer = fulfilled;
    }

    std::string err;
    JSValue module = compile_bytes(ctx, buffer, &err);
    JS_FreeValue(ctx, buffer);
    if(JS_IsException(module))
    {
        JSValue ex = JS_GetException(ctx);
        std::string msg = err;
        if(msg.empty())
        {
            const char* s = JS_ToCString(ctx, ex);
            if(s) { msg = s; JS_FreeCString(ctx, s); }
        }
        JS_FreeValue(ctx, ex);
        JSValue e = error_value(ctx, "CompileError", msg.empty() ? "编译失败" : msg);
        JSValue p = promise_with(ctx, false, e);
        JS_FreeValue(ctx, e);
        return p;
    }

    JSValue inst = instantiate_module(ctx, module, argc > 1 ? argv[1] : JS_UNDEFINED, &err);
    if(JS_IsException(inst))
    {
        JS_FreeValue(ctx, module);
        JSValue ex = JS_GetException(ctx);
        std::string msg = err;
        if(msg.empty())
        {
            const char* s = JS_ToCString(ctx, ex);
            if(s) { msg = s; JS_FreeCString(ctx, s); }
        }
        JS_FreeValue(ctx, ex);
        JSValue e = error_value(ctx, "LinkError", msg.empty() ? "实例化失败" : msg);
        JSValue p = promise_with(ctx, false, e);
        JS_FreeValue(ctx, e);
        return p;
    }

    JSValue result = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, result, "module", module);
    JS_SetPropertyStr(ctx, result, "instance", inst);
    JSValue p = promise_with(ctx, true, result);
    JS_FreeValue(ctx, result);
    return p;
}

JSValue module_exports_fn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_ThrowTypeError(ctx, "WebAssembly.Module.exports 需要 Module");
    module_box* mod = module_of(argv[0]);
    if(!mod) return JS_ThrowTypeError(ctx, "参数不是 WebAssembly.Module");
    JSValue arr = JS_NewArray(ctx);
    for(size_t i = 0; i < mod->exports.size(); i++)
    {
        const export_desc& d = mod->exports[i];
        JSValue o = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, o, "name", JS_NewString(ctx, d.name.c_str()));
        const char* k = d.kind == WASM_IMPORT_EXPORT_KIND_FUNC ? "function" :
                        d.kind == WASM_IMPORT_EXPORT_KIND_MEMORY ? "memory" :
                        d.kind == WASM_IMPORT_EXPORT_KIND_TABLE ? "table" : "global";
        JS_SetPropertyStr(ctx, o, "kind", JS_NewString(ctx, k));
        JS_SetPropertyUint32(ctx, arr, static_cast<uint32_t>(i), o);
    }
    return arr;
}

JSValue module_imports_fn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_ThrowTypeError(ctx, "WebAssembly.Module.imports 需要 Module");
    module_box* mod = module_of(argv[0]);
    if(!mod) return JS_ThrowTypeError(ctx, "参数不是 WebAssembly.Module");
    JSValue arr = JS_NewArray(ctx);
    for(size_t i = 0; i < mod->imports.size(); i++)
    {
        const import_desc* d = mod->imports[i];
        JSValue o = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, o, "module", JS_NewString(ctx, d->module_name.c_str()));
        JS_SetPropertyStr(ctx, o, "name", JS_NewString(ctx, d->name.c_str()));
        const char* k = d->kind == WASM_IMPORT_EXPORT_KIND_FUNC ? "function" :
                        d->kind == WASM_IMPORT_EXPORT_KIND_MEMORY ? "memory" :
                        d->kind == WASM_IMPORT_EXPORT_KIND_TABLE ? "table" : "global";
        JS_SetPropertyStr(ctx, o, "kind", JS_NewString(ctx, k));
        JS_SetPropertyUint32(ctx, arr, static_cast<uint32_t>(i), o);
    }
    return arr;
}

/* ------------------------------------------------------------------ 类安装 */

void install_class(JSContext* ctx, JSClassID id, const char* name, JSClassFinalizer* finalizer,
                   JSValue* proto_out)
{
    JSClassDef def{};
    def.class_name = name;
    def.finalizer = finalizer;
    JS_NewClass(JS_GetRuntime(ctx), id, &def);
    JSValue proto = JS_NewObject(ctx);
    JS_SetClassProto(ctx, id, proto);
    *proto_out = JS_GetClassProto(ctx, id);
}

void define_static(JSContext* ctx, JSValue obj, const char* name, JSCFunction* fn, int len)
{
    JS_SetPropertyStr(ctx, obj, name,
                      JS_NewCFunction2(ctx, fn, name, len, JS_CFUNC_generic, 0));
}

}  // namespace

/* ------------------------------------------------------------------ 生命周期 */

wasm_host* wasm_host_create(JSContext* ctx)
{
    if(!ctx) return nullptr;
    if(!g_wamr_runtime_inited)
    {
        if(!wasm_runtime_init())
        {
            std::fprintf(stderr, "[wasm] wasm_runtime_init 失败，WebAssembly 不可用\n");
            return nullptr;
        }
        g_wamr_runtime_inited = true;
    }
    wasm_host* host = new wasm_host();
    host->ctx = ctx;

    JS_NewClassID(JS_GetRuntime(ctx), &host->module_class);
    JS_NewClassID(JS_GetRuntime(ctx), &host->instance_class);
    JS_NewClassID(JS_GetRuntime(ctx), &host->memory_class);
    JS_NewClassID(JS_GetRuntime(ctx), &host->table_class);
    JS_NewClassID(JS_GetRuntime(ctx), &host->global_class);
    g_module_class = host->module_class;
    g_instance_class = host->instance_class;
    g_memory_class = host->memory_class;
    g_table_class = host->table_class;
    g_global_class = host->global_class;

    JSValue module_proto = JS_UNDEFINED;
    JSValue instance_proto = JS_UNDEFINED;
    JSValue memory_proto = JS_UNDEFINED;
    JSValue table_proto = JS_UNDEFINED;
    JSValue global_proto = JS_UNDEFINED;
    install_class(ctx, host->module_class, "WebAssembly.Module", module_finalizer, &module_proto);
    install_class(ctx, host->instance_class, "WebAssembly.Instance", instance_finalizer, &instance_proto);
    install_class(ctx, host->memory_class, "WebAssembly.Memory", memory_finalizer, &memory_proto);
    install_class(ctx, host->table_class, "WebAssembly.Table", table_finalizer, &table_proto);
    install_class(ctx, host->global_class, "WebAssembly.Global", global_finalizer, &global_proto);
    if(!JS_IsUndefined(module_proto)) JS_FreeValue(ctx, module_proto);
    if(!JS_IsUndefined(instance_proto)) JS_FreeValue(ctx, instance_proto);
    if(!JS_IsUndefined(memory_proto)) JS_FreeValue(ctx, memory_proto);
    if(!JS_IsUndefined(table_proto)) JS_FreeValue(ctx, table_proto);
    if(!JS_IsUndefined(global_proto)) JS_FreeValue(ctx, global_proto);

    JS_SetContextOpaque(ctx, host);
    return host;
}

void wasm_host_destroy(wasm_host* host)
{
    if(!host) return;
    // JS Object is released by JS_FreeContext Finalizer; here only the host itself.
    // JS 对象由 JS_FreeContext 的 finalizer 释放；这里只放 host 自身。
    if(host->ctx) JS_SetContextOpaque(host->ctx, nullptr);
    delete host;
}

void wasm_install_webassembly(JSContext* ctx, wasm_host* host)
{
    if(!ctx || !host) return;

    JSValue wasm = JS_NewObject(ctx);
    if(JS_IsException(wasm)) return;

    JSValue ctor = JS_NewCFunction2(ctx, module_ctor, "Module", 1,
                                    JS_CFUNC_constructor, 0);
    JSValue module_proto = JS_GetClassProto(ctx, host->module_class);
    if(!JS_IsException(module_proto)) JS_SetPropertyStr(ctx, ctor, "prototype", module_proto);
    define_static(ctx, ctor, "exports", module_exports_fn, 1);
    define_static(ctx, ctor, "imports", module_imports_fn, 1);
    JS_SetPropertyStr(ctx, wasm, "Module", ctor);

    JSValue ctor2 = JS_NewCFunction2(ctx, instance_ctor, "Instance", 1,
                                     JS_CFUNC_constructor, 0);
    JSValue instance_proto = JS_GetClassProto(ctx, host->instance_class);
    if(!JS_IsException(instance_proto)) JS_SetPropertyStr(ctx, ctor2, "prototype", instance_proto);
    JS_SetPropertyStr(ctx, wasm, "Instance", ctor2);

    JSValue ctor3 = JS_NewCFunction2(ctx, memory_ctor, "Memory", 1,
                                     JS_CFUNC_constructor, 0);
    JSValue memory_proto = JS_GetClassProto(ctx, host->memory_class);
    if(!JS_IsException(memory_proto)) JS_SetPropertyStr(ctx, ctor3, "prototype", memory_proto);
    JS_SetPropertyStr(ctx, wasm, "Memory", ctor3);

    JSValue ctor4 = JS_NewCFunction2(ctx, table_ctor, "Table", 1,
                                     JS_CFUNC_constructor, 0);
    JSValue table_proto = JS_GetClassProto(ctx, host->table_class);
    if(!JS_IsException(table_proto)) JS_SetPropertyStr(ctx, ctor4, "prototype", table_proto);
    JS_SetPropertyStr(ctx, wasm, "Table", ctor4);

    JSValue ctor5 = JS_NewCFunction2(ctx, global_ctor, "Global", 2,
                                     JS_CFUNC_constructor, 0);
    JSValue global_proto = JS_GetClassProto(ctx, host->global_class);
    if(!JS_IsException(global_proto)) JS_SetPropertyStr(ctx, ctor5, "prototype", global_proto);
    JS_SetPropertyStr(ctx, wasm, "Global", ctor5);

    define_static(ctx, wasm, "validate", validate_fn, 1);
    define_static(ctx, wasm, "compile", compile_fn, 1);
    define_static(ctx, wasm, "instantiate", instantiate_fn, 2);
    define_static(ctx, wasm, "instantiateStreaming", instantiate_streaming_fn, 2);

    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "WebAssembly", wasm);
    JS_FreeValue(ctx, global);
}

}  // namespace mini_ele
