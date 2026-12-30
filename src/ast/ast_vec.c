#include "ast/ast_vec.h"
#include "ast/ast.h"
#include "generics/bumpalloc.h"
#include "generics/dynarray.h"
#include "ints.h"

struct midast_NodePVec midast_copy_node_vec(const struct midast_NodePVec *src,
                                            struct midast_Node *dest_parent,
                                            struct midsema_Scope *dest_scope,
                                            struct midast_Allocators *allocs,
                                            struct mid_DiagVec *diags)
{
    struct midast_NodePVec ret = {};
    midgen_dynreserve(&ret, src->len);

    for (mid_isize i = 0; i < src->len; ++i) {
        struct midast_Node *cpy;
        midgen_bumpmalloc(&allocs->ast, &cpy);

        midast_copy_node(cpy, src->arr[i], dest_parent, dest_scope, allocs,
                         diags);

        midgen_dynpush(&ret, cpy);
    }

    return ret;
}
