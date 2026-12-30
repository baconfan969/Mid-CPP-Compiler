#pragma once

#include "ast/ast.h"

#ifdef __cplusplus
extern "C" {
#endif

void midllvm_init_codegen(void);
void midllvm_codegen(const struct midast_Node *root);

#ifdef __cplusplus
}
#endif
