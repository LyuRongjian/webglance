// Stage 52: QuickJS baseline JIT on the shared SLJIT backend.
// 第52阶段:共享SLJIT后端上的快速JS基线JIT.
//
// The interpreter still owns the frame.  This layer only compiles functions
// whose bytecode stays inside a side-effect-free numeric/local subset.  Every
// compiled function is treated as a guarded baseline template: a helper does
// one bytecode operation at a time, and any unsupported runtime value bails
// back to the interpreter after restoring the frame snapshot.
// 译者仍自有框架. 此图层只汇编函数
// 其字节代码保留在一个无副作用的数值/局部子集中. 每个
// 编译的函数作为守护基线模板处理:
// 一次操作一个字节代码, 以及任何不支持的运行时间值保释
// 恢复帧快照后返回解释器。

#include "jit_js.h"
#include "jit_common.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#include <cstddef>
#include <cstdio>
#include <cstdlib>

#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>
#include <vector>

extern "C" {
#include "quickjs.h"
}

#include "sljitLir.h"

// Reuse QuickJS opcode numbering without including its private declarations.
// 重新使用QuickJS opcode编号而不包含其私人声明.
enum {
#define FMT(f)
#define DEF(id, size, n_pop, n_push, f) OP_ ## id,
#define def(id, size, n_pop, n_push, f)
#include "quickjs-opcode.h"
#undef def
#undef DEF
#undef FMT
    WG_OP_COUNT
};

namespace {

struct JitCtx {
    JSContext *ctx = nullptr;
    JSValue *arg_buf = nullptr;
    JSValue *var_buf = nullptr;
    int arg_count = 0;
    int var_count = 0;
    int stack_size = 0;
    const JSValue *cpool = nullptr;
    int cpool_count = 0;

    std::vector<JSValue> stack;
    // stable after stack construction
    // 堆栈构造后稳定
    JSValue *stack_data = nullptr;
    int sp = 0;
    int fuel = 0;
    int bail = 0;
    JSValue out = JS_UNDEFINED;

    std::vector<JSValue> arg_snap;
    std::vector<JSValue> var_snap;

    // P2/P4: an unboxed numeric frame.  Locals, arguments and the expression
    // stack live as raw doubles; the JSValue frame is only used at entry and
    // at a bail/return boundary.  The vectors are sized once in
    // wg_jsjit_numeric_enter and never reallocated while generated code runs.
    // P2/P4:一个无框数字框架. 本地、参数和表达式
    // 堆栈活化为原始双倍; JSValue 框架仅在条目和
    // 在保释/遣返边界。 矢量大小一次在
    // wg jsjit numberic enter 在生成代码运行时从未重排 。
    std::vector<double> fstack;
    std::vector<double> fvar;
    std::vector<double> farg;
    std::vector<uint8_t> fdef;
    double *fstack_data = nullptr;
    double *fvar_data = nullptr;
    double *farg_data = nullptr;
    // numeric operand-stack top, kept in sync across helpers
    // 数字操作- 顶部, 保持各助手同步
    double *fsp = nullptr;
    uint8_t *fdef_data = nullptr;

    JitCtx(const wg_js_jit_frame *f)
        : ctx(static_cast<JSContext *>(f->context)),
          arg_buf(static_cast<JSValue *>(f->arg_buf)),
          var_buf(static_cast<JSValue *>(f->var_buf)),
          arg_count(f->arg_count),
          var_count(f->var_count),
          stack_size(f->stack_size),
          cpool(static_cast<const JSValue *>(f->cpool)),
          cpool_count(f->cpool_count),
          stack(static_cast<size_t>(f->stack_size > 0 ? f->stack_size : 0), JS_UNDEFINED),
          fuel(2000000),
          out(JS_UNDEFINED)
    {
        arg_snap.resize(static_cast<size_t>(arg_count > 0 ? arg_count : 0), JS_UNDEFINED);
        var_snap.resize(static_cast<size_t>(var_count > 0 ? var_count : 0), JS_UNDEFINED);
        stack_data = stack.data();
        for(int i = 0; i < arg_count; i++)
            arg_snap[i] = JS_DupValue(ctx, arg_buf[i]);
        for(int i = 0; i < var_count; i++)
            var_snap[i] = JS_DupValue(ctx, var_buf[i]);
    }

    ~JitCtx()
    {
        for(int i = 0; i < sp && i < stack_size; i++)
            JS_FreeValue(ctx, stack[i]);
        sp = 0;
        for(JSValue v : arg_snap)
            JS_FreeValue(ctx, v);
        for(JSValue v : var_snap)
            JS_FreeValue(ctx, v);
    }
};

bool is_number(JSValue v)
{
    int tag = JS_VALUE_GET_TAG(v);
    return tag == JS_TAG_INT || JS_TAG_IS_FLOAT64(tag);
}

bool value_to_double(JSContext *ctx, JSValue v, double *out)
{
    if(!is_number(v))
        return false;
    if(JS_ToFloat64(ctx, out, v) != 0)
        return false;
    // The unboxed comparison path uses ordered conditions; a NaN argument
    // must stay in the interpreter to preserve JS comparison semantics.
    // 无框比较路径使用命令条件; 一个 NaN 参数
    // 必须留在口译部门,以保留JS比较语义。
    return (*out == *out);
}

// Prepare the unboxed numeric frame.  This is the only place where JSValues
// are inspected on the numeric path; after it returns, generated code operates
// exclusively on doubles.  A non-number argument/local makes the function
// stay in the interpreter, which keeps the fast path semantically conservative.
// 准备未装箱的数字框 。 这是JSVALUES唯一的地方
// 在数字路径上检查;返回后,生成代码运行
// 双份的 非数字参数/ 本地函数
// 保持快速路径的保守
extern "C" int wg_jsjit_numeric_enter(JitCtx *c, int arg_count, int var_count)
{
    c->fstack.resize(static_cast<size_t>(c->stack_size > 0 ? c->stack_size : 1));
    c->fvar.resize(static_cast<size_t>(var_count > 0 ? var_count : 1));
    c->farg.resize(static_cast<size_t>(arg_count > 0 ? arg_count : 1));
    c->fdef.assign(static_cast<size_t>(var_count > 0 ? var_count : 0), 0);
    c->fstack_data = c->fstack.data();
    c->fvar_data = c->fvar.data();
    c->farg_data = c->farg.data();
    c->fsp = c->fstack_data;
    c->fdef_data = c->fdef.data();

    for(int i = 0; i < arg_count; i++)
    {
        if(!is_number(c->arg_buf[i]))
            return 0;
        if(!value_to_double(c->ctx, c->arg_buf[i], &c->farg[i]))
            return 0;
    }

    for(int i = 0; i < var_count; i++)
    {
        JSValue v = c->var_buf[i];
        if(JS_IsUndefined(v))
        {
            c->fvar[i] = 0.0;
            c->fdef[i] = 0;
            continue;
        }
        if(!is_number(v))
            return 0;
        if(!value_to_double(c->ctx, v, &c->fvar[i]))
            return 0;
        c->fdef[i] = 1;
    }
    return 1;
}

extern "C" void wg_jsjit_numeric_return(JitCtx *c, double v)
{
    c->out = JS_NewFloat64(c->ctx, v);
}

extern "C" void wg_jsjit_numeric_return_undef(JitCtx *c)
{
    c->out = JS_UNDEFINED;
}

// ECMAScript ToInt32 for an already-unboxed double.
// ECMAScript ToInt32 对于一个已经取消的双人.
static int32_t js_double_to_int32(double x)
{
    if(!isfinite(x) || x == 0.0) return 0;
    double t = trunc(x);
    // Unsigned 32-bit wrap happens at two to the thirty-second
    // 2^32 处按 32 位无符号回绕
    double m = fmod(t, 4294967296.0);
    if(m < 0) m += 4294967296.0;
    uint32_t u = static_cast<uint32_t>(m);
    return static_cast<int32_t>(u);
}

// Numeric binary helpers that read/write the unboxed operand stack.
// Generated code leaves S2 in c->fsp around the call; no JSValue is touched.
// 读/写未框操作堆栈的数字二进制帮助器 。
// 生成的代码在c->fsp中留下S2围绕呼叫;没有JSValue被触动.
extern "C" int wg_jsjit_numeric_binary(JitCtx *c, int op)
{
    double *sp = c->fsp;
    if(!sp) { c->bail = 1; return 1; }
    double x = sp[-2], y = sp[-1];
    double r = 0.0;
    switch(op)
    {
    case OP_mod: r = fmod(x, y); break;
    case OP_pow: r = pow(x, y); break;
    case OP_and: r = static_cast<double>(js_double_to_int32(x) & js_double_to_int32(y)); break;
    case OP_or:  r = static_cast<double>(js_double_to_int32(x) | js_double_to_int32(y)); break;
    case OP_xor: r = static_cast<double>(js_double_to_int32(x) ^ js_double_to_int32(y)); break;
    case OP_shl:
        r = static_cast<double>(static_cast<int32_t>(
            static_cast<uint32_t>(js_double_to_int32(x)) <<
            (js_double_to_int32(y) & 31)));
        break;
    case OP_sar: r = static_cast<double>(js_double_to_int32(x) >> (js_double_to_int32(y) & 31)); break;
    case OP_shr:
        r = static_cast<double>(static_cast<int32_t>(
            static_cast<uint32_t>(js_double_to_int32(x)) >>
            (js_double_to_int32(y) & 31)));
        break;
    default: c->bail = 1; return 1;
    }
    sp[-2] = r;
    c->fsp = sp - 1;
    return 0;
}

extern "C" int wg_jsjit_numeric_unary(JitCtx *c, int op)
{
    double *sp = c->fsp;
    if(!sp) { c->bail = 1; return 1; }
    double x = sp[-1];
    if(op == OP_lnot)
        // NaN is truthy in JS
        // NaN在联署材料中是真实的
        sp[-1] = (x == 0.0) ? 1.0 : 0.0;
    else if(op == OP_not)
        sp[-1] = static_cast<double>(~js_double_to_int32(x));
    else
    {
        c->bail = 1;
        return 1;
    }
    return 0;
}

extern "C" int wg_jsjit_refill_fuel(JitCtx *c)
{
    const int chunk = 1024;
    if(c->fuel < chunk)
    {
        c->bail = 1;
        return 0;
    }
    c->fuel -= chunk;
    return chunk;
}

int push_value(JitCtx *c, JSValue v)
{
    if(c->sp >= c->stack_size)
    {
        JS_FreeValue(c->ctx, v);
        c->bail = 1;
        return 1;
    }
    c->stack[c->sp++] = v;
    return 0;
}

void restore_frame(JitCtx *c)
{
    for(int i = 0; i < c->sp && i < c->stack_size; i++)
        JS_FreeValue(c->ctx, c->stack[i]);
    c->sp = 0;

    for(int i = 0; i < c->arg_count; i++)
    {
        JS_FreeValue(c->ctx, c->arg_buf[i]);
        c->arg_buf[i] = c->arg_snap[i];
    }
    for(int i = 0; i < c->var_count; i++)
    {
        JS_FreeValue(c->ctx, c->var_buf[i]);
        c->var_buf[i] = c->var_snap[i];
    }
    c->arg_snap.clear();
    c->var_snap.clear();
}

void finish_success(JitCtx *c)
{
    for(int i = 0; i < c->sp && i < c->stack_size; i++)
        JS_FreeValue(c->ctx, c->stack[i]);
    c->sp = 0;
    for(JSValue v : c->arg_snap)
        JS_FreeValue(c->ctx, v);
    for(JSValue v : c->var_snap)
        JS_FreeValue(c->ctx, v);
    c->arg_snap.clear();
    c->var_snap.clear();
}

struct Instr {
    int off;
    int op;
    int size;
    // Return minus one for non-branch nodes
    // 不是分支时返回 -1
    int target;
};

int read_u8(const uint8_t *p)
{
    return p[0];
}

int read_i8(const uint8_t *p)
{
    return static_cast<int8_t>(p[0]);
}

int read_u16(const uint8_t *p)
{
    return p[0] | (p[1] << 8);
}

int read_i16(const uint8_t *p)
{
    return static_cast<int16_t>(static_cast<uint16_t>(read_u16(p)));
}

int32_t read_i32(const uint8_t *p)
{
    uint32_t v = static_cast<uint32_t>(p[0]) |
                 (static_cast<uint32_t>(p[1]) << 8) |
                 (static_cast<uint32_t>(p[2]) << 16) |
                 (static_cast<uint32_t>(p[3]) << 24);
    return static_cast<int32_t>(v);
}

int op_size(int op)
{
    switch(op)
    {
    case OP_push_i32: return 5;
    case OP_push_i8: return 2;
    case OP_push_i16: return 3;
    case OP_push_const: return 5;
    case OP_push_const8: return 2;
    case OP_get_loc:
    case OP_put_loc:
    case OP_set_loc:
    case OP_get_arg:
    case OP_put_arg:
    case OP_set_arg: return 3;
    case OP_get_loc8:
    case OP_put_loc8:
    case OP_set_loc8: return 2;
    case OP_if_false:
    case OP_if_true:
    case OP_goto: return 5;
    case OP_if_false8:
    case OP_if_true8:
    case OP_goto8: return 2;
    case OP_goto16: return 3;
    case OP_add_loc:
    case OP_inc_loc:
    case OP_dec_loc: return 2;
    case OP_push_minus1:
    case OP_push_0:
    case OP_push_1:
    case OP_push_2:
    case OP_push_3:
    case OP_push_4:
    case OP_push_5:
    case OP_push_6:
    case OP_push_7:
    case OP_push_true:
    case OP_push_false:
    case OP_null:
    case OP_undefined:
    case OP_get_loc0_loc1:
    case OP_get_loc0:
    case OP_get_loc1:
    case OP_get_loc2:
    case OP_get_loc3:
    case OP_put_loc0:
    case OP_put_loc1:
    case OP_put_loc2:
    case OP_put_loc3:
    case OP_set_loc0:
    case OP_set_loc1:
    case OP_set_loc2:
    case OP_set_loc3:
    case OP_get_arg0:
    case OP_get_arg1:
    case OP_get_arg2:
    case OP_get_arg3:
    case OP_put_arg0:
    case OP_put_arg1:
    case OP_put_arg2:
    case OP_put_arg3:
    case OP_set_arg0:
    case OP_set_arg1:
    case OP_set_arg2:
    case OP_set_arg3:
    case OP_drop:
    case OP_nip:
    case OP_nip1:
    case OP_dup:
    case OP_swap:
    case OP_add:
    case OP_sub:
    case OP_mul:
    case OP_div:
    case OP_mod:
    case OP_pow:
    case OP_and:
    case OP_or:
    case OP_xor:
    case OP_shl:
    case OP_sar:
    case OP_shr:
    case OP_neg:
    case OP_inc:
    case OP_dec:
    case OP_lt:
    case OP_lte:
    case OP_gt:
    case OP_gte:
    case OP_eq:
    case OP_neq:
    case OP_strict_eq:
    case OP_strict_neq:
    case OP_return:
    case OP_return_undef:
    case OP_nop: return 1;
    default: return 0;
    }
}

bool decode(const wg_js_jit_frame *f, std::vector<Instr> &out, std::set<int> &targets)
{
    const uint8_t *bc = f->bytecode;
    int len = f->bytecode_len;
    if(!bc || len <= 0)
        return false;

    int off = 0;
    while(off < len)
    {
        int op = bc[off];
        int size = op_size(op);
        if(size <= 0 || off + size > len)
            return false;

        int target = -1;
        if(op == OP_if_false || op == OP_if_true)
            target = off + 1 + read_i32(bc + off + 1);
        else if(op == OP_goto)
            target = off + 1 + read_i32(bc + off + 1);
        else if(op == OP_if_false8 || op == OP_if_true8)
            target = off + 1 + read_i8(bc + off + 1);
        else if(op == OP_goto8)
            target = off + 1 + read_i8(bc + off + 1);
        else if(op == OP_goto16)
            target = off + 1 + read_i16(bc + off + 1);

        if(target != -1 && (target < 0 || target > len))
            return false;

        out.push_back(Instr{off, op, size, target});
        if(target != -1)
            targets.insert(target);
        off += size;
    }
    return off == len;
}

struct JitEntry {
    int len = 0;
    int calls = 0;
    int bails = 0;
    int numeric_rejects = 0;
    // 1 entry guard, 2 fuel, 3 generated bail
    // 1名入境警卫、2名燃料、3名保释金
    int bail_reason = 0;
    bool failed = false;
    std::vector<uint8_t> bytes;
    int (*code)(JitCtx *) = nullptr;
    void *raw_code = nullptr;

