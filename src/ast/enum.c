#include "ast/enum.h"
#include "ast/ast.h"
#include "ast/ast_vec.h"
#include "diag.h"
#include "generics/dynarray.h"

void midast_enum_deinit(struct midast_Enum *self)
{
    midgen_dyndeinit(&self->nodes);
}

void midast_copy_enum(struct midast_Enum *dest, const struct midast_Enum *src,
                      struct midsema_Scope *dest_scope,
                      struct midast_Allocators *allocs,
                      struct mid_DiagVec *diags)
{
    *dest = *src;
    dest->nodes = midast_copy_node_vec(&src->nodes, MIDAST_GET_NODE(dest),
                                       dest_scope, allocs, diags);
}
