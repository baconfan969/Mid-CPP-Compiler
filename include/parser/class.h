#pragma once

#include "ast/allocator.h"
#include "ast/ast_vec.h"
#include "ast/class.h"
#include "diag.h"
#include "lexer/token.h"
#include "sema/scope.h"

#ifdef __cplusplus
extern "C" {
#endif

// returns the end of the class
midlex_TokenIter midpar_parse_class(struct midast_Class *self,
                                    struct midsema_Scope *scope,
                                    midlex_TokenIter start, bool skip_def,
                                    struct midast_Allocators *allocs,
                                    struct mid_DiagVec *diags);
void midpar_parse_class_def(struct midast_Class *self,
                            struct midsema_Scope *scope,
                            struct midast_Allocators *allocs,
                            struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
