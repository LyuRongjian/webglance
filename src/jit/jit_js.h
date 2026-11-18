/*
 * QuickJS baseline JIT bridge (stage 52).
 *
 * This header is the only C entry point used by deps/quickjs/quickjs.c.
 * It deliberately keeps the frame description to pointers, lengths and
 * counts so that src/jit never needs to include QuickJS private headers.
 */
#ifndef WEBGLANCE_JIT_JS_H
#define WEBGLANCE_JIT_JS_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct wg_js_jit_frame {
    void *context;                /* JSContext*, owned by the interpreter */
    const unsigned char *bytecode;
    int bytecode_len;
    const void *cpool;            /* JSValue*, owned by the bytecode */
    int cpool_count;
    void *arg_buf;                /* JSValue*, owned by the frame */
    void *var_buf;                /* JSValue*, owned by the frame */
    int arg_count;
    int var_count;
    int stack_size;
    int is_constructor;
    int func_kind;
    int var_ref_count;
    int closure_var_count;
} wg_js_jit_frame;

/* Returns 1 and writes the return value through out_value when the JIT
 * completed the call.  Returns 0 when the interpreter must run the frame. */
int wg_js_jit_try_run(const wg_js_jit_frame *frame, void *out_value);

#ifdef __cplusplus
}
#endif

#endif
