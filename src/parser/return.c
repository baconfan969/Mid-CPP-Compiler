#include "parser/return.h"
#include "diag.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "parser/expr.h"
#include "sema/typecheck.h"

midlex_TokenIter midpar_parse_return(struct midast_Return *self,
                                     midlex_TokenIter start,
                                     struct midsema_Scope *scope,
                                     struct midast_Allocators *allocs,
                                     struct mid_DiagVec *diags)
{
    assert(start->type == MIDLEX_TOKENTYPE_RETURN);

    *self = (struct midast_Return){};

    midlex_TokenIter end = start + 1;

    if (end->type != MIDLEX_TOKENTYPE_SEMICOLON) {
        self->expr = midpar_parse_full_expr(MIDAST_GET_NODE(self), start + 1,
                                            &end, scope, allocs, diags);
    }

    midsema_typecheck_return(self, scope, allocs, diags);

    return end;
}
