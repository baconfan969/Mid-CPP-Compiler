#include "parser/ast.h"
#include "ast/allocator.h"
#include "ast/ast_vec.h"
#include "diag.h"
#include "generics/bumpalloc.h"
#include "generics/dynarray.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "parser/class.h"
#include "parser/decl.h"
#include "parser/end_types.h"
#include "parser/expr.h"
#include "parser/func_decl.h"
#include "parser/namespace.h"
#include "parser/return.h"
#include "parser/scope.h"
#include "parser/template.h"
#include "parser/type.h"
#include "parser/var_decl.h"
#include "sema/scope.h"
#include <string.h>

#ifdef MIDAST_DEBUG_LOG_NODES
#include <stdio.h>
#endif

static bool is_class_start(enum midlex_TokenType type)
{
    return type == MIDLEX_TOKENTYPE_CLASS || type == MIDLEX_TOKENTYPE_STRUCT ||
           type == MIDLEX_TOKENTYPE_UNION;
}

static midlex_TokenIter skip_typequals(midlex_TokenIter start)
{
    midlex_TokenIter i = start;
    while (midlex_is_typequal(i->type) || midlex_is_funcqual(i->type))
        ++i;

    return i;
}

static bool is_ctor_start(midlex_TokenIter start,
                          const struct midsema_Scope *parent)
{
    if (midpar_is_scope_res(start)) {
        struct midpar_ScopeResResult res =
            midpar_parse_scope_res(start, &start, parent, nullptr);
        if (res.failed || res.is_operator)
            return false;

        parent = res.ident->parent;
        --start;
    } else if (start->type != MIDLEX_TOKENTYPE_IDENTIFIER) {
        return false;
    }

    if ((start + 1)->type != MIDLEX_TOKENTYPE_L_PAREN)
        return false;

    if (parent->type != MIDSEMA_SCOPETYPE_CLASS)
        return false;
    if (!parent->node->class_.name)
        return false;

    return !strcmp(start->ident, parent->node->class_.name);
}

static bool is_dtor_start(midlex_TokenIter start)
{
    if (midpar_is_scope_res(start))
        start = midpar_skip_scope_res(start);

    return start->type == MIDLEX_TOKENTYPE_BITWISE_NOT; // '~'
}

static bool is_type_cast_overload_start(midlex_TokenIter start)
{
    if (midpar_is_scope_res(start))
        start = midpar_skip_scope_res(start);

    return start->type == MIDLEX_TOKENTYPE_OPERATOR;
}

static struct midast_Node *alloc_node(const struct midlex_Token *start,
                                      struct midast_Node *parent,
                                      enum midast_NodeKind type,
                                      struct midast_Allocators *allocs)
{
    struct midast_Node *ret;
    midgen_bumpmalloc(&allocs->ast, &ret);
    *ret = (struct midast_Node){.start = start, .parent = parent, .kind = type};

    return ret;
}

void midpar_parse_node(struct midast_NodePVec *out, midlex_TokenIter start,
                       midlex_TokenIter *out_end, struct midast_Node *parent,
                       struct midsema_Scope *scope,
                       struct midpar_ParseNodeFlags flags,
                       struct midast_Allocators *allocs,
                       struct mid_DiagVec *diags)
{
#ifdef MIDAST_DEBUG_LOG_NODES
#define LOG_NODE(x) x
#else
#define LOG_NODE(x)
#endif

    struct midast_Node *node = nullptr;

    LOG_NODE(
        printf("AST START AT %d:%d\n", start->pos.line, start->pos.column));

