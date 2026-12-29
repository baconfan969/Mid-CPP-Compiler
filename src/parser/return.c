#include "parser/return.h"
#include "diag.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "parser/ast.h"
#include "parser/expr.h"
#include "sema/typecheck.h"

void midpar_copy_return(struct midpar_Return *dest,
                        const struct midpar_Return *src,
                        struct midsema_Scope *dest_scope,
                        struct midpar_Allocators *allocs,
                        struct mid_DiagVec *diags)
{
    if (src->expr) {
        dest->expr = midpar_create_expr_node(
            MIDPAR_GET_NODE(dest), MIDPAR_GET_START(src->expr), allocs);
        midpar_copy_expr(dest->expr, src->expr, dest_scope, allocs, diags);
    }

    midsema_typecheck_return(dest, dest_scope, allocs, diags);
}

midlex_TokenIter midpar_parse_return(struct midpar_Return *self,
                                     midlex_TokenIter start,
                                     struct midsema_Scope *scope,
                                     struct midpar_Allocators *allocs,
                                     struct mid_DiagVec *diags)
{
    assert(start->type == MIDLEX_TOKENTYPE_RETURN);

    *self = (struct midpar_Return){};

    midlex_TokenIter end = start + 1;

    if (end->type != MIDLEX_TOKENTYPE_SEMICOLON) {
        self->expr = midpar_parse_full_expr(MIDPAR_GET_NODE(self), start + 1,
                                            &end, scope, allocs, diags);
    }

    midsema_typecheck_return(self, scope, allocs, diags);

    return end;
}
