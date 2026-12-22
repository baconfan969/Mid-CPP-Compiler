#pragma once

#include "parser/var_decl.h"

#ifdef __cplusplus
extern "C" {
#endif

bool midsema_var_inst_is_inited(const struct midpar_VarDeclInst *self);
bool midsema_var_inst_is_constexpr_inited(
    const struct midpar_VarDeclInst *self);

bool midsema_var_has_static_storage(const struct midpar_VarDeclInst *self);
// accounts for implicit constexpr for const integral types
bool midsema_var_is_constexpr(const struct midpar_VarDeclInst *self);
bool midsema_var_is_const(const struct midpar_VarDeclInst *self);
bool midsema_var_is_volatile(const struct midpar_VarDeclInst *self);

bool midsema_var_is_class_field(const struct midpar_VarDeclInst *self);
bool midsema_var_is_func_param(const struct midpar_VarDeclInst *self);

// returns whether or not the initialization succeeded.
// NOTE: does copy elision.
// out_val                  - must be non-NULL.
bool midsema_var_initialize(const struct midpar_VarDeclInst *self,
                            struct midlit_Value *out_val);

#ifdef __cplusplus
}
#endif
