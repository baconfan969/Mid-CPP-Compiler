#pragma once

#include "diag.h"
#include "generics/dynarray.h"
#include "lexer/token.h"
#include "parser/allocator.h"
#include "sema/scope.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midpar_Return {
    struct midpar_Expr *expr;
};
midgen_dynarray_struct_named(midpar_ReturnPVec, struct midpar_Return *);

void midpar_copy_return(struct midpar_Return *dest,
                        const struct midpar_Return *src,
                        struct midsema_Scope *dest_scope,
                        struct midpar_Allocators *allocs,
                        struct mid_DiagVec *diags);
midlex_TokenIter midpar_parse_return(struct midpar_Return *self,
                                     midlex_TokenIter start,
                                     struct midsema_Scope *scope,
                                     struct midpar_Allocators *allocs,
                                     struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
