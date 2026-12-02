#include "parser/allocator.h"
#include "generics/bumpalloc.h"
#include "parser/ast.h"
#include "parser/expr.h"
#include "sema/scope.h"

void midpar_allocators_deinit(struct midpar_Allocators *allocers)
{
    midgen_bumpdeinit(&allocers->expr, midpar_expr_deinit);
    midgen_bumpdeinit(&allocers->ast, midpar_ast_node_deinit);
    midgen_bumpdeinit(&allocers->scope, midsema_scope_deinit);
}
