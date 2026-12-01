// Stage 20: WAMR Internal Access Layer.
// Only for src/wasm_host.cpp use, not exposed to other TU of the main program.
// 阶段20：WAMR 内部访问层。
// 只给 src/wasm_host.cpp 用，不暴露给主程序其它 TU。

#include "wasm_host_access.h"

#include "wasm.h"
#include "wasm_runtime.h"

#include <string.h>

static bool
value_kind_from_wasm_type(uint8 type, wasm_valkind_t *kind)
{
    switch (type) {
        case VALUE_TYPE_I32:
            *kind = WASM_I32;
            return true;
        case VALUE_TYPE_I64:
            *kind = WASM_I64;
            return true;
        case VALUE_TYPE_F32:
            *kind = WASM_F32;
            return true;
        case VALUE_TYPE_F64:
            *kind = WASM_F64;
            return true;
        default:
            return false;
    }
}

static bool
wasm_type_from_value_kind(wasm_valkind_t kind, uint8 *type)
{
    switch (kind) {
        case WASM_I32: *type = VALUE_TYPE_I32; return true;
        case WASM_I64: *type = VALUE_TYPE_I64; return true;
        case WASM_F32: *type = VALUE_TYPE_F32; return true;
        case WASM_F64: *type = VALUE_TYPE_F64; return true;
        default: return false;
    }
}

bool
miniwasm_prepare_imports(wasm_module_t module)
{
    WASMModule *m = (WASMModule *)module;
    uint32 i;

    if (!m)
        return false;

    // Only change non-function imports. The module_name imported by the function is also used by the native registry.
    // 只改非函数导入。函数导入的 module_name 还要给 native 注册表用。
    for (i = 0; i < m->import_table_count; i++)
        m->import_tables[i].u.table.module_name = (char *)"env";
    for (i = 0; i < m->import_memory_count; i++)
        m->import_memories[i].u.memory.module_name = (char *)"env";
    for (i = 0; i < m->import_global_count; i++)
        m->import_globals[i].u.global.module_name = (char *)"env";

    return true;
}

bool
miniwasm_set_import_global(wasm_module_t module, uint32_t index,
                           const wasm_val_t *value)
{
    WASMModule *m = (WASMModule *)module;
    WASMGlobalImport *g;
    uint8 type = 0;

    if (!m || !value || index >= m->import_global_count)
        return false;

    if (!wasm_type_from_value_kind(value->kind, &type))
        return false;

    g = &m->import_globals[index].u.global;
    if (g->type.val_type != type)
        return false;

    switch (value->kind) {
        case WASM_I32:
            g->global_data_linked.i32 = value->of.i32;
            break;
        case WASM_I64:
            g->global_data_linked.i64 = value->of.i64;
            break;
        case WASM_F32:
            g->global_data_linked.f32 = value->of.f32;
            break;
        case WASM_F64:
            g->global_data_linked.f64 = value->of.f64;
            break;
        default:
            return false;
    }

    g->is_linked = true;
    return true;
}

bool
miniwasm_get_import_global_type(wasm_module_t module, uint32_t index,
                                wasm_valkind_t *kind, bool *is_mutable)
{
    WASMModule *m = (WASMModule *)module;
    WASMGlobalImport *g;

    if (!m || !kind || !is_mutable || index >= m->import_global_count)
        return false;

    g = &m->import_globals[index].u.global;
    if (!value_kind_from_wasm_type(g->type.val_type, kind))
        return false;
    *is_mutable = g->type.is_mutable;
    return true;
}

bool
miniwasm_get_instance_table(wasm_module_inst_t inst, uint32_t index,
                            wasm_table_inst_t *out)
{
    WASMModuleInstance *mi = (WASMModuleInstance *)inst;
    WASMTableInstance *table;

    if (!mi || !out || index >= mi->table_count)
        return false;

    table = mi->tables[index];
    if (!table)
        return false;

    out->elem_kind = table->elem_type == VALUE_TYPE_FUNCREF ? WASM_FUNCREF
                                                             : WASM_EXTERNREF;
    out->cur_size = table->cur_size;
    out->max_size = table->max_size;
    out->elems = (void *)table->elems;
    return true;
}

bool
miniwasm_get_instance_global(wasm_module_inst_t inst, uint32_t index,
                             wasm_global_inst_t *out)
{
    WASMModuleInstance *mi = (WASMModuleInstance *)inst;
    WASMGlobalInstance *global;

    if (!mi || !out || !mi->e || !mi->e->globals)
        return false;

    if (index >= mi->e->global_count)
        return false;

    global = &mi->e->globals[index];
    if (!value_kind_from_wasm_type(global->type, &out->kind))
        return false;

    out->is_mutable = global->is_mutable;
    out->global_data = mi->global_data + global->data_offset;
    return true;
}

bool
miniwasm_get_export_function_index(wasm_module_inst_t inst, const char *name,
                                   uint32_t *index)
{
    WASMModuleInstance *mi = (WASMModuleInstance *)inst;
    uint32 i;

    if (!mi || !name || !index || !mi->e || !mi->e->functions)
        return false;

    for (i = 0; i < mi->export_func_count; i++) {
        WASMExportFuncInstance *ef = &mi->export_functions[i];
        if (ef->name && strcmp(ef->name, name) == 0 && ef->function) {
            *index = (uint32_t)(ef->function - mi->e->functions);
            return true;
        }
    }
    return false;
}
