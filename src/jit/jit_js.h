// QuickJS baseline JIT bridge (stage 52).
// This header is the only C entry point used by deps/quickjs/quickjs.c.
// It deliberately keeps the frame description to pointers, lengths and
// counts so that src/jit never needs to include QuickJS private headers.
// *快速JS基线JIT桥(52级).
// * 《大会正式记录,第五十八届会议,补编第5号》(A/C.6/61/Rev.1)。
// *这个头是Deps/quickjs/quickjs.c使用的唯一C入口.
// * 它故意将框架描述保留在指针、长度和
// *计数使得src/jit从不需要包含QuickJS的私人头.
#ifndef WEBGLANCE_JIT_JS_H
#define WEBGLANCE_JIT_JS_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct wg_js_jit_frame {
    // JSContext*, owned by the interpreter
    // JSContext*,由口译员拥有
    void *context;
    const unsigned char *bytecode;
    int bytecode_len;
    // JSValue*, owned by the bytecode
    // JSValue*, 由字节码拥有
    const void *cpool;
    int cpool_count;
    // JSValue*, owned by the frame
    // JSValue*,由帧拥有
    void *arg_buf;
    // JSValue*, owned by the frame
    // JSValue*,由帧拥有
    void *var_buf;
    int arg_count;
    int var_count;
    int stack_size;
    int is_constructor;
    int func_kind;
    int var_ref_count;
    int closure_var_count;
} wg_js_jit_frame;

// Returns 1 and writes the return value through out_value when the JIT
// completed the call.  Returns 0 when the interpreter must run the frame.
// 返回 1 , 并在 JIT 时将返回值写入外值
// * 接通了电话。 当解释者必须运行框架时返回 0。
int wg_js_jit_try_run(const wg_js_jit_frame *frame, void *out_value);

#ifdef __cplusplus
}
#endif

#endif