    ~JitEntry()
    {
        if(raw_code)
            sljit_free_code(raw_code, nullptr);
    }
};

std::mutex g_cache_mu;
std::unordered_map<const uint8_t *, std::shared_ptr<JitEntry>> g_cache;
// Compiling only pays off for functions that get called again and again.  The
// cold-init pages here (columns) call almost every function once or twice, so
// a low threshold just charges compile time to code that never runs again;
// measured with WEBGLANCE_JIT_JS=0 on columns: 42.9-44.9s vs 51.7-75.0s.
// 编译只为反复被调用的职能支付报酬. 那个
// *这里的冷闪页(列)调用几乎每个函数一两次,所以
// 低阈值只是电荷 编译时间到代码 不再运行;
// * 栏内用WEBGLANCE JIT JS=0测量:42.9-44.9s对51.7-75.0s.
const int kHotCalls = 8;
const size_t kMaxEntries = 64;

// The generic entry path takes a global mutex, hashes the bytecode pointer and
// memcmps the ENTIRE bytecode on every JS call.  A page that re-enters the same
// function millions of times pays that three times per call even though the
// entry never changes.  A thread-local last-hit cache skips all of it; the
// 32-byte prefix compare still guards against a recycled bytecode pointer.
// 通用条目路径使用全局的 mutex, 将字节代码指针和
// * 在联署材料的每通电话中都记着ENTIRE字节码。 重新输入相同的页面
// * 数以百万计的函数每次支付3次,即使
// * 条目不变。 线程本地最后撞击缓存跳过全部;
// * 32字节前缀与回收的字节代码指针相比仍为卫士.
static thread_local const uint8_t *g_tls_bc = nullptr;
static thread_local std::shared_ptr<JitEntry> g_tls_entry;

static bool entry_matches(const JitEntry *e, const wg_js_jit_frame *f)
{
    if(!e || !e->code && !e->failed) return false;
    if(e->len != f->bytecode_len) return false;
    const int n = e->len < 32 ? e->len : 32;
    return memcmp(e->bytes.data(), f->bytecode, (size_t) n) == 0;
}

// ---- helper functions called by generated code -----------------------------

extern "C" int wg_jsjit_push_i32(JitCtx *c, int v)
{
    return push_value(c, JS_NewInt32(c->ctx, v));
}

extern "C" int wg_jsjit_push_const(JitCtx *c, int idx)
{
    if(idx < 0 || idx >= c->cpool_count)
    {
        c->bail = 1;
        return 1;
    }
    return push_value(c, JS_DupValue(c->ctx, c->cpool[idx]));
}

extern "C" int wg_jsjit_push_special(JitCtx *c, int op)
{
    JSValue v = JS_UNDEFINED;
    if(op == OP_push_true)
        v = JS_TRUE;
    else if(op == OP_push_false)
        v = JS_FALSE;
    else if(op == OP_null)
        v = JS_NULL;
    else
        v = JS_UNDEFINED;
    return push_value(c, v);
}

extern "C" int wg_jsjit_get_local(JitCtx *c, int idx)
{
        if(idx < 0 || idx >= c->var_count || c->sp >= c->stack_size)
    {
        c->bail = 1;
        return 1;
    }
    c->stack[c->sp++] = JS_DupValue(c->ctx, c->var_buf[idx]);
    return 0;
}

extern "C" int wg_jsjit_put_local(JitCtx *c, int idx)
{
        if(idx < 0 || idx >= c->var_count || c->sp < 1)
    {
        c->bail = 1;
        return 1;
    }
    JSValue v = c->stack[--c->sp];
    JS_FreeValue(c->ctx, c->var_buf[idx]);
    c->var_buf[idx] = v;
    return 0;
}

extern "C" int wg_jsjit_set_local(JitCtx *c, int idx)
{
    if(idx < 0 || idx >= c->var_count || c->sp < 1)
    {
        c->bail = 1;
        return 1;
    }
    JS_FreeValue(c->ctx, c->var_buf[idx]);
    c->var_buf[idx] = JS_DupValue(c->ctx, c->stack[c->sp - 1]);
    return 0;
}

extern "C" int wg_jsjit_get_arg(JitCtx *c, int idx)
{
        if(idx < 0 || idx >= c->arg_count || c->sp >= c->stack_size)
    {
        c->bail = 1;
        return 1;
    }
    c->stack[c->sp++] = JS_DupValue(c->ctx, c->arg_buf[idx]);
    return 0;
}

extern "C" int wg_jsjit_put_arg(JitCtx *c, int idx)
{
        if(idx < 0 || idx >= c->arg_count || c->sp < 1)
    {
        c->bail = 1;
        return 1;
    }
    JSValue v = c->stack[--c->sp];
    JS_FreeValue(c->ctx, c->arg_buf[idx]);
    c->arg_buf[idx] = v;
    return 0;
}

extern "C" int wg_jsjit_set_arg(JitCtx *c, int idx)
{
    if(idx < 0 || idx >= c->arg_count || c->sp < 1)
    {
        c->bail = 1;
        return 1;
    }
    JS_FreeValue(c->ctx, c->arg_buf[idx]);
    c->arg_buf[idx] = JS_DupValue(c->ctx, c->stack[c->sp - 1]);
    return 0;
}

extern "C" int wg_jsjit_drop(JitCtx *c)
{
    if(c->sp < 1)
    {
        c->bail = 1;
        return 1;
    }
    JS_FreeValue(c->ctx, c->stack[--c->sp]);
    return 0;
}

extern "C" int wg_jsjit_dup(JitCtx *c)
{
    if(c->sp < 1 || c->sp >= c->stack_size)
    {
        c->bail = 1;
        return 1;
    }
    c->stack[c->sp] = JS_DupValue(c->ctx, c->stack[c->sp - 1]);
    c->sp++;
    return 0;
}

extern "C" int wg_jsjit_swap(JitCtx *c)
{
    if(c->sp < 2)
    {
        c->bail = 1;
        return 1;
    }
    JSValue tmp = c->stack[c->sp - 2];
    c->stack[c->sp - 2] = c->stack[c->sp - 1];
    c->stack[c->sp - 1] = tmp;
    return 0;
}

extern "C" int wg_jsjit_nip(JitCtx *c)
{
    if(c->sp < 2)
    {
        c->bail = 1;
        return 1;
    }
    JS_FreeValue(c->ctx, c->stack[c->sp - 2]);
    c->stack[c->sp - 2] = c->stack[c->sp - 1];
    c->sp--;
    return 0;
}

extern "C" int wg_jsjit_nip1(JitCtx *c)
{
    if(c->sp < 3)
    {
        c->bail = 1;
        return 1;
    }
    JS_FreeValue(c->ctx, c->stack[c->sp - 3]);
    c->stack[c->sp - 3] = c->stack[c->sp - 2];
    c->stack[c->sp - 2] = c->stack[c->sp - 1];
    c->sp--;
    return 0;
}

extern "C" int wg_jsjit_binary(JitCtx *c, int op)
{
        if(c->sp < 2)
    {
        c->bail = 1;
        return 1;
    }
    JSValue a = c->stack[c->sp - 2];
    JSValue b = c->stack[c->sp - 1];
    if(!is_number(a) || !is_number(b))
    {
        c->bail = 1;
        return 1;
    }

    double x = 0, y = 0;
    if(!value_to_double(c->ctx, a, &x) || !value_to_double(c->ctx, b, &y))
    {
        c->bail = 1;
        return 1;
    }

    int32_t ia = 0, ib = 0;
    bool bitwise = (op == OP_and || op == OP_or || op == OP_xor ||
                    op == OP_shl || op == OP_sar || op == OP_shr);
    if(bitwise && (JS_ToInt32(c->ctx, &ia, a) != 0 ||
                   JS_ToInt32(c->ctx, &ib, b) != 0))
    {
        c->bail = 1;
        return 1;
    }

    c->sp -= 2;
    JS_FreeValue(c->ctx, a);
    JS_FreeValue(c->ctx, b);

    double r = 0;
    switch(op)
    {
    case OP_add: r = x + y; break;
    case OP_sub: r = x - y; break;
    case OP_mul: r = x * y; break;
    case OP_div: r = x / y; break;
    case OP_mod: r = fmod(x, y); break;
    case OP_pow: r = pow(x, y); break;
    case OP_and: return push_value(c, JS_NewInt32(c->ctx, ia & ib));
    case OP_or: return push_value(c, JS_NewInt32(c->ctx, ia | ib));
    case OP_xor: return push_value(c, JS_NewInt32(c->ctx, ia ^ ib));
    case OP_shl: return push_value(c, JS_NewInt32(c->ctx, static_cast<int32_t>(static_cast<uint32_t>(ia) << (ib & 31))));
    case OP_sar: return push_value(c, JS_NewInt32(c->ctx, ia >> (ib & 31)));
    case OP_shr: return push_value(c, JS_NewInt32(c->ctx, static_cast<int32_t>(static_cast<uint32_t>(ia) >> (ib & 31))));
    default:
        c->bail = 1;
        return 1;
    }

    return push_value(c, JS_NewFloat64(c->ctx, r));
}

extern "C" int wg_jsjit_unary(JitCtx *c, int op)
{
    if(c->sp < 1)
    {
        c->bail = 1;
        return 1;
    }
    JSValue v = c->stack[c->sp - 1];
    if(!is_number(v))
    {
        c->bail = 1;
        return 1;
    }
    double x = 0;
    if(!value_to_double(c->ctx, v, &x))
    {
        c->bail = 1;
        return 1;
    }

    JSValue r;
    if(op == OP_neg)
        r = JS_NewFloat64(c->ctx, -x);
    else if(op == OP_inc)
        r = JS_NewFloat64(c->ctx, x + 1.0);
    else if(op == OP_dec)
        r = JS_NewFloat64(c->ctx, x - 1.0);
    else
    {
        c->bail = 1;
        return 1;
    }

    c->stack[c->sp - 1] = r;
    JS_FreeValue(c->ctx, v);
    return 0;
}

extern "C" int wg_jsjit_compare(JitCtx *c, int op)
{
        if(c->sp < 2)
    {
        c->bail = 1;
        return 1;
    }
    JSValue a = c->stack[c->sp - 2];
    JSValue b = c->stack[c->sp - 1];
    if(!is_number(a) || !is_number(b))
    {
        c->bail = 1;
        return 1;
    }
    double x = 0, y = 0;
    if(!value_to_double(c->ctx, a, &x) || !value_to_double(c->ctx, b, &y))
    {
        c->bail = 1;
        return 1;
    }

    c->sp -= 2;
    JS_FreeValue(c->ctx, a);
    JS_FreeValue(c->ctx, b);

    bool r = false;
    switch(op)
    {
    case OP_lt: r = x < y; break;
    case OP_lte: r = x <= y; break;
    case OP_gt: r = x > y; break;
    case OP_gte: r = x >= y; break;
    case OP_eq:
    case OP_strict_eq: r = x == y; break;
    case OP_neq:
    case OP_strict_neq: r = x != y; break;
    default:
        c->bail = 1;
        return 1;
    }
    return push_value(c, JS_NewBool(c->ctx, r));
}

extern "C" int wg_jsjit_cond(JitCtx *c)
{
        if(c->sp < 1)
    {
        c->bail = 1;
        return 2;
    }
    JSValue v = c->stack[--c->sp];
    int tag = JS_VALUE_GET_TAG(v);
    if(tag == JS_TAG_UNINITIALIZED || tag == JS_TAG_EXCEPTION)
    {
        JS_FreeValue(c->ctx, v);
        c->bail = 1;
        return 2;
    }
    int b = JS_ToBool(c->ctx, v);
    JS_FreeValue(c->ctx, v);
    if(b < 0)
    {
        JSValue exc = JS_GetException(c->ctx);
        JS_FreeValue(c->ctx, exc);
        c->bail = 1;
        return 2;
    }
    return b;
}

extern "C" int wg_jsjit_local_arith(JitCtx *c, int op, int idx)
{
        if(idx < 0 || idx >= c->var_count)
    {
        c->bail = 1;
        return 1;
    }

    JSValue v = c->var_buf[idx];
    if(!is_number(v))
    {
        c->bail = 1;
        return 1;
    }

    double x = 0;
    if(!value_to_double(c->ctx, v, &x))
    {
        c->bail = 1;
        return 1;
    }

    double r = 0;
    if(op == OP_inc_loc)
        r = x + 1.0;
    else if(op == OP_dec_loc)
        r = x - 1.0;
    else if(op == OP_add_loc)
    {
        if(c->sp < 1 || !is_number(c->stack[c->sp - 1]))
        {
            c->bail = 1;
            return 1;
        }
        double y = 0;
        if(!value_to_double(c->ctx, c->stack[c->sp - 1], &y))
        {
            c->bail = 1;
            return 1;
        }
        c->sp--;
        JS_FreeValue(c->ctx, c->stack[c->sp]);
        r = x + y;
    }
    else
    {
        c->bail = 1;
        return 1;
    }

    JS_FreeValue(c->ctx, v);
    c->var_buf[idx] = JS_NewFloat64(c->ctx, r);
    return 0;
}

extern "C" int wg_jsjit_tick(JitCtx *c)
{
        if(c->fuel <= 0)
    {
        c->bail = 1;
        return 1;
    }
    c->fuel--;
    return 0;
}

extern "C" int wg_jsjit_add_loc(JitCtx *c, int idx)
{
    return wg_jsjit_local_arith(c, OP_add_loc, idx);
}

extern "C" int wg_jsjit_inc_loc(JitCtx *c, int idx)
{
    return wg_jsjit_local_arith(c, OP_inc_loc, idx);
}

extern "C" int wg_jsjit_dec_loc(JitCtx *c, int idx)
{
    return wg_jsjit_local_arith(c, OP_dec_loc, idx);
}

extern "C" int wg_jsjit_return_value(JitCtx *c)
{
    if(c->sp < 1)
    {
        c->bail = 1;
        return 1;
    }
    JSValue v = c->stack[c->sp - 1];
    int tag = JS_VALUE_GET_TAG(v);
    if(tag == JS_TAG_UNINITIALIZED || tag == JS_TAG_EXCEPTION)
    {
        c->bail = 1;
        return 1;
    }
    c->out = c->stack[--c->sp];
    return 0;
}

extern "C" int wg_jsjit_return_undef(JitCtx *c)
{
    c->out = JS_UNDEFINED;
    return 0;
}

extern "C" int wg_jsjit_bail(JitCtx *c)
{
    c->bail = 1;
    restore_frame(c);
    return 0;
}

// ---- code generation -------------------------------------------------------

void emit_check_bail(sljit_compiler *cc, std::vector<sljit_jump *> &bail_jumps)
{
    sljit_jump *j = sljit_emit_cmp(cc, SLJIT_NOT_EQUAL, SLJIT_R0, 0, SLJIT_IMM, 0);
    if(j)
        bail_jumps.push_back(j);
}

static void sync_sp(sljit_compiler *cc);
static void reload_sp(sljit_compiler *cc);

void emit_call(sljit_compiler *cc, sljit_sw fn, bool with_arg, sljit_sw arg)
{
    sync_sp(cc);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_S0, 0);
    if(with_arg)
        sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R1, 0, SLJIT_IMM, arg);
    sljit_emit_icall(cc, SLJIT_CALL, with_arg ? SLJIT_ARGS2(W, P, W) : SLJIT_ARGS1(W, P),
                     SLJIT_IMM, fn);
    reload_sp(cc);
}

