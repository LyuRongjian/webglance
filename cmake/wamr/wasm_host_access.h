#ifndef WEBGLANCE_WASM_HOST_ACCESS_H
#define WEBGLANCE_WASM_HOST_ACCESS_H

/* 阶段20：给 JS 绑定用的 WAMR 内部访问层。
 *
 * WAMR 2.4.5 的公开 API 只覆盖函数导入；memory/table/global 导入在
 * check_linked_symbol() 里要求 multi-module 链接，或者要求模块名是内置
 * 模块（env/wasi_*）。这里把非函数导入的模块名改成 env，让 WAMR 按导入
 * 的 limits 自己分配 memory/table；global 则在 instantiate 前写入
 * is_linked + 初始值。实例化后再把 WAMR 的对象绑定到 JS 包装。
 *
 * 这个文件只做“访问”，不改变 WAMR 的语义。 */

#include "wasm_export.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 把非函数导入的 module_name 改成 "env"，让 check_linked_symbol 放行。
 * 函数导入不动，否则 native 注册表的名字会对不上。 */
bool miniwasm_prepare_imports(wasm_module_t module);

/* 写入第 index 个 global 导入的初始值并标记 linked。
 * value 的 kind 必须和导入声明一致。 */
bool miniwasm_set_import_global(wasm_module_t module, uint32_t index,
                                const wasm_val_t *value);

/* 读取第 index 个 global 导入的声明类型/可变性，用于 JS 侧校验。 */
bool miniwasm_get_import_global_type(wasm_module_t module, uint32_t index,
                                     wasm_valkind_t *kind, bool *is_mutable);

/* 读取实例第 index 个 table 的公开视图（elem_kind/cur_size/max_size/elems）。 */
bool miniwasm_get_instance_table(wasm_module_inst_t inst, uint32_t index,
                                 wasm_table_inst_t *out);

/* 读取实例第 index 个 global 的公开视图（kind/is_mutable/global_data）。 */
bool miniwasm_get_instance_global(wasm_module_inst_t inst, uint32_t index,
                                  wasm_global_inst_t *out);

/* 按导出名取函数在模块内的函数索引，table.set/get 用。 */
bool miniwasm_get_export_function_index(wasm_module_inst_t inst, const char *name,
                                        uint32_t *index);

#ifdef __cplusplus
}
#endif

#endif /* WEBGLANCE_WASM_HOST_ACCESS_H */
