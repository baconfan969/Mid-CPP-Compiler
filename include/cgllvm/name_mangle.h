#pragma once

#include "ast/func_decl.h"
#include "ast/type.h"

#ifdef __cplusplus
extern "C" {
#endif

char *midllvm_mangle_type(const struct midast_Type *type);
char *midllvm_mangle_func(const struct midast_FuncDecl *func);

#ifdef __cplusplus
}
#endif
