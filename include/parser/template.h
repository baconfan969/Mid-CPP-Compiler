#pragma once

#include "ast/ast_vec.h"
#include "ast/template.h"
#include "ast/type.h"
#include "diag.h"
#include "lexer/token.h"
#include "sema/scope.h"

#ifdef __cplusplus
extern "C" {
#endif

midlex_TokenIter midpar_parse_tmplt(struct midast_Tmplt *self,
                                    struct midsema_Scope *scope,
                                    midlex_TokenIter start,
                                    struct midast_Allocators *allocs,
                                    struct mid_DiagVec *diags);
struct midast_TmpltArgVec
midpar_parse_tmplt_args(midlex_TokenIter l_angle, midlex_TokenIter *out_r_angle,
                        struct midsema_Scope *scope,
                        struct midast_Allocators *allocs,
                        struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
