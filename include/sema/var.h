#pragma once

#include "ast/class.h"

#ifdef __cplusplus
extern "C" {
#endif

// is the variable initialized to a constexpr value?
bool midsema_var_is_constexpr_inited(const struct midast_VarDecl *self);

bool midsema_var_is_in_nmspace_scope(const struct midast_VarDecl *self);
bool midsema_var_is_constexpr(const struct midast_VarDecl *self);
bool midsema_var_is_const(const struct midast_VarDecl *self);
bool midsema_var_is_volatile(const struct midast_VarDecl *self);

bool midsema_var_is_class_field(const struct midast_VarDecl *self);
struct midast_Class *
midsema_get_field_parent(const struct midast_VarDecl *self);

bool midsema_var_is_func_param(const struct midast_VarDecl *self);

// returns whether or not the initialization succeeded.
// out_val                  - must be non-NULL.
bool midsema_var_initialize(const struct midast_VarDecl *self,
                            struct midlit_Value *out_val);
bool midsema_var_has_brace_or_equal_init(const struct midast_VarDecl *self);

#ifdef __cplusplus
}
#endif