// ---- inline int/local fast paths ------------------------------------------
//
// A baseline JIT that calls one C helper per bytecode is slower than QuickJS's
// direct-threaded interpreter.  The hot numeric/local operations therefore get
// a machine-code fast path; only the uncommon tag/overflow/capacity case goes
// through the old helper.  This is deliberately still a guarded baseline, not
// an optimizing compiler.
// 每个字节码调用一个C帮助的基线JIT比QuickJS慢
// 直线翻译。 因此,热数/局部操作得到
// 机器码快速路径;只有不寻常的标记/流/容量大小写
// 通过老帮手。 这还是个防守的基线 不是
// 优化编译器。

static_assert(sizeof(JSValue) == 16, "QuickJS JSValue layout changed");
static_assert(offsetof(JSValue, tag) == 8, "QuickJS JSValue tag offset changed");

static const sljit_sw OFF_SP          = static_cast<sljit_sw>(offsetof(JitCtx, sp));
static const sljit_sw OFF_FUEL        = static_cast<sljit_sw>(offsetof(JitCtx, fuel));
static const sljit_sw OFF_BACK        = static_cast<sljit_sw>(offsetof(JitCtx, bail));
static const sljit_sw OFF_STACK_DATA  = static_cast<sljit_sw>(offsetof(JitCtx, stack_data));
static const sljit_sw OFF_STACK_SIZE  = static_cast<sljit_sw>(offsetof(JitCtx, stack_size));
static const sljit_sw OFF_VAR_BUF     = static_cast<sljit_sw>(offsetof(JitCtx, var_buf));
static const sljit_sw OFF_VAR_COUNT   = static_cast<sljit_sw>(offsetof(JitCtx, var_count));
static const sljit_sw OFF_ARG_BUF     = static_cast<sljit_sw>(offsetof(JitCtx, arg_buf));
static const sljit_sw OFF_ARG_COUNT   = static_cast<sljit_sw>(offsetof(JitCtx, arg_count));
static const sljit_sw OFF_CPOOL       = static_cast<sljit_sw>(offsetof(JitCtx, cpool));
static const sljit_sw OFF_CPOOL_COUNT = static_cast<sljit_sw>(offsetof(JitCtx, cpool_count));
static const sljit_sw OFF_FSTACK_DATA = static_cast<sljit_sw>(offsetof(JitCtx, fstack_data));
static const sljit_sw OFF_FVAR_DATA   = static_cast<sljit_sw>(offsetof(JitCtx, fvar_data));
static const sljit_sw OFF_FARG_DATA   = static_cast<sljit_sw>(offsetof(JitCtx, farg_data));
static const sljit_sw OFF_FDEF_DATA   = static_cast<sljit_sw>(offsetof(JitCtx, fdef_data));
static const sljit_sw OFF_FSP         = static_cast<sljit_sw>(offsetof(JitCtx, fsp));

static void load_i32(sljit_compiler *cc, sljit_s32 dst, sljit_sw off)
{
    sljit_emit_op1(cc, SLJIT_MOV_S32, dst, 0, SLJIT_MEM1(SLJIT_S0), off);
}

static void load_ptr(sljit_compiler *cc, sljit_s32 dst, sljit_sw off)
{
    sljit_emit_op1(cc, SLJIT_MOV_P, dst, 0, SLJIT_MEM1(SLJIT_S0), off);
}

static void store_i32(sljit_compiler *cc, sljit_s32 src, sljit_sw off)
{
    sljit_emit_op1(cc, SLJIT_MOV32, SLJIT_MEM1(SLJIT_S0), off, src, 0);
}

// dst = &stack[0] + delta slots; SLJIT_S1 is the stack base, S2 the current
// stack pointer.  Keeping these in callee-saved registers removes the
// repeated "load sp / shift / load base" sequence from every bytecode.
// dst = &stack [0] + 三角槽; SLJIT  S1 是堆栈基, S2 是电流
// 堆栈指针。 保存在被调用保存的登记册中可以删除
// 从每个字节代码中重复“ load sp / shift / load base” 序列 。
static void stack_slot(sljit_compiler *cc, sljit_s32 dst, int delta)
{
    sljit_emit_op1(cc, SLJIT_MOV, dst, 0, SLJIT_S2, 0);
    if(delta)
        sljit_emit_op2(cc, SLJIT_ADD, dst, 0, dst, 0, SLJIT_IMM, delta * 16);
}

static void sync_sp(sljit_compiler *cc)
{
    sljit_emit_op2(cc, SLJIT_SUB, SLJIT_R1, 0, SLJIT_S2, 0, SLJIT_S1, 0);
    sljit_emit_op2(cc, SLJIT_LSHR, SLJIT_R1, 0, SLJIT_R1, 0, SLJIT_IMM, 4);
    store_i32(cc, SLJIT_R1, OFF_SP);
}

static void reload_sp(sljit_compiler *cc)
{
    load_i32(cc, SLJIT_R1, OFF_SP);
    sljit_emit_op2(cc, SLJIT_SHL, SLJIT_R1, 0, SLJIT_R1, 0, SLJIT_IMM, 4);
    sljit_emit_op2(cc, SLJIT_ADD, SLJIT_S2, 0, SLJIT_S1, 0, SLJIT_R1, 0);
}

static void cmp_to(sljit_compiler *cc, sljit_s32 type,
                   sljit_s32 lhs, sljit_s32 lhs_imm, sljit_s32 rhs, sljit_sw rhs_imm,
                   std::vector<sljit_jump *> &out, bool &failed)
{
    sljit_jump *j = sljit_emit_cmp(cc, type, lhs, lhs_imm, rhs, rhs_imm);
    if(!j)
        failed = true;
    else
        out.push_back(j);
}

static void finish_fast_path(sljit_compiler *cc,
                             std::vector<sljit_jump *> &slow_jumps,
                             sljit_sw helper, bool with_arg, sljit_sw arg,
                             std::vector<sljit_jump *> &bail_jumps, bool &failed)
{
    if(failed)
        return;
    sljit_jump *to_done = sljit_emit_jump(cc, SLJIT_JUMP);
    sljit_label *slow = sljit_emit_label(cc);
    if(!to_done || !slow)
    {
        failed = true;
        return;
    }
    for(sljit_jump *j : slow_jumps)
        sljit_set_label(j, slow);
    emit_call(cc, helper, with_arg, arg);
    emit_check_bail(cc, bail_jumps);
    sljit_label *done = sljit_emit_label(cc);
    if(!done)
    {
        failed = true;
        return;
    }
    sljit_set_label(to_done, done);
}

static void emit_tick_fast(sljit_compiler *cc, std::vector<sljit_jump *> &bail_jumps, bool &failed)
{
    load_i32(cc, SLJIT_R1, OFF_FUEL);
    sljit_emit_op2(cc, SLJIT_SUB, SLJIT_R1, 0, SLJIT_R1, 0, SLJIT_IMM, 1);
    store_i32(cc, SLJIT_R1, OFF_FUEL);
    cmp_to(cc, SLJIT_LESS_EQUAL, SLJIT_R1, 0, SLJIT_IMM, 0, bail_jumps, failed);
}

static void emit_get_buf_fast(sljit_compiler *cc, int idx, sljit_sw buf_off, sljit_sw count_off,
                              sljit_sw helper, std::vector<sljit_jump *> &bail_jumps, bool &failed)
{
    std::vector<sljit_jump *> slow;

    // Slow path when count is not greater than index
    // count <= idx 时走慢路径
    load_i32(cc, SLJIT_R1, count_off);
    cmp_to(cc, SLJIT_LESS_EQUAL, SLJIT_R1, 0, SLJIT_IMM, idx, slow, failed);
    if(failed) return;

    // sp >= stack_size -> slow
    // sp QQ 堆栈  大小 - > 缓慢
    load_i32(cc, SLJIT_R1, OFF_STACK_SIZE);
    sljit_emit_op2(cc, SLJIT_SHL, SLJIT_R1, 0, SLJIT_R1, 0, SLJIT_IMM, 4);
    sljit_emit_op2(cc, SLJIT_ADD, SLJIT_R2, 0, SLJIT_S1, 0, SLJIT_R1, 0);
    cmp_to(cc, SLJIT_GREATER_EQUAL, SLJIT_S2, 0, SLJIT_R2, 0, slow, failed);
    if(failed) return;

    load_ptr(cc, SLJIT_R3, buf_off);
    sljit_emit_op2(cc, SLJIT_ADD, SLJIT_R3, 0, SLJIT_R3, 0, SLJIT_IMM, idx * 16);
    // Ref-counted values need JS_DupValue, so only non-ref tags copy inline.
    // 复数值需要JS DupValue,所以只有非复数标记复制内线.
    sljit_emit_op1(cc, SLJIT_MOV_S32, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_R3), 8);
    cmp_to(cc, SLJIT_LESS, SLJIT_R0, 0, SLJIT_IMM, 0, slow, failed);
    if(failed) return;

    stack_slot(cc, SLJIT_R4, 0);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_R3), 0);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_MEM1(SLJIT_R4), 0, SLJIT_R0, 0);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_R3), 8);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_MEM1(SLJIT_R4), 8, SLJIT_R0, 0);
    sljit_emit_op2(cc, SLJIT_ADD, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 16);

    finish_fast_path(cc, slow, helper, true, idx,
                     bail_jumps, failed);
}

static void emit_put_buf_fast(sljit_compiler *cc, int idx, sljit_sw buf_off, sljit_sw count_off,
                              bool pop, sljit_sw put_helper, sljit_sw set_helper,
                              std::vector<sljit_jump *> &bail_jumps, bool &failed)
{
    std::vector<sljit_jump *> slow;

    cmp_to(cc, SLJIT_LESS_EQUAL, SLJIT_S2, 0, SLJIT_S1, 0, slow, failed);
    if(failed) return;
    load_i32(cc, SLJIT_R1, count_off);
    cmp_to(cc, SLJIT_LESS_EQUAL, SLJIT_R1, 0, SLJIT_IMM, idx, slow, failed);
    if(failed) return;

    stack_slot(cc, SLJIT_R3, -1);
    load_ptr(cc, SLJIT_R4, buf_off);
    sljit_emit_op2(cc, SLJIT_ADD, SLJIT_R4, 0, SLJIT_R4, 0, SLJIT_IMM, idx * 16);

    // Both old destination and source must be non-ref-counted; otherwise the
    // helper has to free/dup correctly.
    // 旧目的地和来源都必须不重新计算;否则
    // 帮助者必须正确释放/ dup 。
    sljit_emit_op1(cc, SLJIT_MOV_S32, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_R3), 8);
    cmp_to(cc, SLJIT_LESS, SLJIT_R0, 0, SLJIT_IMM, 0, slow, failed);
    if(failed) return;
    sljit_emit_op1(cc, SLJIT_MOV_S32, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_R4), 8);
    cmp_to(cc, SLJIT_LESS, SLJIT_R0, 0, SLJIT_IMM, 0, slow, failed);
    if(failed) return;

    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_R3), 0);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_MEM1(SLJIT_R4), 0, SLJIT_R0, 0);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_R3), 8);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_MEM1(SLJIT_R4), 8, SLJIT_R0, 0);

    if(pop)
        sljit_emit_op2(cc, SLJIT_SUB, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 16);

    finish_fast_path(cc, slow, pop ? put_helper : set_helper,
                     true, idx, bail_jumps, failed);
}

