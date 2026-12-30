#pragma once

#include "ast/ast.h"
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

// logs in a C++-like format
void midast_log(const struct midast_AST *ast, FILE *out);

#ifdef __cplusplus
}
#endif
