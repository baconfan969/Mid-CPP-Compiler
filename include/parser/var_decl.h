#pragma once

#include "ast/allocator.h"
#include "ast/ast_vec.h"
#include "ast/type.h"
#include "diag.h"
#include "ints.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "sema/scope.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midpar_ParseVarDeclFlags {
    bool add_to_scope; // if true, the variable is added as an identifier in
                       // the passed scope.
    /*
    bool single_inst;  // if true, the declaration is parsed under the
                       // assumption that it only declares a single instance.
                       // this is the case for stuff like function parameters.
                       */
    bool skip_init; // if true, the var initializer won't be parsed, but
                    // init_start will still be set to the first token of
                    // the initializer if there is one.
};

// out                      - every var decl gets appended to this vec.
void midpar_parse_var_decl_list(
    struct midast_NodePVec *out, struct midast_Node *parent,
    midlex_TokenIter start, midlex_TokenIter *out_end,
    const enum midlex_TokenType *end_types, mid_isize n_end_types,
    struct midpar_ParseVarDeclFlags flags, struct midsema_Scope *scope,
    struct midast_Allocators *allocs, struct mid_DiagVec *diags);
// scope     - ignored if add_to_scope is false.
void midpar_parse_var_decl(
    struct midast_VarDecl *self, midlex_TokenIter start,
    midlex_TokenIter *out_end, const enum midlex_TokenType *end_types,
    mid_isize n_end_types, const struct midast_Type *base,
    struct midsema_Scope *scope, struct midpar_ParseVarDeclFlags flags,
    struct midast_Allocators *allocs, struct mid_DiagVec *diags);
// skip_init            - if true, the initializers for each param that has one
//                        is skipped.
void midpar_parse_param_decl(struct midast_VarDecl *self,
                             midlex_TokenIter start, midlex_TokenIter *out_end,
                             bool skip_init, struct midsema_Scope *scope,
                             struct midast_Allocators *allocs,
                             struct mid_DiagVec *diags);

midlex_TokenIter midpar_parse_var_decl_def(struct midast_VarDecl *inst,
                                           struct midsema_Scope *scope,
                                           struct midast_Allocators *allocs,
                                           struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
