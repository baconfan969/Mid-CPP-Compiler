#pragma once

#include "ast/ast.h"
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

void midsema_dump_json(const struct midast_AST *ast, FILE *out);

#ifdef __cplusplus
}
#endif