static void emit_push_i32_fast(sljit_compiler *cc, int32_t v,
                               std::vector<sljit_jump *> &bail_jumps, bool &failed)
{
    std::vector<sljit_jump *> slow;
    load_i32(cc, SLJIT_R1, OFF_STACK_SIZE);
    sljit_emit_op2(cc, SLJIT_SHL, SLJIT_R1, 0, SLJIT_R1, 0, SLJIT_IMM, 4);
    sljit_emit_op2(cc, SLJIT_ADD, SLJIT_R2, 0, SLJIT_S1, 0, SLJIT_R1, 0);
    cmp_to(cc, SLJIT_GREATER_EQUAL, SLJIT_S2, 0, SLJIT_R2, 0, slow, failed);
    if(failed) return;
    stack_slot(cc, SLJIT_R4, 0);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_MEM1(SLJIT_R4), 0, SLJIT_IMM,
                   (sljit_sw) (uint32_t) v);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_MEM1(SLJIT_R4), 8, SLJIT_IMM, 0);
    sljit_emit_op2(cc, SLJIT_ADD, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 16);
    finish_fast_path(cc, slow, SLJIT_FUNC_ADDR(wg_jsjit_push_i32), true, v,
                     bail_jumps, failed);
}

static void emit_binary_int_fast(sljit_compiler *cc, int op,
                                 std::vector<sljit_jump *> &bail_jumps, bool &failed)
{
    std::vector<sljit_jump *> slow;
    sljit_emit_op2(cc, SLJIT_ADD, SLJIT_R2, 0, SLJIT_S1, 0, SLJIT_IMM, 32);
    cmp_to(cc, SLJIT_LESS, SLJIT_S2, 0, SLJIT_R2, 0, slow, failed);
    if(failed) return;

    stack_slot(cc, SLJIT_R3, -2);
    sljit_emit_op1(cc, SLJIT_MOV_S32, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_R3), 8);
    cmp_to(cc, SLJIT_NOT_EQUAL, SLJIT_R0, 0, SLJIT_IMM, 0, slow, failed);
    if(failed) return;
    sljit_emit_op1(cc, SLJIT_MOV_S32, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_R3), 16 + 8);
    cmp_to(cc, SLJIT_NOT_EQUAL, SLJIT_R0, 0, SLJIT_IMM, 0, slow, failed);
    if(failed) return;

    sljit_emit_op1(cc, SLJIT_MOV_S32, SLJIT_R1, 0, SLJIT_MEM1(SLJIT_R3), 0);
    sljit_emit_op1(cc, SLJIT_MOV_S32, SLJIT_R2, 0, SLJIT_MEM1(SLJIT_R3), 16);
    sljit_emit_op2(cc, op == OP_add ? SLJIT_ADD : (op == OP_sub ? SLJIT_SUB : SLJIT_MUL),
                   SLJIT_R1, 0, SLJIT_R1, 0, SLJIT_R2, 0);
    cmp_to(cc, SLJIT_GREATER, SLJIT_R1, 0, SLJIT_IMM, 2147483647LL, slow, failed);
    if(failed) return;
    cmp_to(cc, SLJIT_LESS, SLJIT_R1, 0, SLJIT_IMM, -2147483648LL, slow, failed);
    if(failed) return;

    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_MEM1(SLJIT_R3), 0, SLJIT_R1, 0);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_MEM1(SLJIT_R3), 8, SLJIT_IMM, 0);
    sljit_emit_op2(cc, SLJIT_SUB, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 16);

    finish_fast_path(cc, slow, SLJIT_FUNC_ADDR(wg_jsjit_binary), true, op,
                     bail_jumps, failed);
}

static void emit_add_loc_fast(sljit_compiler *cc, int idx,
                              std::vector<sljit_jump *> &bail_jumps, bool &failed)
{
    std::vector<sljit_jump *> slow;
    load_i32(cc, SLJIT_R1, OFF_VAR_COUNT);
    cmp_to(cc, SLJIT_LESS_EQUAL, SLJIT_R1, 0, SLJIT_IMM, idx, slow, failed);
    if(failed) return;
    cmp_to(cc, SLJIT_LESS_EQUAL, SLJIT_S2, 0, SLJIT_S1, 0, slow, failed);
    if(failed) return;

    load_ptr(cc, SLJIT_R3, OFF_VAR_BUF);
    sljit_emit_op2(cc, SLJIT_ADD, SLJIT_R3, 0, SLJIT_R3, 0, SLJIT_IMM, idx * 16);
    sljit_emit_op1(cc, SLJIT_MOV_S32, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_R3), 8);
    cmp_to(cc, SLJIT_NOT_EQUAL, SLJIT_R0, 0, SLJIT_IMM, 0, slow, failed);
    if(failed) return;
    stack_slot(cc, SLJIT_R4, -1);
    sljit_emit_op1(cc, SLJIT_MOV_S32, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_R4), 8);
    cmp_to(cc, SLJIT_NOT_EQUAL, SLJIT_R0, 0, SLJIT_IMM, 0, slow, failed);
    if(failed) return;

    sljit_emit_op1(cc, SLJIT_MOV_S32, SLJIT_R1, 0, SLJIT_MEM1(SLJIT_R3), 0);
    sljit_emit_op1(cc, SLJIT_MOV_S32, SLJIT_R2, 0, SLJIT_MEM1(SLJIT_R4), 0);
    sljit_emit_op2(cc, SLJIT_ADD, SLJIT_R1, 0, SLJIT_R1, 0, SLJIT_R2, 0);
    cmp_to(cc, SLJIT_GREATER, SLJIT_R1, 0, SLJIT_IMM, 2147483647LL, slow, failed);
    if(failed) return;
    cmp_to(cc, SLJIT_LESS, SLJIT_R1, 0, SLJIT_IMM, -2147483648LL, slow, failed);
    if(failed) return;

    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_MEM1(SLJIT_R3), 0, SLJIT_R1, 0);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_MEM1(SLJIT_R3), 8, SLJIT_IMM, 0);
    sljit_emit_op2(cc, SLJIT_SUB, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 16);

    finish_fast_path(cc, slow, SLJIT_FUNC_ADDR(wg_jsjit_add_loc), true, idx,
                     bail_jumps, failed);
}

static void emit_inc_loc_fast(sljit_compiler *cc, int idx, int delta,
                              std::vector<sljit_jump *> &bail_jumps, bool &failed)
{
    std::vector<sljit_jump *> slow;
    load_i32(cc, SLJIT_R1, OFF_VAR_COUNT);
    cmp_to(cc, SLJIT_LESS_EQUAL, SLJIT_R1, 0, SLJIT_IMM, idx, slow, failed);
    if(failed) return;
    load_ptr(cc, SLJIT_R3, OFF_VAR_BUF);
    sljit_emit_op2(cc, SLJIT_ADD, SLJIT_R3, 0, SLJIT_R3, 0, SLJIT_IMM, idx * 16);
    sljit_emit_op1(cc, SLJIT_MOV_S32, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_R3), 8);
    cmp_to(cc, SLJIT_NOT_EQUAL, SLJIT_R0, 0, SLJIT_IMM, 0, slow, failed);
    if(failed) return;
    sljit_emit_op1(cc, SLJIT_MOV_S32, SLJIT_R1, 0, SLJIT_MEM1(SLJIT_R3), 0);
    sljit_emit_op2(cc, delta > 0 ? SLJIT_ADD : SLJIT_SUB, SLJIT_R1, 0,
                   SLJIT_R1, 0, SLJIT_IMM, delta > 0 ? delta : -delta);
    cmp_to(cc, SLJIT_GREATER, SLJIT_R1, 0, SLJIT_IMM, 2147483647LL, slow, failed);
    if(failed) return;
    cmp_to(cc, SLJIT_LESS, SLJIT_R1, 0, SLJIT_IMM, -2147483648LL, slow, failed);
    if(failed) return;
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_MEM1(SLJIT_R3), 0, SLJIT_R1, 0);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_MEM1(SLJIT_R3), 8, SLJIT_IMM, 0);

    sljit_sw helper = delta > 0 ? SLJIT_FUNC_ADDR(wg_jsjit_inc_loc)
                                : SLJIT_FUNC_ADDR(wg_jsjit_dec_loc);
    finish_fast_path(cc, slow, helper, true, idx, bail_jumps, failed);
}

static void emit_compare_int_fast(sljit_compiler *cc, int op,
                                  std::vector<sljit_jump *> &bail_jumps, bool &failed)
{
    std::vector<sljit_jump *> slow;
    sljit_emit_op2(cc, SLJIT_ADD, SLJIT_R2, 0, SLJIT_S1, 0, SLJIT_IMM, 32);
    cmp_to(cc, SLJIT_LESS, SLJIT_S2, 0, SLJIT_R2, 0, slow, failed);
    if(failed) return;
    stack_slot(cc, SLJIT_R3, -2);
    sljit_emit_op1(cc, SLJIT_MOV_S32, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_R3), 8);
    cmp_to(cc, SLJIT_NOT_EQUAL, SLJIT_R0, 0, SLJIT_IMM, 0, slow, failed);
    if(failed) return;
    sljit_emit_op1(cc, SLJIT_MOV_S32, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_R3), 16 + 8);
    cmp_to(cc, SLJIT_NOT_EQUAL, SLJIT_R0, 0, SLJIT_IMM, 0, slow, failed);
    if(failed) return;

    sljit_emit_op1(cc, SLJIT_MOV_S32, SLJIT_R1, 0, SLJIT_MEM1(SLJIT_R3), 0);
    sljit_emit_op1(cc, SLJIT_MOV_S32, SLJIT_R2, 0, SLJIT_MEM1(SLJIT_R3), 16);
    sljit_s32 cond = SLJIT_SIG_LESS;
    if(op == OP_lte) cond = SLJIT_SIG_LESS_EQUAL;
    else if(op == OP_gt) cond = SLJIT_SIG_GREATER;
    else if(op == OP_gte) cond = SLJIT_SIG_GREATER_EQUAL;

    // Produce a 0/1 boolean without SLJIT's conditional-select path.
    // 没有 SLJIT 的有条件选择路径, 生产0/1布尔 。
    sljit_jump *true_j = sljit_emit_cmp(cc, cond, SLJIT_R1, 0, SLJIT_R2, 0);
    if(!true_j) { failed = true; return; }
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_IMM, 0);
    sljit_jump *to_common = sljit_emit_jump(cc, SLJIT_JUMP);
    sljit_label *true_label = sljit_emit_label(cc);
    if(!to_common || !true_label) { failed = true; return; }
    sljit_set_label(true_j, true_label);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_IMM, 1);
    sljit_label *common = sljit_emit_label(cc);
    if(!common) { failed = true; return; }
    sljit_set_label(to_common, common);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_MEM1(SLJIT_R3), 0, SLJIT_R0, 0);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_MEM1(SLJIT_R3), 8, SLJIT_IMM, 1);
    sljit_emit_op2(cc, SLJIT_SUB, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 16);

    finish_fast_path(cc, slow, SLJIT_FUNC_ADDR(wg_jsjit_compare), true, op,
                     bail_jumps, failed);
}

static void emit_if_fast(sljit_compiler *cc, const Instr &ii,
                         std::vector<sljit_jump *> &bail_jumps,
                         std::vector<std::pair<sljit_jump *, int>> &branch_jumps,
                         bool &failed)
{
    std::vector<sljit_jump *> slow_jumps;
    cmp_to(cc, SLJIT_LESS_EQUAL, SLJIT_S2, 0, SLJIT_S1, 0, slow_jumps, failed);
    if(failed) return;
    stack_slot(cc, SLJIT_R3, -1);
    sljit_emit_op1(cc, SLJIT_MOV_S32, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_R3), 8);
    // JS_TAG_INT (0) or JS_TAG_BOOL (1) are safe inline truthiness inputs.
    // JS TAG INT(0)或JS TAG BOOL(1)是安全的内在真实性输入.
    cmp_to(cc, SLJIT_GREATER, SLJIT_R0, 0, SLJIT_IMM, 1, slow_jumps, failed);
    if(failed) return;
    cmp_to(cc, SLJIT_LESS, SLJIT_R0, 0, SLJIT_IMM, 0, slow_jumps, failed);
    if(failed) return;

    sljit_emit_op1(cc, SLJIT_MOV_S32, SLJIT_R1, 0, SLJIT_MEM1(SLJIT_R3), 0);
    sljit_emit_op2(cc, SLJIT_SUB, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 16);
    if(ii.target <= ii.off)
        emit_tick_fast(cc, bail_jumps, failed);
    if(failed) return;
    bool jump_on_true = (ii.op == OP_if_true || ii.op == OP_if_true8);
    sljit_jump *j = sljit_emit_cmp(cc, jump_on_true ? SLJIT_NOT_EQUAL : SLJIT_EQUAL,
                                   SLJIT_R1, 0, SLJIT_IMM, 0);
    if(!j) { failed = true; return; }
    branch_jumps.push_back({j, ii.target});

    if(failed) return;
    sljit_jump *to_done = sljit_emit_jump(cc, SLJIT_JUMP);
    sljit_label *slow_label = sljit_emit_label(cc);
    if(!to_done || !slow_label) { failed = true; return; }
    for(sljit_jump *sj : slow_jumps)
        sljit_set_label(sj, slow_label);
    emit_call(cc, SLJIT_FUNC_ADDR(wg_jsjit_cond), false, 0);
    sljit_jump *invalid = sljit_emit_cmp(cc, SLJIT_EQUAL, SLJIT_R0, 0, SLJIT_IMM, 2);
    if(!invalid) { failed = true; return; }
    bail_jumps.push_back(invalid);
    sljit_jump *sj = sljit_emit_cmp(cc, jump_on_true ? SLJIT_NOT_EQUAL : SLJIT_EQUAL,
                                   SLJIT_R0, 0, SLJIT_IMM, 0);
    if(!sj) { failed = true; return; }
    branch_jumps.push_back({sj, ii.target});
    sljit_label *done = sljit_emit_label(cc);
    if(!done) { failed = true; return; }
    sljit_set_label(to_done, done);
}


// ---- unboxed numeric code (P0..P4) -----------------------------------------
//
// The template above still pays for a 16-byte JSValue, a tag check and often a
// helper call on every hot numeric bytecode.  QuickJS's own interpreter does
// the same tag check, so a template cannot win on arithmetic loops.  The
// second tier below compiles a numeric-only function into raw double
// operations:
// 上面的模板仍然支付一个16字节的JSValue,一个标记检查,并且经常是
// 帮助者调用每个热数字节代码 。 QuickJS 的自译自审
// 相同的标记检查,因此模板无法在算术循环上获胜。 这个
// 下面的第二层将一个仅数函数编译成原始的双数
// 操作 :
//
// * locals/arguments are doubles in a private frame (P2)
// * the hottest three locals stay in floating-point registers (P4)
// * comparison + if_false/if_true becomes one compare + branch (P3)
// * add_loc / inc_loc / dec_loc are direct register arithmetic (P3)
// * a loop back-edge decrements a register-held fuel counter, not memory
// * 本地人/参数在私人框架(P2)中为双倍
// * 最热的三名当地人留在浮点登记册(P4)
// * 比较 + 如果  假/ if  true 变成一个比较 + 分支 (P3)
// * 添加 loc / inc loc / dec loc 是直接注册算术(P3)
// * 一个循环的后端减速器 一个寄存器持有的燃料计数器,而不是内存
//
// A non-number argument/local or an unsupported opcode simply leaves the
// function in the interpreter; generated code never speculates past a guard.
// 非数字参数/ 本地或不支持的 opcode 只需离开
// 函数在解释器中;生成的代码从不猜测过一个守护符。

