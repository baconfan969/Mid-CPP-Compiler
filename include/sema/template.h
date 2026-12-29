#pragma once

#include "diag.h"
#include "parser/ast.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midsema_Ident *midsema_tmplt_ident(const struct midpar_Tmplt *self);
struct midsema_Ident *
midsema_tmplt_param_ident(const struct midpar_TmpltParam *self);

mid_isize midsema_tmplt_param_idx(const struct midpar_Tmplt *tmplt,
                                  const char *name);

struct midpar_Type midsema_instantiate_class_tmplt(
    struct midpar_ASTNode *tmplt, const struct midpar_TmpltArgVec *args,
    struct midpar_Allocators *allocs, struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
