#pragma once

#include "ast/allocator.h"
#include "ast/ast_vec.h"
#include "ast/type.h"
#include "diag.h"
#include "lexer/token.h"

#ifdef __cplusplus
extern "C" {
#endif

// skip_init                    - if true, the initializer expression for each
//                                param that has one is skipped.
struct midast_VarDeclPVec
midpar_parse_func_params(midlex_TokenIter lparen, midlex_TokenIter *out_rparen,
                         struct midast_Node *parent, bool skip_init,
                         struct midsema_Scope *scope, bool *out_variadic,
                         struct midast_Allocators *allocs,
                         struct mid_DiagVec *diags);
// skip_def -  if true, the func definition won't be parsed, but def_start will
//             still be set to the first token of the definition and has_def
//             will still be set to true if there is a definition. used by
//             classes, which parse declarations first then definitions.
//             NOTE: if skip_def is true, midsema_typecheck_func_decl is not
//                   called
midlex_TokenIter midpar_parse_func_decl(struct midast_FuncDecl *self,
                                        midlex_TokenIter start,
                                        struct midsema_Scope *scope,
                                        bool skip_def,
                                        struct midast_Allocators *allocs,
                                        struct mid_DiagVec *diags);
midlex_TokenIter midpar_parse_tor(struct midast_FuncDecl *self,
                                  midlex_TokenIter start,
                                  struct midsema_Scope *scope, bool skip_def,
                                  struct midast_Allocators *allocs,
                                  struct mid_DiagVec *diags);
midlex_TokenIter midpar_parse_type_cast_overload(
    struct midast_FuncDecl *self, midlex_TokenIter start,
    struct midsema_Scope *scope, bool skip_def,
    struct midast_Allocators *allocs, struct mid_DiagVec *diags);

// returns the idx of the closing curly bracket or semicolon marking the end
// of the function
const struct midlex_Token *
midpar_parse_func_body(struct midast_FuncDecl *self, midlex_TokenIter start,
                       struct midast_Allocators *allocs,
                       struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