static sljit_s32 numeric_local_freg(int idx)
{
    return idx >= 0 && idx < 3 ? (SLJIT_FR0 + idx) : -1;
}

static void emit_numeric_tick(sljit_compiler *cc, std::vector<sljit_jump *> &bail_jumps)
{
    // Fuel is checked once every 1024 backedges, matching quickjs-jit's
    // LOOP_POLL_INTERVAL.  S4 holds the remaining ticks in this chunk.
    // 每1024个后缘检查一次燃料 匹配快速JJT
    // LOOP POLL INTERVAL (英语). S4把剩下的虱子放在这里
    sljit_emit_op2(cc, SLJIT_SUB | SLJIT_SET_Z, SLJIT_S4, 0, SLJIT_S4, 0, SLJIT_IMM, 1);
    sljit_jump *skip = sljit_emit_jump(cc, SLJIT_NOT_ZERO);
    if(!skip)
        return;
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_S0, 0);
    sljit_emit_icall(cc, SLJIT_CALL, SLJIT_ARGS1(W, P), SLJIT_IMM,
                     SLJIT_FUNC_ADDR(wg_jsjit_refill_fuel));
    sljit_jump *exhausted = sljit_emit_cmp(cc, SLJIT_EQUAL, SLJIT_R0, 0, SLJIT_IMM, 0);
    if(exhausted)
        bail_jumps.push_back(exhausted);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_S4, 0, SLJIT_R0, 0);
    sljit_label *skip_label = sljit_emit_label(cc);
    if(skip_label)
        sljit_set_label(skip, skip_label);
}

static void emit_numeric_load_local(sljit_compiler *cc, int idx, int var_count,
                                    std::vector<sljit_jump *> &bail_jumps)
{
    sljit_s32 fr = numeric_local_freg(idx);
    load_ptr(cc, SLJIT_R4, OFF_FDEF_DATA);
    sljit_emit_op1(cc, SLJIT_MOV_U8, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_R4), idx);
    sljit_jump *j = sljit_emit_cmp(cc, SLJIT_EQUAL, SLJIT_R0, 0, SLJIT_IMM, 0);
    if(j)
        bail_jumps.push_back(j);

    if(fr >= 0)
        sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_MEM1(SLJIT_S2), 0, fr, 0);
    else
        sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_MEM1(SLJIT_S2), 0,
                        SLJIT_MEM1(SLJIT_S3), idx * 8);
    sljit_emit_op2(cc, SLJIT_ADD, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 8);
}

static void emit_numeric_store_local(sljit_compiler *cc, int idx, bool pop,
                                     std::vector<sljit_jump *> &bail_jumps)
{
    sljit_s32 fr = numeric_local_freg(idx);
    if(fr >= 0)
    {
        sljit_emit_fop1(cc, SLJIT_MOV_F64, fr, 0, SLJIT_MEM1(SLJIT_S2), -8);
    }
    else
    {
        sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR3, 0, SLJIT_MEM1(SLJIT_S2), -8);
        sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_MEM1(SLJIT_S3), idx * 8, SLJIT_FR3, 0);
    }
    load_ptr(cc, SLJIT_R4, OFF_FDEF_DATA);
    sljit_emit_op1(cc, SLJIT_MOV_U8, SLJIT_MEM1(SLJIT_R4), idx, SLJIT_IMM, 1);
    if(pop)
        sljit_emit_op2(cc, SLJIT_SUB, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 8);
}

static void emit_numeric_push_double(sljit_compiler *cc, double v)
{
    sljit_emit_fset64(cc, SLJIT_FR3, static_cast<sljit_f64>(v));
    sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_MEM1(SLJIT_S2), 0, SLJIT_FR3, 0);
    sljit_emit_op2(cc, SLJIT_ADD, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 8);
}

static void emit_numeric_push_local(sljit_compiler *cc, int idx, int var_count,
                                    std::vector<sljit_jump *> &bail_jumps)
{
    emit_numeric_load_local(cc, idx, var_count, bail_jumps);
}

static void emit_numeric_get_arg(sljit_compiler *cc, int idx)
{
    load_ptr(cc, SLJIT_R4, OFF_FARG_DATA);
    sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_MEM1(SLJIT_S2), 0,
                    SLJIT_MEM1(SLJIT_R4), idx * 8);
    sljit_emit_op2(cc, SLJIT_ADD, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 8);
}

static void emit_numeric_put_arg(sljit_compiler *cc, int idx, bool pop)
{
    load_ptr(cc, SLJIT_R4, OFF_FARG_DATA);
    sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_MEM1(SLJIT_R4), idx * 8,
                    SLJIT_MEM1(SLJIT_S2), -8);
    if(pop)
        sljit_emit_op2(cc, SLJIT_SUB, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 8);
}

static void emit_numeric_helper_binary(sljit_compiler *cc, sljit_sw helper, int op,
                                       std::vector<sljit_jump *> &bail_jumps,
                                       bool &failed)
{
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_MEM1(SLJIT_S0), OFF_FSP, SLJIT_S2, 0);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_S0, 0);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R1, 0, SLJIT_IMM, op);
    sljit_emit_icall(cc, SLJIT_CALL, SLJIT_ARGS2(W, P, W), SLJIT_IMM, helper);
    sljit_jump *bail = sljit_emit_cmp(cc, SLJIT_NOT_EQUAL, SLJIT_R0, 0, SLJIT_IMM, 0);
    if(bail)
        bail_jumps.push_back(bail);
    else
        failed = true;
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_S2, 0, SLJIT_MEM1(SLJIT_S0), OFF_FSP);
}

static void emit_numeric_helper_unary(sljit_compiler *cc, sljit_sw helper, int op,
                                      std::vector<sljit_jump *> &bail_jumps,
                                      bool &failed)
{
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_MEM1(SLJIT_S0), OFF_FSP, SLJIT_S2, 0);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_S0, 0);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R1, 0, SLJIT_IMM, op);
    sljit_emit_icall(cc, SLJIT_CALL, SLJIT_ARGS2(W, P, W), SLJIT_IMM, helper);
    sljit_jump *bail = sljit_emit_cmp(cc, SLJIT_NOT_EQUAL, SLJIT_R0, 0, SLJIT_IMM, 0);
    if(bail)
        bail_jumps.push_back(bail);
    else
        failed = true;
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_S2, 0, SLJIT_MEM1(SLJIT_S0), OFF_FSP);
}

static void emit_numeric_eq_branch(sljit_compiler *cc, int cmp_op, int branch_op,
                                   int target, int off,
                                   std::map<int, std::vector<sljit_jump *>> &forward_jumps,
                                   std::map<int, sljit_label *> &labels,
                                   std::vector<sljit_jump *> &bail_jumps)
{
    if(target <= off)
        emit_numeric_tick(cc, bail_jumps);
    sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR3, 0, SLJIT_MEM1(SLJIT_S2), -16);
    sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR4, 0, SLJIT_MEM1(SLJIT_S2), -8);
    sljit_emit_op2(cc, SLJIT_SUB, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 16);

    sljit_emit_fop1(cc, SLJIT_CMP_F64 | SLJIT_SET(SLJIT_ORDERED_EQUAL),
                    SLJIT_FR3, 0, SLJIT_FR4, 0);
    bool eq_op = (cmp_op == OP_eq || cmp_op == OP_strict_eq);
    bool want_true = (branch_op == OP_if_true || branch_op == OP_if_true8);
    bool jump_on_equal = eq_op == want_true;
    sljit_jump *j = sljit_emit_jump(cc, jump_on_equal ? SLJIT_ORDERED_EQUAL
                                                      : SLJIT_UNORDERED_OR_NOT_EQUAL);
    if(!j) return;
    auto it = labels.find(target);
    if(it != labels.end())
        sljit_set_label(j, it->second);
    else
        forward_jumps[target].push_back(j);
}

static void emit_numeric_binary(sljit_compiler *cc, int op)
{
    sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR3, 0, SLJIT_MEM1(SLJIT_S2), -16);
    sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR4, 0, SLJIT_MEM1(SLJIT_S2), -8);
    sljit_s32 sop = SLJIT_ADD_F64;
    if(op == OP_sub)
        sop = SLJIT_SUB_F64;
    else if(op == OP_mul)
        sop = SLJIT_MUL_F64;
    else if(op == OP_div)
        sop = SLJIT_DIV_F64;
    sljit_emit_fop2(cc, sop, SLJIT_FR3, 0, SLJIT_FR3, 0, SLJIT_FR4, 0);
    sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_MEM1(SLJIT_S2), -16, SLJIT_FR3, 0);
    sljit_emit_op2(cc, SLJIT_SUB, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 8);
}

static void emit_numeric_unary(sljit_compiler *cc, int op)
{
    sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR3, 0, SLJIT_MEM1(SLJIT_S2), -8);
    if(op == OP_neg)
        sljit_emit_fop1(cc, SLJIT_NEG_F64, SLJIT_FR3, 0, SLJIT_FR3, 0);
    else
    {
        sljit_emit_fset64(cc, SLJIT_FR4, 1.0);
        sljit_emit_fop2(cc, op == OP_inc ? SLJIT_ADD_F64 : SLJIT_SUB_F64,
                        SLJIT_FR3, 0, SLJIT_FR3, 0, SLJIT_FR4, 0);
    }
    sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_MEM1(SLJIT_S2), -8, SLJIT_FR3, 0);
}

static void emit_numeric_add_loc(sljit_compiler *cc, int idx, int var_count,
                                 std::vector<sljit_jump *> &bail_jumps)
{
    sljit_s32 fr = numeric_local_freg(idx);
    load_ptr(cc, SLJIT_R4, OFF_FDEF_DATA);
    sljit_emit_op1(cc, SLJIT_MOV_U8, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_R4), idx);
    sljit_jump *j = sljit_emit_cmp(cc, SLJIT_EQUAL, SLJIT_R0, 0, SLJIT_IMM, 0);
    if(j)
        bail_jumps.push_back(j);

    sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR4, 0, SLJIT_MEM1(SLJIT_S2), -8);
    if(fr >= 0)
        sljit_emit_fop2(cc, SLJIT_ADD_F64, fr, 0, fr, 0, SLJIT_FR4, 0);
    else
    {
        sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR3, 0, SLJIT_MEM1(SLJIT_S3), idx * 8);
        sljit_emit_fop2(cc, SLJIT_ADD_F64, SLJIT_FR3, 0, SLJIT_FR3, 0, SLJIT_FR4, 0);
        sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_MEM1(SLJIT_S3), idx * 8, SLJIT_FR3, 0);
    }
    sljit_emit_op2(cc, SLJIT_SUB, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 8);
}

static void emit_numeric_inc_loc(sljit_compiler *cc, int idx, int delta,
                                 std::vector<sljit_jump *> &bail_jumps)
{
    sljit_s32 fr = numeric_local_freg(idx);
    load_ptr(cc, SLJIT_R4, OFF_FDEF_DATA);
    sljit_emit_op1(cc, SLJIT_MOV_U8, SLJIT_R0, 0, SLJIT_MEM1(SLJIT_R4), idx);
    sljit_jump *j = sljit_emit_cmp(cc, SLJIT_EQUAL, SLJIT_R0, 0, SLJIT_IMM, 0);
    if(j)
        bail_jumps.push_back(j);

    sljit_emit_fset64(cc, SLJIT_FR4, static_cast<sljit_f64>(delta));
    if(fr >= 0)
        sljit_emit_fop2(cc, SLJIT_ADD_F64, fr, 0, fr, 0, SLJIT_FR4, 0);
    else
    {
        sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR3, 0, SLJIT_MEM1(SLJIT_S3), idx * 8);
        sljit_emit_fop2(cc, SLJIT_ADD_F64, SLJIT_FR3, 0, SLJIT_FR3, 0, SLJIT_FR4, 0);
        sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_MEM1(SLJIT_S3), idx * 8, SLJIT_FR3, 0);
    }
}

static void emit_numeric_compare_branch(sljit_compiler *cc, int cmp_op, int branch_op,
                                        int target, int off,
                                        std::map<int, std::vector<sljit_jump *>> &forward_jumps,
                                        std::map<int, sljit_label *> &labels,
                                        std::vector<sljit_jump *> &bail_jumps)
{
    if(target <= off)
        emit_numeric_tick(cc, bail_jumps);
    sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR3, 0, SLJIT_MEM1(SLJIT_S2), -16);
    sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR4, 0, SLJIT_MEM1(SLJIT_S2), -8);
    sljit_emit_op2(cc, SLJIT_SUB, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 16);
    // UCOMISD's flag layout is only safely exposed through ordered-less.
    // All four JS comparisons are therefore lowered to "x < y" (optionally
    // with the operands swapped) plus an unconditional jump, so no unsupported
    // odd float condition reaches sljit_emit_jump.
    // UCOMISD的旗帜布局仅通过无订单安全曝光.
    // 因此,所有四个联署材料的比较都降为“x < y”(可选)。
    // 加上无条件跳动,所以没有不支持
    // 奇数浮点条件达到sljit emit 跳.
    bool want_true = (branch_op == OP_if_true || branch_op == OP_if_true8);
    bool less_branch = (cmp_op == OP_lt && want_true) ||
                       (cmp_op == OP_lte && !want_true) ||
                       (cmp_op == OP_gt && want_true) ||
                       (cmp_op == OP_gte && !want_true);
    bool swap = (cmp_op == OP_gt || cmp_op == OP_lte);
    if(swap)
        sljit_emit_fop1(cc, SLJIT_CMP_F64 | SLJIT_SET(SLJIT_ORDERED_LESS),
                        SLJIT_FR4, 0, SLJIT_FR3, 0);
    else
        sljit_emit_fop1(cc, SLJIT_CMP_F64 | SLJIT_SET(SLJIT_ORDERED_LESS),
                        SLJIT_FR3, 0, SLJIT_FR4, 0);

    auto attach = [&](sljit_jump *j) {
        if(!j)
            return false;
        auto it = labels.find(target);
        if(it != labels.end())
            sljit_set_label(j, it->second);
        else
            forward_jumps[target].push_back(j);
        return true;
    };

    if(less_branch)
    {
        attach(sljit_emit_jump(cc, SLJIT_ORDERED_LESS));
    }
    else
    {
        sljit_jump *skip = sljit_emit_jump(cc, SLJIT_ORDERED_LESS);
        attach(sljit_emit_jump(cc, SLJIT_JUMP));
        sljit_label *skip_label = sljit_emit_label(cc);
        if(skip && skip_label)
            sljit_set_label(skip, skip_label);
    }
}

