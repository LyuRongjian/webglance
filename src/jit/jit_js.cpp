// Stage 52: QuickJS baseline JIT on the shared SLJIT backend.
//
// The interpreter still owns the frame.  This layer only compiles functions
// whose bytecode stays inside a side-effect-free numeric/local subset.  Every
// compiled function is treated as a guarded baseline template: a helper does
// one bytecode operation at a time, and any unsupported runtime value bails
// back to the interpreter after restoring the frame snapshot.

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
    JSValue *stack_data = nullptr; /* stable after stack construction */
    int sp = 0;
    int fuel = 0;
    int bail = 0;
    JSValue out = JS_UNDEFINED;

    std::vector<JSValue> arg_snap;
    std::vector<JSValue> var_snap;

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
    return true;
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
    int target; // -1 when not a branch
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
const int kHotCalls = 2;
const size_t kMaxEntries = 64;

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

    // count <= idx -> slow
    load_i32(cc, SLJIT_R1, count_off);
    cmp_to(cc, SLJIT_LESS_EQUAL, SLJIT_R1, 0, SLJIT_IMM, idx, slow, failed);
    if(failed) return;

    // sp >= stack_size -> slow
    load_i32(cc, SLJIT_R1, OFF_STACK_SIZE);
    sljit_emit_op2(cc, SLJIT_SHL, SLJIT_R1, 0, SLJIT_R1, 0, SLJIT_IMM, 4);
    sljit_emit_op2(cc, SLJIT_ADD, SLJIT_R2, 0, SLJIT_S1, 0, SLJIT_R1, 0);
    cmp_to(cc, SLJIT_GREATER_EQUAL, SLJIT_S2, 0, SLJIT_R2, 0, slow, failed);
    if(failed) return;

    load_ptr(cc, SLJIT_R3, buf_off);
    sljit_emit_op2(cc, SLJIT_ADD, SLJIT_R3, 0, SLJIT_R3, 0, SLJIT_IMM, idx * 16);
    // Ref-counted values need JS_DupValue, so only non-ref tags copy inline.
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


bool build_code(const wg_js_jit_frame *f, JitEntry *entry)
{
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
        const char *s = getenv("WEBGLANCE_JIT_JS");
        enabled = (s && s[0] != '0') ? 1 : 0;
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
    {
        std::lock_guard<std::mutex> lock(g_cache_mu);
        auto it = g_cache.find(f->bytecode);
        if(it != g_cache.end())
        {
            e = it->second;
            // A stale byte_code_buf allocation may be reused for a different
            // function with the same length.  Never trust the pointer alone.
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
    e->bails++;
    if(e->bails >= 2)
        e->failed = true;
    wg_jit_note_fallback(WG_JIT_JS);
    return 0;
}
