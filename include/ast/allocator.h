#pragma once

#include "generics/bumpalloc.h"

#ifdef __cplusplus
extern "C" {
#endif

midgen_bumpalloc_struct_named(midast_NodeBump, struct midast_Node);
midgen_bumpalloc_struct_named(midsema_ScopeBump, struct midsema_Scope);

struct midast_Allocators {
    struct midast_NodeBump ast;
    struct midsema_ScopeBump scope;
};

void midast_allocators_deinit(struct midast_Allocators *allocs);

#ifdef __cplusplus
}
#endif
