#pragma once

#include "parser/ast.h"
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

void midsema_dump_json(const struct midpar_ASTNode *root, FILE *out);

#ifdef __cplusplus
}
#endif
