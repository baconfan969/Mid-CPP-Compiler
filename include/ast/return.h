#pragma once

#include "ast/allocator.h"
#include "diag.h"
#include "generics/dynarray.h"
#include "lexer/token.h"
#include "sema/scope.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midast_Return {
    struct midast_Expr *expr;
};
midgen_dynarray_struct_named(midast_ReturnPVec, struct midast_Return *);

void midast_copy_return(struct midast_Return *dest,
                        const struct midast_Return *src,
                        struct midsema_Scope *dest_scope,
                        struct midast_Allocators *allocs,
                        struct mid_DiagVec *diags);
midlex_TokenIter midast_parse_return(struct midast_Return *self,
                                     midlex_TokenIter start,
                                     struct midsema_Scope *scope,
                                     struct midast_Allocators *allocs,
                                     struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
