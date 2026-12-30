#pragma once

#include "ast/allocator.h"
#include "ast/ast_vec.h"
#include "ast/namespace.h"
#include "diag.h"
#include "lexer/token.h"
#include "sema/scope.h"

#ifdef __cplusplus
extern "C" {
#endif

void midpar_namespace_deinit(struct midast_Namespace *self);
void midpar_copy_namespace(struct midast_Namespace *dest,
                           const struct midast_Namespace *src,
                           struct midsema_Scope *dest_scope,
                           struct midast_Allocators *allocs,
                           struct mid_DiagVec *diags);
midlex_TokenIter midpar_parse_namespace(struct midast_Namespace *self,
                                        struct midsema_Scope *scope,
                                        midlex_TokenIter start,
                                        struct midast_Allocators *allocs,
                                        struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