    midlex_TokenIter check_type = skip_typequals(start);
    midlex_TokenIter end;
    bool check_semi = true;
    if (is_class_start(check_type->type)) {
        LOG_NODE(printf("CLASS NODE\n"));
        node = alloc_node(start, parent, MIDAST_NODE_CLASS, allocs);
        end = midpar_parse_class(&node->class_, scope, start, flags.skip_def,
                                 allocs, diags);
    } else if (is_ctor_start(check_type, scope)) {
        LOG_NODE(printf("CTOR NODE\n"));
        node = alloc_node(start, parent, MIDAST_NODE_FUNC_DECL, allocs);
        end = midpar_parse_tor(&node->func_decl, start, scope, flags.skip_def,
                               allocs, diags);
        check_semi = !node->func_decl.has_def;
    } else if (is_dtor_start(check_type)) {
        LOG_NODE(printf("DTOR NODE\n"));
        node = alloc_node(start, parent, MIDAST_NODE_FUNC_DECL, allocs);
        end = midpar_parse_tor(&node->func_decl, start, scope, flags.skip_def,
                               allocs, diags);
        check_semi = !node->func_decl.has_def;
    } else if (is_type_cast_overload_start(check_type)) {
        LOG_NODE(printf("TYPE CAST OVERLOAD NODE\n"));
        node = alloc_node(start, parent, MIDAST_NODE_FUNC_DECL, allocs);
        end = midpar_parse_type_cast_overload(&node->func_decl, start, scope,
                                              flags.skip_def, allocs, diags);
        check_semi = !node->func_decl.has_def;
    } else if (check_type->type == MIDLEX_TOKENTYPE_NAMESPACE) {
        LOG_NODE(printf("NAMESPACE NODE\n"));
        check_semi = false;
        node = alloc_node(start, parent, MIDAST_NODE_NAMESPACE, allocs);
        end =
            midpar_parse_namespace(&node->nmspace, scope, start, allocs, diags);
    } else if (start->type == MIDLEX_TOKENTYPE_RETURN) {
        LOG_NODE(printf("RETURN NODE\n"));
        node = alloc_node(start, parent, MIDAST_NODE_RETURN, allocs);
        end = midpar_parse_return(&node->ret, start, scope, allocs, diags);
    } else if (start->type == MIDLEX_TOKENTYPE_TEMPLATE) {
        LOG_NODE(printf("TEMPLATE NODE\n"));
        check_semi = false;
        node = alloc_node(start, parent, MIDAST_NODE_TMPLT, allocs);
        end = midpar_parse_tmplt(&node->tmplt, scope, start, allocs, diags);
    } else if (midpar_valid_type_start(start, scope)) {
        bool mvp;
        bool is_func = midpar_decl_is_func(start, scope, allocs, &mvp);
        if (is_func) {
            LOG_NODE(printf("FUNC DECL NODE\n"));
            LOG_NODE(printf("mvp = %d\n", mvp));
            node = alloc_node(start, parent, MIDAST_NODE_FUNC_DECL, allocs);
            end = midpar_parse_func_decl(&node->func_decl, start, scope,
                                         flags.skip_def, allocs, diags);
            check_semi = !node->func_decl.has_def;
        } else {
            LOG_NODE(printf("VAR DECL NODE\n"));
            midpar_parse_var_decl_list(
                out, parent, start, &end, MIDPAR_VARDECL_ENDTYPES,
                (struct midpar_ParseVarDeclFlags){.add_to_scope = true,
                                                  .skip_init = flags.skip_def},
                scope, allocs, diags);
        }
    } else if (start->type == MIDLEX_TOKENTYPE_R_CURLY) {
        end = start;
    } else {
        LOG_NODE(printf("EXPR STMT NODE\n"));
        node = alloc_node(start, parent, MIDAST_NODE_EXPR_STMT, allocs);
        midpar_parse_expr_stmt(&node->expr_stmt, start, &end, scope, allocs,
                               diags);
    }

    if (check_semi && end->type != MIDLEX_TOKENTYPE_SEMICOLON)
        midgen_dynpush(diags, middiag_missing_semicolon_err(end - 1));
    else if (check_semi)
        ++end;

    if (out_end)
        *out_end = end;
    LOG_NODE(printf("AST END\n"));

    if (node)
        midgen_dynpush(out, node);

#undef LOG_NODE
}

struct midast_AST midpar_create_ast(const struct midlex_Token *toks)
{
    struct midast_AST ast = {};

    midgen_bumpmalloc(&ast.allocs.ast, &ast.root);
    *ast.root = (struct midast_Node){.kind = MIDAST_NODE_ROOT};

    midgen_bumpmalloc(&ast.allocs.scope, &ast.root_scope);
    *ast.root_scope = (struct midsema_Scope){.type = MIDSEMA_SCOPETYPE_ROOT,
                                             .node = ast.root};

    for (midlex_TokenIter i = &toks[0]; i->type != MIDLEX_TOKENTYPE_END;) {
        midpar_parse_node(&ast.root->root, i, &i, ast.root, ast.root_scope,
                          (struct midpar_ParseNodeFlags){.skip_def = false},
                          &ast.allocs, &ast.diags);
    }

    return ast;
}
