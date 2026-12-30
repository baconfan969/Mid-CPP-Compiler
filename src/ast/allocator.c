#include "ast/allocator.h"
#include "ast/ast.h"
#include "generics/bumpalloc.h"
#include "sema/scope.h"

void midast_allocators_deinit(struct midast_Allocators *allocers)
{
    midgen_bumpdeinit(&allocers->ast, midast_node_deinit);
    midgen_bumpdeinit(&allocers->scope, midsema_scope_deinit);
}
