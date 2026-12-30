#pragma once

#include "ast/ast.h"
#include "diag.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midsema_Ident *midsema_tmplt_ident(const struct midast_Tmplt *self);
struct midsema_Ident *
midsema_tmplt_param_ident(const struct midast_TmpltParam *self);

mid_isize midsema_tmplt_param_idx(const struct midast_Tmplt *tmplt,
                                  const char *name);

struct midast_Type midsema_instantiate_class_tmplt(
    struct midast_Node *tmplt, const struct midast_TmpltArgVec *args,
    struct midast_Allocators *allocs, struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
