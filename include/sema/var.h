#pragma once

#include "parser/class.h"
#include "parser/var_decl.h"

#ifdef __cplusplus
extern "C" {
#endif

// is the variable initialized to a constexpr value?
bool midsema_var_inst_is_constexpr_inited(
    const struct midpar_VarDeclInst *self);

bool midsema_var_is_in_nmspace_scope(const struct midpar_VarDeclInst *self);
bool midsema_var_is_constexpr(const struct midpar_VarDeclInst *self);
bool midsema_var_is_const(const struct midpar_VarDeclInst *self);
bool midsema_var_is_volatile(const struct midpar_VarDeclInst *self);

bool midsema_var_is_class_field(const struct midpar_VarDeclInst *self);
struct midpar_Class *
midsema_get_field_parent(const struct midpar_VarDeclInst *self);

bool midsema_var_is_func_param(const struct midpar_VarDeclInst *self);

// returns whether or not the initialization succeeded.
// out_val                  - must be non-NULL.
bool midsema_var_initialize(const struct midpar_VarDeclInst *self,
                            struct midlit_Value *out_val);
bool midsema_var_has_brace_or_equal_init(const struct midpar_VarDeclInst *self);

#ifdef __cplusplus
}
#endif