static void emit_numeric_if(sljit_compiler *cc, int branch_op, int target, int off,
                            std::map<int, std::vector<sljit_jump *>> &forward_jumps,
                            std::map<int, sljit_label *> &labels,
                            std::vector<sljit_jump *> &bail_jumps)
{
    if(target <= off)
        emit_numeric_tick(cc, bail_jumps);
    sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR3, 0, SLJIT_MEM1(SLJIT_S2), -8);
    sljit_emit_fset64(cc, SLJIT_FR4, 0.0);
    sljit_emit_op2(cc, SLJIT_SUB, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 8);
    bool want_true = (branch_op == OP_if_true || branch_op == OP_if_true8);
    sljit_emit_fop1(cc, SLJIT_CMP_F64 | SLJIT_SET(SLJIT_ORDERED_EQUAL),
                    SLJIT_FR3, 0, SLJIT_FR4, 0);

    if(want_true)
    {
        sljit_jump *j = sljit_emit_jump(cc, SLJIT_ORDERED_NOT_EQUAL);
        auto it = labels.find(target);
        if(it != labels.end()) sljit_set_label(j, it->second);
        else forward_jumps[target].push_back(j);
    }
    else
    {
        sljit_jump *j1 = sljit_emit_jump(cc, SLJIT_ORDERED_EQUAL);
        sljit_jump *j2 = sljit_emit_jump(cc, SLJIT_UNORDERED);
        auto it = labels.find(target);
        if(it != labels.end())
        {
            sljit_set_label(j1, it->second);
            sljit_set_label(j2, it->second);
        }
        else
        {
            forward_jumps[target].push_back(j1);
            forward_jumps[target].push_back(j2);
        }
    }
}

static bool numeric_validate(const wg_js_jit_frame *f, const std::vector<Instr> &ins,
                             const std::set<int> &targets)
{
    std::set<int> offsets;
    for(const Instr &ii : ins)
        offsets.insert(ii.off);
    for(int t : targets)
        if(offsets.find(t) == offsets.end())
            return false;

    for(size_t n = 0; n < ins.size(); n++)
    {
        const Instr &ii = ins[n];
        switch(ii.op)
        {
        case OP_push_minus1:
        case OP_push_0:
        case OP_push_1:
        case OP_push_2:
        case OP_push_3:
        case OP_push_4:
        case OP_push_5:
        case OP_push_6:
        case OP_push_7:
        case OP_push_i8:
        case OP_push_i16:
        case OP_push_i32:
        case OP_get_loc0_loc1:
        case OP_get_loc0:
        case OP_get_loc1:
        case OP_get_loc2:
        case OP_get_loc3:
        case OP_put_loc0:
        case OP_put_loc1:
        case OP_put_loc2:
        case OP_put_loc3:
        case OP_set_loc0:
        case OP_set_loc1:
        case OP_set_loc2:
        case OP_set_loc3:
        case OP_get_arg0:
        case OP_get_arg1:
        case OP_get_arg2:
        case OP_get_arg3:
        case OP_drop:
        case OP_dup:
        case OP_swap:
        case OP_nip:
        case OP_nip1:
        case OP_add:
        case OP_sub:
        case OP_mul:
        case OP_div:
        case OP_mod:
        case OP_pow:
        case OP_and:
        case OP_or:
        case OP_xor:
        case OP_shl:
        case OP_sar:
        case OP_shr:
        case OP_neg:
        case OP_inc:
        case OP_dec:
        case OP_not:
        case OP_lnot:
            break;
        case OP_eq:
        case OP_neq:
        case OP_strict_eq:
        case OP_strict_neq:
        {
            if(n + 1 >= ins.size())
                return false;
            const Instr &next = ins[n + 1];
            if(next.op != OP_if_true && next.op != OP_if_false &&
               next.op != OP_if_true8 && next.op != OP_if_false8)
                return false;
            if(targets.find(next.off) != targets.end())
                return false;
            break;
        }
        case OP_goto:
        case OP_goto8:
        case OP_goto16:
        case OP_return:
        case OP_return_undef:
        case OP_nop:
            break;
        case OP_push_const:
        case OP_push_const8:
        {
            int idx = ii.op == OP_push_const ? static_cast<int>(read_i32(f->bytecode + ii.off + 1))
                                             : static_cast<int>(read_u8(f->bytecode + ii.off + 1));
            if(idx < 0 || idx >= f->cpool_count || !is_number(static_cast<const JSValue *>(f->cpool)[idx]))
                return false;
            break;
        }
        case OP_get_loc:
        case OP_get_loc8:
        case OP_put_loc:
        case OP_put_loc8:
        case OP_set_loc:
        case OP_set_loc8:
        {
            int idx = ii.op == OP_get_loc || ii.op == OP_put_loc || ii.op == OP_set_loc
                          ? read_u16(f->bytecode + ii.off + 1)
                          : read_u8(f->bytecode + ii.off + 1);
            if(idx < 0 || idx >= f->var_count)
                return false;
            break;
        }
        case OP_get_arg:
        case OP_put_arg:
        case OP_set_arg:
        {
            int idx = read_u16(f->bytecode + ii.off + 1);
            if(idx < 0 || idx >= f->arg_count)
                return false;
            // Arguments are not written back to the QuickJS frame.  Reject a
            // function that mutates them so a later bail can never lose a
            // mutation when the interpreter restarts from the function entry.
            // 参数不写回QuickJS框架. 拒绝 a
            // 功能使其变异 这样以后的保释 永远不会失去一个
            // 当解释器从函数条目中重新启动时变换。
            if(ii.op != OP_get_arg)
                return false;
            break;
        }
        case OP_add_loc:
        case OP_inc_loc:
        case OP_dec_loc:
        {
            int idx = read_u8(f->bytecode + ii.off + 1);
            if(idx < 0 || idx >= f->var_count)
                return false;
            break;
        }
        case OP_lt:
        case OP_lte:
        case OP_gt:
        case OP_gte:
        {
            if(n + 1 >= ins.size())
                return false;
            const Instr &next = ins[n + 1];
            if(next.op != OP_if_true && next.op != OP_if_false &&
               next.op != OP_if_true8 && next.op != OP_if_false8)
                return false;
            if(targets.find(next.off) != targets.end())
                return false;
            break;
        }
        case OP_if_true:
        case OP_if_false:
        case OP_if_true8:
        case OP_if_false8:
            break;
        default:
            return false;
        }
    }
    return true;
}

static bool numeric_const_value(const wg_js_jit_frame *f, const Instr &ii, double *out)
{
    const uint8_t *bc = f->bytecode;
    switch(ii.op)
    {
    case OP_push_minus1:
    case OP_push_0:
    case OP_push_1:
    case OP_push_2:
    case OP_push_3:
    case OP_push_4:
    case OP_push_5:
    case OP_push_6:
    case OP_push_7:
        *out = static_cast<double>(ii.op - OP_push_0);
        return true;
    case OP_push_i8:
        *out = static_cast<double>(read_i8(bc + ii.off + 1));
        return true;
    case OP_push_i16:
        *out = static_cast<double>(read_i16(bc + ii.off + 1));
        return true;
    case OP_push_i32:
        *out = static_cast<double>(read_i32(bc + ii.off + 1));
        return true;
    case OP_push_const:
    case OP_push_const8:
    {
        int idx = ii.op == OP_push_const ? static_cast<int>(read_i32(bc + ii.off + 1))
                                         : static_cast<int>(read_u8(bc + ii.off + 1));
        if(idx < 0 || idx >= f->cpool_count)
            return false;
        return value_to_double(static_cast<JSContext *>(f->context),
                               static_cast<const JSValue *>(f->cpool)[idx], out);
    }
    default:
        return false;
    }
}

