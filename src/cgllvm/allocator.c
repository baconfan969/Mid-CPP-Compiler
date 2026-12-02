#include "cgllvm/allocator.h"
#include "cgllvm/scope.h"
#include "generics/bumpalloc.h"

void midllvm_allocators_deinit(struct midllvm_Allocators *allocs)
{
    midgen_bumpdeinit(&allocs->scope, midllvm_scope_deinit);
}
