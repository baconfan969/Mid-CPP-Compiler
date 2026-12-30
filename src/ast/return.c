#include "ast/return.h"
#include "ast/ast.h"
#include "sema/typecheck.h"

void midast_copy_return(struct midast_Return *dest,
                        const struct midast_Return *src,
                        struct midsema_Scope *dest_scope,
                        struct midast_Allocators *allocs,
                        struct mid_DiagVec *diags)
{
    if (src->expr) {
        dest->expr = midast_create_expr_node(
            MIDAST_GET_NODE(dest), MIDAST_GET_START(src->expr), allocs);
        midast_copy_expr(dest->expr, src->expr, dest_scope, allocs, diags);
    }

    midsema_typecheck_return(dest, dest_scope, allocs, diags);
}