static bool build_numeric_code(const wg_js_jit_frame *f, JitEntry *entry)
{
    std::vector<Instr> ins;
    std::set<int> targets;
    if(getenv("WEBGLANCE_JIT_JS_DEBUG"))
    {
        fprintf(stderr, "[jsjit] numeric try len=%d\n", f->bytecode_len);
        fflush(stderr);
    }
    if(!decode(f, ins, targets) || ins.empty())
        return false;
    if(!numeric_validate(f, ins, targets))
    {
        if(getenv("WEBGLANCE_JIT_JS_DEBUG"))
        {
            fprintf(stderr, "[jsjit] numeric reject len=%d vars=%d args=%d\n",
                    f->bytecode_len, f->var_count, f->arg_count);
            for(const Instr &ii : ins)
                fprintf(stderr, "[jsjit]   off=%d op=%d size=%d target=%d\n",
                        ii.off, ii.op, ii.size, ii.target);
        }
        return false;
    }

    sljit_compiler *cc = sljit_create_compiler(nullptr);
    if(!cc)
        return false;
    sljit_emit_enter(cc, 0, SLJIT_ARGS1(W, P),
                     SLJIT_ENTER_FLOAT(5) | 5, 5, 0);

    std::map<int, sljit_label *> labels;
    std::map<int, std::vector<sljit_jump *>> forward_jumps;
    std::vector<sljit_jump *> bail_jumps;
    bool failed = false;

    // Entry guard: all arguments and already-initialized locals must be
    // numbers.  This is the P1 type-feedback gate: a function with strings or
    // objects stays in the interpreter instead of being blindly compiled.
    // 条目守护:所有参数和已初始化的本地人必须
    // 数字。 这是 P1 类型反馈门: 有字符串或
    // 对象留在解释器中,而不是盲目编译。
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_S0, 0);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R1, 0, SLJIT_IMM, f->arg_count);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R2, 0, SLJIT_IMM, f->var_count);
    sljit_emit_icall(cc, SLJIT_CALL, SLJIT_ARGS3(W, P, W, W), SLJIT_IMM,
                     SLJIT_FUNC_ADDR(wg_jsjit_numeric_enter));
    sljit_jump *enter_fail = sljit_emit_cmp(cc, SLJIT_EQUAL, SLJIT_R0, 0, SLJIT_IMM, 0);
    if(!enter_fail)
        failed = true;
    else
        bail_jumps.push_back(enter_fail);

    load_ptr(cc, SLJIT_S1, OFF_FSTACK_DATA);
    load_ptr(cc, SLJIT_S3, OFF_FVAR_DATA);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_S2, 0, SLJIT_S1, 0);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_S4, 0, SLJIT_IMM, 1024);

    if(f->var_count > 0)
        sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR0, 0, SLJIT_MEM1(SLJIT_S3), 0);
    if(f->var_count > 1)
        sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR1, 0, SLJIT_MEM1(SLJIT_S3), 8);
    if(f->var_count > 2)
        sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR2, 0, SLJIT_MEM1(SLJIT_S3), 16);

    const uint8_t *bc = f->bytecode;

    for(size_t n = 0; n < ins.size() && !failed; n++)
    {
        const Instr &ii = ins[n];
        if(targets.find(ii.off) != targets.end())
        {
            sljit_label *l = sljit_emit_label(cc);
            if(!l)
            {
                failed = true;
                break;
            }
            labels[ii.off] = l;
            auto it = forward_jumps.find(ii.off);
            if(it != forward_jumps.end())
            {
                for(sljit_jump *j : it->second)
                    sljit_set_label(j, l);
                forward_jumps.erase(it);
            }
        }

        // P4 Tier2 lite: fold two adjacent numeric constants feeding one
        // add/sub/mul into a single push.  This also hoists constant-only
        // expressions out of loops, because they become a literal at compile
        // time.  Skipped instructions must not be branch targets.
        // P4 Tier2 升: 折叠两个相邻的数值常数供养一个
        // 将/sub/mul添加到一个单推。 也只能举起手来
        // 循环的表达式,因为它们在编译时成为文字
        // 时间 跳过的指示不能成为分支目标 。
        if(n + 2 < ins.size() &&
           targets.find(ins[n + 1].off) == targets.end() &&
           targets.find(ins[n + 2].off) == targets.end())
        {
            double a = 0.0, b = 0.0, folded = 0.0;
            int bop = ins[n + 2].op;
            if(numeric_const_value(f, ii, &a) && numeric_const_value(f, ins[n + 1], &b) &&
               (bop == OP_add || bop == OP_sub || bop == OP_mul))
            {
                folded = bop == OP_add ? a + b : (bop == OP_sub ? a - b : a * b);
                if(getenv("WEBGLANCE_JIT_JS_DEBUG"))
                {
                    fprintf(stderr, "[jsjit] fold off=%d op=%d %.17g\n", ii.off, bop, folded);
                    fflush(stderr);
                }
                emit_numeric_push_double(cc, folded);
                n += 2;
                break;
            }
        }

        switch(ii.op)
        {
        case OP_push_minus1:
        case OP_push_0:
        case OP_push_1:
        case OP_push_2:
        case OP_push_3:
        case OP_push_4:
        case OP_push_5:
        case OP_push_6:
        case OP_push_7:
            emit_numeric_push_double(cc, static_cast<double>(ii.op - OP_push_0));
            break;
        case OP_push_i8:
            emit_numeric_push_double(cc, static_cast<double>(read_i8(bc + ii.off + 1)));
            break;
        case OP_push_i16:
            emit_numeric_push_double(cc, static_cast<double>(read_i16(bc + ii.off + 1)));
            break;
        case OP_push_i32:
            emit_numeric_push_double(cc, static_cast<double>(read_i32(bc + ii.off + 1)));
            break;
        case OP_push_const:
        case OP_push_const8:
        {
            int idx = ii.op == OP_push_const ? static_cast<int>(read_i32(bc + ii.off + 1))
                                             : static_cast<int>(read_u8(bc + ii.off + 1));
            double d = 0.0;
            if(!value_to_double(static_cast<JSContext *>(f->context), static_cast<const JSValue *>(f->cpool)[idx], &d))
            {
                failed = true;
                break;
            }
            emit_numeric_push_double(cc, d);
            break;
        }
        case OP_get_loc:
        case OP_get_loc8:
        {
            int idx = ii.op == OP_get_loc ? read_u16(bc + ii.off + 1) : read_u8(bc + ii.off + 1);
            emit_numeric_push_local(cc, idx, f->var_count, bail_jumps);
            break;
        }
        case OP_get_loc0:
        case OP_get_loc1:
        case OP_get_loc2:
        case OP_get_loc3:
        {
            int idx = ii.op - OP_get_loc0;
            emit_numeric_push_local(cc, idx, f->var_count, bail_jumps);
            break;
        }
        case OP_get_loc0_loc1:
            emit_numeric_push_local(cc, 0, f->var_count, bail_jumps);
            emit_numeric_push_local(cc, 1, f->var_count, bail_jumps);
            break;
        case OP_put_loc:
        case OP_put_loc8:
        {
            int idx = ii.op == OP_put_loc ? read_u16(bc + ii.off + 1) : read_u8(bc + ii.off + 1);
            emit_numeric_store_local(cc, idx, true, bail_jumps);
            break;
        }
        case OP_put_loc0:
        case OP_put_loc1:
        case OP_put_loc2:
        case OP_put_loc3:
            emit_numeric_store_local(cc, ii.op - OP_put_loc0, true, bail_jumps);
            break;
        case OP_set_loc:
        case OP_set_loc8:
        {
            int idx = ii.op == OP_set_loc ? read_u16(bc + ii.off + 1) : read_u8(bc + ii.off + 1);
            emit_numeric_store_local(cc, idx, false, bail_jumps);
            break;
        }
        case OP_set_loc0:
        case OP_set_loc1:
        case OP_set_loc2:
        case OP_set_loc3:
            emit_numeric_store_local(cc, ii.op - OP_set_loc0, false, bail_jumps);
            break;
        case OP_get_arg:
        {
            int idx = read_u16(bc + ii.off + 1);
            emit_numeric_get_arg(cc, idx);
            break;
        }
        case OP_get_arg0:
        case OP_get_arg1:
        case OP_get_arg2:
        case OP_get_arg3:
            emit_numeric_get_arg(cc, ii.op - OP_get_arg0);
            break;
        case OP_drop:
            sljit_emit_op2(cc, SLJIT_SUB, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 8);
            break;
        case OP_dup:
            sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR3, 0, SLJIT_MEM1(SLJIT_S2), -8);
            sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_MEM1(SLJIT_S2), 0, SLJIT_FR3, 0);
            sljit_emit_op2(cc, SLJIT_ADD, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 8);
            break;
        case OP_swap:
            sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR3, 0, SLJIT_MEM1(SLJIT_S2), -16);
            sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR4, 0, SLJIT_MEM1(SLJIT_S2), -8);
            sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_MEM1(SLJIT_S2), -16, SLJIT_FR4, 0);
            sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_MEM1(SLJIT_S2), -8, SLJIT_FR3, 0);
            break;
        case OP_nip:
            sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR3, 0, SLJIT_MEM1(SLJIT_S2), -8);
            sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_MEM1(SLJIT_S2), -16, SLJIT_FR3, 0);
            sljit_emit_op2(cc, SLJIT_SUB, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 8);
            break;
        case OP_nip1:
            sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR3, 0, SLJIT_MEM1(SLJIT_S2), -16);
            sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_MEM1(SLJIT_S2), -24, SLJIT_FR3, 0);
            sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR3, 0, SLJIT_MEM1(SLJIT_S2), -8);
            sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_MEM1(SLJIT_S2), -16, SLJIT_FR3, 0);
            sljit_emit_op2(cc, SLJIT_SUB, SLJIT_S2, 0, SLJIT_S2, 0, SLJIT_IMM, 8);
            break;
        case OP_add:
        case OP_sub:
        case OP_mul:
        case OP_div:
            emit_numeric_binary(cc, ii.op);
            break;
        case OP_mod:
        case OP_pow:
        case OP_and:
        case OP_or:
        case OP_xor:
        case OP_shl:
        case OP_sar:
        case OP_shr:
            emit_numeric_helper_binary(cc, SLJIT_FUNC_ADDR(wg_jsjit_numeric_binary), ii.op,
                                       bail_jumps, failed);
            break;
        case OP_eq:
        case OP_neq:
        case OP_strict_eq:
        case OP_strict_neq:
        {
            if(n + 1 < ins.size() &&
               (ins[n + 1].op == OP_if_true || ins[n + 1].op == OP_if_false ||
                ins[n + 1].op == OP_if_true8 || ins[n + 1].op == OP_if_false8))
            {
                emit_numeric_eq_branch(cc, ii.op, ins[n + 1].op, ins[n + 1].target, ii.off,
                                       forward_jumps, labels, bail_jumps);
                n++;
            }
            else
            {
                failed = true;
            }
            break;
        }
        case OP_lnot:
        case OP_not:
            emit_numeric_helper_unary(cc, SLJIT_FUNC_ADDR(wg_jsjit_numeric_unary), ii.op,
                                      bail_jumps, failed);
            break;
        case OP_neg:
        case OP_inc:
        case OP_dec:
            emit_numeric_unary(cc, ii.op);
            break;
        case OP_add_loc:
        {
            int idx = read_u8(bc + ii.off + 1);
            emit_numeric_add_loc(cc, idx, f->var_count, bail_jumps);
            break;
        }
        case OP_inc_loc:
        case OP_dec_loc:
        {
            int idx = read_u8(bc + ii.off + 1);
            emit_numeric_inc_loc(cc, idx, ii.op == OP_inc_loc ? 1 : -1, bail_jumps);
            break;
        }
        case OP_lt:
        case OP_lte:
        case OP_gt:
        case OP_gte:
        {
            // Superinstruction: compare + conditional branch in one operation.
            // 超级指令:在一个操作中比较+条件分支.
            if(n + 1 < ins.size())
            {
                const Instr &next = ins[n + 1];
                emit_numeric_compare_branch(cc, ii.op, next.op, next.target, ii.off,
                                            forward_jumps, labels, bail_jumps);
                n++;
            }
            break;
        }
        case OP_if_true:
        case OP_if_false:
        case OP_if_true8:
        case OP_if_false8:
            emit_numeric_if(cc, ii.op, ii.target, ii.off, forward_jumps, labels, bail_jumps);
            break;
        case OP_goto:
        case OP_goto8:
        case OP_goto16:
        {
            if(ii.target <= ii.off)
                emit_numeric_tick(cc, bail_jumps);
            sljit_jump *j = sljit_emit_jump(cc, SLJIT_JUMP);
            if(!j)
            {
                failed = true;
                break;
            }
            auto it = labels.find(ii.target);
            if(it != labels.end())
                sljit_set_label(j, it->second);
            else
                forward_jumps[ii.target].push_back(j);
            break;
        }
        case OP_return:
            sljit_emit_fop1(cc, SLJIT_MOV_F64, SLJIT_FR0, 0, SLJIT_MEM1(SLJIT_S2), -8);
            sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_S0, 0);
            sljit_emit_icall(cc, SLJIT_CALL, SLJIT_ARGS2V(P, F64), SLJIT_IMM,
                             SLJIT_FUNC_ADDR(wg_jsjit_numeric_return));
            sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_IMM, 1);
            sljit_emit_return(cc, SLJIT_MOV, SLJIT_R0, 0);
            break;
        case OP_return_undef:
            sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_S0, 0);
            sljit_emit_icall(cc, SLJIT_CALL, SLJIT_ARGS1V(P), SLJIT_IMM,
                             SLJIT_FUNC_ADDR(wg_jsjit_numeric_return_undef));
            sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_IMM, 1);
            sljit_emit_return(cc, SLJIT_MOV, SLJIT_R0, 0);
            break;
        case OP_nop:
            break;
        default:
            failed = true;
            break;
        }
    }

    if(!failed)
    {
        sljit_jump *j = sljit_emit_jump(cc, SLJIT_JUMP);
        if(!j)
            failed = true;
        else
            bail_jumps.push_back(j);
    }

    if(failed)
    {
        sljit_free_compiler(cc);
        return false;
    }

    sljit_label *bail_label = sljit_emit_label(cc);
    if(!bail_label)
    {
        sljit_free_compiler(cc);
        return false;
    }
    for(sljit_jump *j : bail_jumps)
        sljit_set_label(j, bail_label);
    for(auto &it : forward_jumps)
    {
        // Any target that never appeared is a malformed function.
        // 任何从未出现的目标都是一种畸形函数.
        if(labels.find(it.first) == labels.end())
        {
            sljit_free_compiler(cc);
            return false;
        }
        for(sljit_jump *j : it.second)
            sljit_set_label(j, labels[it.first]);
    }

    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_S0, 0);
    sljit_emit_icall(cc, SLJIT_CALL, SLJIT_ARGS1(W, P), SLJIT_IMM,
                     SLJIT_FUNC_ADDR(wg_jsjit_bail));
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_IMM, 0);
    sljit_emit_return(cc, SLJIT_MOV, SLJIT_R0, 0);

    if(getenv("WEBGLANCE_JIT_JS_DEBUG"))
    {
        fprintf(stderr, "[jsjit] generating numeric code len=%d\n", f->bytecode_len);
        fflush(stderr);
    }
    void *code = sljit_generate_code(cc, 0, nullptr);
    if(!code)
    {
        sljit_free_compiler(cc);
        return false;
    }
    entry->code = reinterpret_cast<int (*)(JitCtx *)>(code);
    entry->raw_code = code;
    sljit_free_compiler(cc);
    if(getenv("WEBGLANCE_JIT_JS_DEBUG"))
    {
        fprintf(stderr, "[jsjit] numeric code len=%d vars=%d args=%d ptr=%p\n",
                f->bytecode_len, f->var_count, f->arg_count, code);
        fflush(stderr);
    }
    return true;
}

