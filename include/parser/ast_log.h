#pragma once

#include "ast/ast.h"
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

// logs the AST to a file in a C++-like format
void midpar_log_ast(const struct midast_AST *ast, FILE *out);
void midpar_log_node(const struct midast_Node *node, FILE *out, int indent);

#ifdef __cplusplus
}
#endif
