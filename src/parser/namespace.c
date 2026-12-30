#include "parser/namespace.h"
#include "ast/allocator.h"
#include "ast/ast_vec.h"
#include "diag.h"
#include "generics/bumpalloc.h"
#include "generics/dynarray.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "parser/ast.h"
#include "parser/find_twin.h"
#include "sema/ident.h"
#include "sema/scope.h"

static void add_nmspace_to_scope(struct midsema_Scope *scope,
                                 struct midast_Namespace *self,
                                 struct mid_DiagVec *diags)
{
    const struct midsema_Ident *old = midsema_add_ident(
        scope, &(struct midsema_Ident){.name = self->name,
                                       .decl = MIDAST_GET_NODE(self),
                                       .def = MIDAST_GET_NODE(self),
                                       .type = MIDSEMA_IDENTTYPE_NAMESPACE});

    if (old) {
        midgen_dynpush(diags, middiag_ident_redefined_err(
                                  self->name, MIDAST_GET_START(self)));
    } else {
        self->ident = midsema_identptr_to_last(scope);
    }
}

//   namespace Name { ... }
//   ^              ^
// start           ret
static midlex_TokenIter parse_entry(struct midast_Namespace *self,
                                    struct midsema_Scope *scope,
                                    midlex_TokenIter start,
                                    struct mid_DiagVec *diags)
{
    midlex_TokenIter name_idx = start + 1;
    if (name_idx->type != MIDLEX_TOKENTYPE_IDENTIFIER) {
        midgen_dynpush(diags, middiag_expected_token_err("identifier", start));
        MIDAST_GET_ERR(self) = true;
        return name_idx;
    }

    self->name = name_idx->ident;

    add_nmspace_to_scope(scope, self, diags);
    return name_idx + 1;
}

static void setup_scope(struct midsema_Scope *parent,
                        struct midast_Namespace *self,
                        struct midast_Allocators *allocs)
{
    midgen_bumpmalloc(&allocs->scope, &self->scope);
    *self->scope = (struct midsema_Scope){.parent = parent,
                                          .node = MIDAST_GET_NODE(self),
                                          .type = MIDSEMA_SCOPETYPE_NAMESPACE};
    midgen_dynpush(&parent->childs, self->scope);
}

midlex_TokenIter midpar_parse_namespace(struct midast_Namespace *self,
                                        struct midsema_Scope *parent,
                                        midlex_TokenIter start,
                                        struct midast_Allocators *allocs,
                                        struct mid_DiagVec *diags)
{
    *self = (struct midast_Namespace){};
    setup_scope(parent, self, allocs);

    midlex_TokenIter lcurly = parse_entry(self, parent, start, diags);
    if (lcurly->type != MIDLEX_TOKENTYPE_L_CURLY) {
        midgen_dynpush(diags, middiag_expected_token_err("'{'", start));
        MIDAST_GET_ERR(self) = true;
        return lcurly;
    }

    midlex_TokenIter rcurly = midpar_find_twin_curly(lcurly, nullptr);
    if (!rcurly) {
        midgen_dynpush(diags, middiag_expected_token_err("'}'", start));
        MIDAST_GET_ERR(self) = true;
        return lcurly + 1;
    }

    for (midlex_TokenIter i = lcurly + 1; i < rcurly;) {
        midpar_parse_node(
            &self->childs, i, &i, MIDAST_GET_NODE(self), self->scope,
            (struct midpar_ParseNodeFlags){.skip_def = false}, allocs, diags);
    }

    return rcurly + 1;
}