bool build_code(const wg_js_jit_frame *f, JitEntry *entry)
{
    // P1: only numeric-stable functions are compiled.  The interpreter runs
    // the first calls, then the unboxed tier's entry guard double-checks all
    // arguments and initialized locals before any machine code runs.  The old
    // tag-checking template is kept behind an opt-in switch for diagnostics;
    // enabling it by default made string/object functions slower than the
    // interpreter.
    // P1:只编译数值稳定的函数. 翻译运行
    // ,然后无框级的进入守卫 双检查所有
    // 在任何机器代码运行之前,参数和初始化本地化。 旧的
    // 标记检查模板保存在诊断的选入开关之后;
    // 允许它默认使字符串/对象函数比
    // 翻译。
    if(build_numeric_code(f, entry))
        return true;
    entry->numeric_rejects++;

    const char *tmpl = getenv("WEBGLANCE_JIT_JS_TEMPLATE");
    if(!tmpl || tmpl[0] == '0')
        return false;

    if(f->func_kind != 0 || f->is_constructor || f->var_ref_count != 0 || f->closure_var_count != 0)
        return false;

    std::vector<Instr> ins;
    std::set<int> targets;
    if(!decode(f, ins, targets))
        return false;
    if(ins.empty())
        return false;

    sljit_compiler *cc = sljit_create_compiler(nullptr);
    if(!cc)
        return false;
    sljit_emit_enter(cc, 0, SLJIT_ARGS1(W, P), 5, 3, 0);
    load_ptr(cc, SLJIT_S1, OFF_STACK_DATA);
    reload_sp(cc);

    std::map<int, sljit_label *> labels;
    std::vector<sljit_jump *> bail_jumps;
    std::vector<std::pair<sljit_jump *, int>> branch_jumps;
    sljit_label *bail_label = nullptr;
    sljit_label *end_label = nullptr;
    bool failed = false;

    const uint8_t *bc = f->bytecode;

    for(size_t n = 0; n < ins.size() && !failed; n++)
    {
        const Instr &ii = ins[n];
        if(targets.find(ii.off) != targets.end())
        {
            sljit_label *l = sljit_emit_label(cc);
            if(!l)
            {
                failed = true;
                break;
            }
            labels[ii.off] = l;
        }

        switch(ii.op)
        {
        case OP_push_minus1:
        case OP_push_0:
        case OP_push_1:
        case OP_push_2:
        case OP_push_3:
        case OP_push_4:
        case OP_push_5:
        case OP_push_6:
        case OP_push_7:
            emit_push_i32_fast(cc, ii.op - OP_push_0, bail_jumps, failed);
            break;
        case OP_push_i32:
            emit_push_i32_fast(cc, read_i32(bc + ii.off + 1), bail_jumps, failed);
            break;
        case OP_push_i8:
            emit_push_i32_fast(cc, read_i8(bc + ii.off + 1), bail_jumps, failed);
            break;
        case OP_push_i16:
            emit_push_i32_fast(cc, read_i16(bc + ii.off + 1), bail_jumps, failed);
            break;
        case OP_push_const:
        case OP_push_const8:
        {
            int idx = (ii.op == OP_push_const) ? static_cast<int>(read_i32(bc + ii.off + 1)) : read_u8(bc + ii.off + 1);
            if(idx < 0 || idx >= f->cpool_count)
            {
                failed = true;
                break;
            }
            emit_call(cc, SLJIT_FUNC_ADDR(wg_jsjit_push_const), true, idx);
            emit_check_bail(cc, bail_jumps);
            break;
        }
        case OP_push_true:
        case OP_push_false:
        case OP_null:
        case OP_undefined:
            emit_call(cc, SLJIT_FUNC_ADDR(wg_jsjit_push_special), true, ii.op);
            emit_check_bail(cc, bail_jumps);
            break;
        case OP_get_loc:
        case OP_get_loc8:
        {
            int idx = (ii.op == OP_get_loc) ? read_u16(bc + ii.off + 1) : read_u8(bc + ii.off + 1);
            if(idx >= f->var_count) { failed = true; break; }
            emit_get_buf_fast(cc, idx, OFF_VAR_BUF, OFF_VAR_COUNT,
                              SLJIT_FUNC_ADDR(wg_jsjit_get_local), bail_jumps, failed);
            break;
        }
        case OP_get_loc0_loc1:
            if(f->var_count < 2) { failed = true; break; }
            emit_get_buf_fast(cc, 0, OFF_VAR_BUF, OFF_VAR_COUNT,
                              SLJIT_FUNC_ADDR(wg_jsjit_get_local), bail_jumps, failed);
            if(failed) break;
            emit_get_buf_fast(cc, 1, OFF_VAR_BUF, OFF_VAR_COUNT,
                              SLJIT_FUNC_ADDR(wg_jsjit_get_local), bail_jumps, failed);
            break;
        case OP_get_loc0:
        case OP_get_loc1:
        case OP_get_loc2:
        case OP_get_loc3:
        {
            int idx = ii.op - OP_get_loc0;
            if(idx >= f->var_count) { failed = true; break; }
            emit_get_buf_fast(cc, idx, OFF_VAR_BUF, OFF_VAR_COUNT,
                              SLJIT_FUNC_ADDR(wg_jsjit_get_local), bail_jumps, failed);
            break;
        }
        case OP_put_loc:
        case OP_put_loc8:
        {
            int idx = (ii.op == OP_put_loc) ? read_u16(bc + ii.off + 1) : read_u8(bc + ii.off + 1);
            if(idx >= f->var_count) { failed = true; break; }
            emit_put_buf_fast(cc, idx, OFF_VAR_BUF, OFF_VAR_COUNT, true,
                              SLJIT_FUNC_ADDR(wg_jsjit_put_local),
                              SLJIT_FUNC_ADDR(wg_jsjit_set_local), bail_jumps, failed);
            break;
        }
        case OP_put_loc0:
        case OP_put_loc1:
        case OP_put_loc2:
        case OP_put_loc3:
        {
            int idx = ii.op - OP_put_loc0;
            if(idx >= f->var_count) { failed = true; break; }
            emit_put_buf_fast(cc, idx, OFF_VAR_BUF, OFF_VAR_COUNT, true,
                              SLJIT_FUNC_ADDR(wg_jsjit_put_local),
                              SLJIT_FUNC_ADDR(wg_jsjit_set_local), bail_jumps, failed);
            break;
        }
        case OP_set_loc:
        case OP_set_loc8:
        {
            int idx = (ii.op == OP_set_loc) ? read_u16(bc + ii.off + 1) : read_u8(bc + ii.off + 1);
            if(idx >= f->var_count) { failed = true; break; }
            emit_put_buf_fast(cc, idx, OFF_VAR_BUF, OFF_VAR_COUNT, false,
                              SLJIT_FUNC_ADDR(wg_jsjit_put_local),
                              SLJIT_FUNC_ADDR(wg_jsjit_set_local), bail_jumps, failed);
            break;
        }
        case OP_set_loc0:
        case OP_set_loc1:
        case OP_set_loc2:
        case OP_set_loc3:
        {
            int idx = ii.op - OP_set_loc0;
            if(idx >= f->var_count) { failed = true; break; }
            emit_put_buf_fast(cc, idx, OFF_VAR_BUF, OFF_VAR_COUNT, false,
                              SLJIT_FUNC_ADDR(wg_jsjit_put_local),
                              SLJIT_FUNC_ADDR(wg_jsjit_set_local), bail_jumps, failed);
            break;
        }
        case OP_get_arg:
        {
            int idx = read_u16(bc + ii.off + 1);
            if(idx >= f->arg_count) { failed = true; break; }
            emit_get_buf_fast(cc, idx, OFF_ARG_BUF, OFF_ARG_COUNT,
                              SLJIT_FUNC_ADDR(wg_jsjit_get_arg), bail_jumps, failed);
            break;
        }
        case OP_get_arg0:
        case OP_get_arg1:
        case OP_get_arg2:
        case OP_get_arg3:
        {
            int idx = ii.op - OP_get_arg0;
            if(idx >= f->arg_count) { failed = true; break; }
            emit_get_buf_fast(cc, idx, OFF_ARG_BUF, OFF_ARG_COUNT,
                              SLJIT_FUNC_ADDR(wg_jsjit_get_arg), bail_jumps, failed);
            break;
        }
        case OP_put_arg:
        {
            int idx = read_u16(bc + ii.off + 1);
            if(idx >= f->arg_count) { failed = true; break; }
            emit_put_buf_fast(cc, idx, OFF_ARG_BUF, OFF_ARG_COUNT, true,
                              SLJIT_FUNC_ADDR(wg_jsjit_put_arg),
                              SLJIT_FUNC_ADDR(wg_jsjit_set_arg), bail_jumps, failed);
            break;
        }
        case OP_put_arg0:
        case OP_put_arg1:
        case OP_put_arg2:
        case OP_put_arg3:
        {
            int idx = ii.op - OP_put_arg0;
            if(idx >= f->arg_count) { failed = true; break; }
            emit_put_buf_fast(cc, idx, OFF_ARG_BUF, OFF_ARG_COUNT, true,
                              SLJIT_FUNC_ADDR(wg_jsjit_put_arg),
                              SLJIT_FUNC_ADDR(wg_jsjit_set_arg), bail_jumps, failed);
            break;
        }
        case OP_set_arg:
        {
            int idx = read_u16(bc + ii.off + 1);
            if(idx >= f->arg_count) { failed = true; break; }
            emit_put_buf_fast(cc, idx, OFF_ARG_BUF, OFF_ARG_COUNT, false,
                              SLJIT_FUNC_ADDR(wg_jsjit_put_arg),
                              SLJIT_FUNC_ADDR(wg_jsjit_set_arg), bail_jumps, failed);
            break;
        }
        case OP_set_arg0:
        case OP_set_arg1:
        case OP_set_arg2:
        case OP_set_arg3:
        {
            int idx = ii.op - OP_set_arg0;
            if(idx >= f->arg_count) { failed = true; break; }
            emit_put_buf_fast(cc, idx, OFF_ARG_BUF, OFF_ARG_COUNT, false,
                              SLJIT_FUNC_ADDR(wg_jsjit_put_arg),
                              SLJIT_FUNC_ADDR(wg_jsjit_set_arg), bail_jumps, failed);
            break;
        }
        case OP_drop:
        case OP_dup:
        case OP_swap:
        case OP_nip:
        case OP_nip1:
        {
            sljit_sw fn = 0;
            if(ii.op == OP_drop) fn = SLJIT_FUNC_ADDR(wg_jsjit_drop);
            else if(ii.op == OP_dup) fn = SLJIT_FUNC_ADDR(wg_jsjit_dup);
            else if(ii.op == OP_swap) fn = SLJIT_FUNC_ADDR(wg_jsjit_swap);
            else if(ii.op == OP_nip) fn = SLJIT_FUNC_ADDR(wg_jsjit_nip);
            else fn = SLJIT_FUNC_ADDR(wg_jsjit_nip1);
            emit_call(cc, fn, false, 0);
            emit_check_bail(cc, bail_jumps);
            break;
        }
        case OP_add:
        case OP_sub:
        case OP_mul:
            emit_binary_int_fast(cc, ii.op, bail_jumps, failed);
            break;
        case OP_div:
        case OP_mod:
        case OP_pow:
        case OP_and:
        case OP_or:
        case OP_xor:
        case OP_shl:
        case OP_sar:
        case OP_shr:
            emit_call(cc, SLJIT_FUNC_ADDR(wg_jsjit_binary), true, ii.op);
            emit_check_bail(cc, bail_jumps);
            break;
        case OP_neg:
        case OP_inc:
        case OP_dec:
            emit_call(cc, SLJIT_FUNC_ADDR(wg_jsjit_unary), true, ii.op);
            emit_check_bail(cc, bail_jumps);
            break;
        case OP_lt:
        case OP_lte:
        case OP_gt:
        case OP_gte:
            emit_compare_int_fast(cc, ii.op, bail_jumps, failed);
            break;
        case OP_eq:
        case OP_neq:
        case OP_strict_eq:
        case OP_strict_neq:
            emit_call(cc, SLJIT_FUNC_ADDR(wg_jsjit_compare), true, ii.op);
            emit_check_bail(cc, bail_jumps);
            break;
        case OP_add_loc:
        {
            int idx = read_u8(bc + ii.off + 1);
            if(idx >= f->var_count) { failed = true; break; }
            emit_add_loc_fast(cc, idx, bail_jumps, failed);
            break;
        }
        case OP_inc_loc:
        case OP_dec_loc:
        {
            int idx = read_u8(bc + ii.off + 1);
            if(idx >= f->var_count) { failed = true; break; }
            emit_inc_loc_fast(cc, idx, ii.op == OP_inc_loc ? 1 : -1, bail_jumps, failed);
            break;
        }
        case OP_if_false:
        case OP_if_true:
        case OP_if_false8:
        case OP_if_true8:
            emit_if_fast(cc, ii, bail_jumps, branch_jumps, failed);
            break;
        case OP_goto:
        case OP_goto8:
        case OP_goto16:
        {
            if(ii.target <= ii.off)
                emit_tick_fast(cc, bail_jumps, failed);
            if(failed) break;
            sljit_jump *j = sljit_emit_jump(cc, SLJIT_JUMP);
            if(!j) { failed = true; break; }
            branch_jumps.push_back({j, ii.target});
            break;
        }
        case OP_return:
            emit_call(cc, SLJIT_FUNC_ADDR(wg_jsjit_return_value), false, 0);
            emit_check_bail(cc, bail_jumps);
            sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_IMM, 1);
            sljit_emit_return(cc, SLJIT_MOV, SLJIT_R0, 0);
            break;
        case OP_return_undef:
            emit_call(cc, SLJIT_FUNC_ADDR(wg_jsjit_return_undef), false, 0);
            sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_IMM, 1);
            sljit_emit_return(cc, SLJIT_MOV, SLJIT_R0, 0);
            break;
        case OP_nop:
            break;
        default:
            failed = true;
            break;
        }
    }

    if(!failed && targets.find(f->bytecode_len) != targets.end())
    {
        end_label = sljit_emit_label(cc);
        if(!end_label)
            failed = true;
        else
            labels[f->bytecode_len] = end_label;
    }

    if(!failed)
    {
        // Falling off the end of valid bytecode is invalid; send it to the
        // bail block instead of inventing a return value.
        // 关闭有效字节代码的结尾无效; 发送到
        // 而不是创造回报值
        sljit_jump *j = sljit_emit_jump(cc, SLJIT_JUMP);
        if(!j) failed = true;
        else bail_jumps.push_back(j);
    }

    if(failed)
    {
        sljit_free_compiler(cc);
        return false;
    }

    bail_label = sljit_emit_label(cc);
    if(!bail_label)
    {
        sljit_free_compiler(cc);
        return false;
    }
    for(sljit_jump *j : bail_jumps)
        sljit_set_label(j, bail_label);
    // A jump to bytecode_len must land at the end label; if that label does
    // not exist, send it to the bail block instead.
    // 跳转到字节码 len 必须在结尾标签上降落;如果标签是
    // 不存在,把它送到保释区
    for(auto &bj : branch_jumps)
    {
        auto it = labels.find(bj.second);
        if(it == labels.end())
        {
            sljit_free_compiler(cc);
            return false;
        }
        sljit_set_label(bj.first, it->second);
    }

    emit_call(cc, SLJIT_FUNC_ADDR(wg_jsjit_bail), false, 0);
    sljit_emit_op1(cc, SLJIT_MOV, SLJIT_R0, 0, SLJIT_IMM, 0);
    sljit_emit_return(cc, SLJIT_MOV, SLJIT_R0, 0);

    void *code = sljit_generate_code(cc, 0, nullptr);
    if(!code)
    {
        sljit_free_compiler(cc);
        return false;
    }
    entry->code = reinterpret_cast<int (*)(JitCtx *)>(code);
    entry->raw_code = code;
    sljit_free_compiler(cc);
    return true;
}

} // namespace

extern "C" int wg_js_jit_try_run(const wg_js_jit_frame *f, void *out_value)
{
    if(!wg_jit_enabled())
        return 0;
    static int enabled = -1;
    if(enabled < 0)
    {
        // Starting from phase 53, the tier value is enabled by default; the old tag-checking template is still disabled by default.
        // WEBGLANCE_JIT_JS =0 to turn off JS JIT separately, WEBGLANCE_JIT =0 to turn off all JIT.
        // 阶段53 起数值 tier 默认开启；旧的 tag-checking 模板仍默认关闭。
        // WEBGLANCE_JIT_JS=0 可单独关掉 JS JIT，WEBGLANCE_JIT=0 关掉全部 JIT。
        const char *s = getenv("WEBGLANCE_JIT_JS");
        enabled = (!s || s[0] != '0') ? 1 : 0;
    }
    if(!enabled)
        return 0;
    if(!f || !f->bytecode || f->bytecode_len <= 0 || !f->context || !out_value)
        return 0;
    if(f->func_kind != 0 || f->is_constructor || f->var_ref_count != 0 || f->closure_var_count != 0)
        return 0;
    if(!wg_jit_enabled())
        return 0;

    std::shared_ptr<JitEntry> e;
    if(g_tls_bc == f->bytecode && entry_matches(g_tls_entry.get(), f))
        e = g_tls_entry;
    if(!e)
    {
        std::lock_guard<std::mutex> lock(g_cache_mu);
        auto it = g_cache.find(f->bytecode);
        if(it != g_cache.end())
        {
            e = it->second;
            // A stale byte_code_buf allocation may be reused for a different
            // function with the same length.  Never trust the pointer alone.
            // 一个 stale 字节  code  buf 分配可以重复用于不同的
            // 函数的长度相同。 永远不要独自相信指针。
            if(e->len != f->bytecode_len ||
               e->bytes.size() != static_cast<size_t>(f->bytecode_len) ||
               memcmp(e->bytes.data(), f->bytecode, static_cast<size_t>(f->bytecode_len)) != 0)
            {
                e = std::make_shared<JitEntry>();
                e->len = f->bytecode_len;
                e->bytes.assign(f->bytecode, f->bytecode + f->bytecode_len);
                it->second = e;
            }
        }
        else
        {
            if(g_cache.size() >= kMaxEntries)
                g_cache.clear();
            e = std::make_shared<JitEntry>();
            e->len = f->bytecode_len;
            e->bytes.assign(f->bytecode, f->bytecode + f->bytecode_len);
            g_cache[f->bytecode] = e;
        }

        if(e->failed)
            return 0;
        if(!e->code)
        {
            e->calls++;
            if(e->calls < kHotCalls)
                return 0;
            if(!build_code(f, e.get()))
            {
                e->failed = true;
                wg_jit_note_fallback(WG_JIT_JS);
                return 0;
            }
            wg_jit_note_compile(WG_JIT_JS);
        }
        g_tls_bc = f->bytecode;
        g_tls_entry = e;
    }

    JitCtx c(f);
    int ok = e->code(&c);
    if(ok)
    {
        finish_success(&c);
        *static_cast<JSValue *>(out_value) = c.out;
        wg_jit_note_hit(WG_JIT_JS);
        return 1;
    }

    // The generated code calls wg_jsjit_bail before returning 0, which
    // restores the snapshot and frees temporaries.
    // 生成的代码在返回 0 之前调用 wg jsjit bail, 而 0
    // 恢复快照并释放临时者。
    e->bails++;
    e->bail_reason = c.bail ? 1 : 3;
    if(getenv("WEBGLANCE_JIT_JS_DEBUG"))
    {
        fprintf(stderr, "[jsjit] bail reason=%d bails=%d fuel=%d\n",
                e->bail_reason, e->bails, c.fuel);
        fflush(stderr);
    }
    if(e->bails >= 2)
        e->failed = true;
    g_tls_bc = f->bytecode;
    g_tls_entry = e;
    wg_jit_note_fallback(WG_JIT_JS);
    return 0;
}

