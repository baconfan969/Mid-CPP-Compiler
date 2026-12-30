#pragma once

#include "ast/ast.h"
#include "ast/ast_vec.h"
#include "diag.h"
#include "lexer/token.h"
#include "sema/scope.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midpar_ParseNodeFlags {
    bool skip_def;
    bool is_field; // is the node a field of a class.
                   // parent is assumed to be the parent class.
};

// FIXME: prolly best to eventually make separate functions for parsing nodes
//        in functions and classes.
// out                      - every node that got parsed (there may be more
//                            than one) gets appended.
// skip_def                 - if true and the node has a
//                            definition / initializer, then it
//                            won't be parsed and instead be skipped
void midpar_parse_node(struct midast_NodePVec *out, midlex_TokenIter start,
                       midlex_TokenIter *out_end, struct midast_Node *parent,
                       struct midsema_Scope *scope,
                       struct midpar_ParseNodeFlags flags,
                       struct midast_Allocators *allocs,
                       struct mid_DiagVec *diags);

struct midast_AST midpar_create_ast(const struct midlex_Token *toks);

#ifdef __cplusplus
}
#endif
