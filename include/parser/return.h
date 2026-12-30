#pragma once

#include "ast/allocator.h"
#include "ast/return.h"
#include "diag.h"
#include "lexer/token.h"
#include "sema/scope.h"

#ifdef __cplusplus
extern "C" {
#endif

midlex_TokenIter midpar_parse_return(struct midast_Return *self,
                                     midlex_TokenIter start,
                                     struct midsema_Scope *scope,
                                     struct midast_Allocators *allocs,
                                     struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
