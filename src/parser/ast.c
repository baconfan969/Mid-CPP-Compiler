#include "parser/ast.h"
#include "diag.h"
#include "generics/bumpalloc.h"
#include "generics/dynarray.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "parser/allocator.h"
#include "parser/astvec.h"
#include "parser/class.h"
#include "parser/decl.h"
#include "parser/end_types.h"
#include "parser/enum.h"
#include "parser/expr.h"
#include "parser/func_decl.h"
#include "parser/namespace.h"
#include "parser/return.h"
#include "parser/template.h"
#include "parser/type.h"
#include "parser/var_decl.h"
#include "sema/scope.h"
#include <string.h>

#ifdef MIDPAR_DEBUG_LOG_NODES
#include <stdio.h>
#endif

void midpar_ast_node_deinit(struct midpar_ASTNode *self)
{
    switch (self->type) {
    case MIDPAR_ASTNODETYPE_ROOT:
        midgen_dyndeinit(&self->root);
        break;

    case MIDPAR_ASTNODETYPE_EXPR:
        midpar_expr_deinit(&self->expr);
        break;

    case MIDPAR_ASTNODETYPE_EXPR_STMT:
        break;

    case MIDPAR_ASTNODETYPE_LAMBDA_CAPTURE:
        break;

    case MIDPAR_ASTNODETYPE_VAR_DECL_INST:
        midpar_var_decl_inst_deinit(&self->var_inst);
        break;

    case MIDPAR_ASTNODETYPE_FUNC_DECL:
        midpar_func_decl_deinit(&self->func_decl);
        break;

    case MIDPAR_ASTNODETYPE_CTOR_MEMB_INIT:
        midpar_ctor_member_init_deinit(&self->memb_init);
        break;

    case MIDPAR_ASTNODETYPE_ENUM:
        midpar_enum_deinit(&self->enum_);
        break;

    case MIDPAR_ASTNODETYPE_CLASS:
        midpar_class_deinit(&self->class_);
        break;

    case MIDPAR_ASTNODETYPE_NAMESPACE:
        midpar_namespace_deinit(&self->nmspace);
        break;

    case MIDPAR_ASTNODETYPE_RETURN:
        break;

    case MIDPAR_ASTNODETYPE_TMPLT:
        midpar_tmplt_deinit(&self->tmplt);
        break;

    case MIDPAR_ASTNODETYPE_TMPLT_PARAM:
        midpar_tmplt_param_deinit(&self->tmplt_param);
        break;
    }
}

void midpar_copy_node(struct midpar_ASTNode *dest,
                      const struct midpar_ASTNode *src,
                      struct midpar_ASTNode *dest_parent,
                      struct midsema_Scope *dest_scope,
                      struct midpar_Allocators *allocs,
                      struct mid_DiagVec *diags)
{
    if (src->err) {
        *dest = (struct midpar_ASTNode){.err = true};
        return;
    }

    *dest = *src;
    dest->parent = dest_parent;

    switch (src->type) {
    case MIDPAR_ASTNODETYPE_ROOT:
        dest->root =
            midpar_copy_nodepvec(&src->root, dest, dest_scope, allocs, diags);
        break;

    case MIDPAR_ASTNODETYPE_EXPR:
        midpar_copy_expr(&dest->expr, &src->expr, dest_scope, allocs, diags);
        break;

    case MIDPAR_ASTNODETYPE_EXPR_STMT:
        midpar_copy_expr_stmt(&dest->expr_stmt, &src->expr_stmt, dest_scope,
                              allocs, diags);
        break;

    case MIDPAR_ASTNODETYPE_LAMBDA_CAPTURE:
        midpar_copy_lambda_capture(&dest->lambda_capture, &src->lambda_capture);
        break;

    case MIDPAR_ASTNODETYPE_VAR_DECL_INST:
        midpar_copy_var_decl_inst(&dest->var_inst, &src->var_inst, dest_scope,
                                  allocs, diags);
        break;

    case MIDPAR_ASTNODETYPE_FUNC_DECL:
        midpar_copy_func_decl(&dest->func_decl, &src->func_decl, dest_scope,
                              allocs, diags);
        break;

    case MIDPAR_ASTNODETYPE_CTOR_MEMB_INIT:
        midpar_copy_ctor_memb_init(&dest->memb_init, &src->memb_init,
                                   dest_scope, allocs, diags);
        break;

    case MIDPAR_ASTNODETYPE_CLASS:
        midpar_copy_class(&dest->class_, &src->class_, dest_scope, allocs,
                          diags);
        break;

    case MIDPAR_ASTNODETYPE_ENUM:
        midpar_copy_enum(&dest->enum_, &src->enum_, dest_scope, allocs, diags);
        break;

    case MIDPAR_ASTNODETYPE_NAMESPACE:
        midpar_copy_namespace(&dest->nmspace, &src->nmspace, dest_scope, allocs,
                              diags);
        break;

    case MIDPAR_ASTNODETYPE_RETURN:
        midpar_copy_return(&dest->ret, &src->ret, dest_scope, allocs, diags);
        break;

    case MIDPAR_ASTNODETYPE_TMPLT:
        midpar_copy_tmplt(&dest->tmplt, &src->tmplt, dest_scope, allocs, diags);
        break;

    case MIDPAR_ASTNODETYPE_TMPLT_PARAM:
        midpar_copy_tmplt_param(&dest->tmplt_param, &src->tmplt_param,
                                dest_scope, allocs, diags);
        break;
    }
}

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
                          const struct midpar_ASTNode *parent)
{
    if (start->type != MIDLEX_TOKENTYPE_IDENTIFIER)
        return false;
    if ((start + 1)->type != MIDLEX_TOKENTYPE_L_PAREN)
        return false;

    assert(parent->type == MIDPAR_ASTNODETYPE_CLASS);
    return !strcmp(start->ident, parent->class_.name);
}

static bool is_dtor_start(const struct midlex_Token *tok)
{
    return tok->type == MIDLEX_TOKENTYPE_BITWISE_NOT; // '~'
}

static struct midpar_ASTNode *alloc_node(const struct midlex_Token *start,
                                         struct midpar_ASTNode *parent,
                                         enum midpar_ASTNodeType type,
                                         struct midpar_Allocators *allocs)
{
    struct midpar_ASTNode *ret;
    midgen_bumpmalloc(&allocs->ast, &ret);
    *ret =
        (struct midpar_ASTNode){.start = start, .parent = parent, .type = type};

    return ret;
}

void midpar_parse_node(struct midpar_ASTNodePVec *out, midlex_TokenIter start,
                       midlex_TokenIter *out_end, struct midpar_ASTNode *parent,
                       struct midsema_Scope *scope,
                       struct midpar_ParseNodeFlags flags,
                       struct midpar_Allocators *allocs,
                       struct mid_DiagVec *diags)
{
#ifdef MIDPAR_DEBUG_LOG_NODES
#define LOG_NODE(x) x
#else
#define LOG_NODE(x)
#endif

    struct midpar_ASTNode *node = nullptr;

    LOG_NODE(
        printf("AST START AT %d:%d\n", start->pos.line, start->pos.column));

    midlex_TokenIter check_type = skip_typequals(start);
    midlex_TokenIter end;
    bool check_semi = true;
    if (is_class_start(check_type->type)) {
        LOG_NODE(printf("CLASS NODE\n"));
        node = alloc_node(start, parent, MIDPAR_ASTNODETYPE_CLASS, allocs);
        end = midpar_parse_class(&node->class_, scope, start, flags.skip_def,
                                 allocs, diags);
    } else if (flags.is_field && is_ctor_start(check_type, parent)) {
        LOG_NODE(printf("CTOR NODE\n"));
        node = alloc_node(start, parent, MIDPAR_ASTNODETYPE_FUNC_DECL, allocs);
        end = midpar_parse_tor(&node->func_decl, start, scope, flags.skip_def,
                               allocs, diags);
        check_semi = !node->func_decl.has_def;
    } else if (flags.is_field && is_dtor_start(check_type)) {
        LOG_NODE(printf("DTOR NODE\n"));
        node = alloc_node(start, parent, MIDPAR_ASTNODETYPE_FUNC_DECL, allocs);
        end = midpar_parse_tor(&node->func_decl, start, scope, flags.skip_def,
                               allocs, diags);
        check_semi = !node->func_decl.has_def;
    } else if (check_type->type == MIDLEX_TOKENTYPE_NAMESPACE) {
        LOG_NODE(printf("NAMESPACE NODE\n"));
        check_semi = false;
        node = alloc_node(start, parent, MIDPAR_ASTNODETYPE_NAMESPACE, allocs);
        end =
            midpar_parse_namespace(&node->nmspace, scope, start, allocs, diags);
    } else if (start->type == MIDLEX_TOKENTYPE_RETURN) {
        LOG_NODE(printf("RETURN NODE\n"));
        node = alloc_node(start, parent, MIDPAR_ASTNODETYPE_RETURN, allocs);
        end = midpar_parse_return(&node->ret, start, scope, allocs, diags);
    } else if (start->type == MIDLEX_TOKENTYPE_TEMPLATE) {
        LOG_NODE(printf("TEMPLATE NODE\n"));
        check_semi = false;
        node = alloc_node(start, parent, MIDPAR_ASTNODETYPE_TMPLT, allocs);
        end = midpar_parse_tmplt(&node->tmplt, scope, start, allocs, diags);
    } else if (midpar_valid_type_start(start, scope)) {
        bool mvp;
        bool is_func = midpar_decl_is_func(start, scope, allocs, &mvp);
        if (is_func) {
            LOG_NODE(printf("FUNC DECL NODE\n"));
            LOG_NODE(printf("mvp = %d\n", mvp));
            node =
                alloc_node(start, parent, MIDPAR_ASTNODETYPE_FUNC_DECL, allocs);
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
        node = alloc_node(start, parent, MIDPAR_ASTNODETYPE_EXPR_STMT, allocs);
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

bool midpar_node_is_templated(const struct midpar_ASTNode *node)
{
    return node->parent && node->parent->type == MIDPAR_ASTNODETYPE_TMPLT;
}

struct midpar_AST midpar_create_ast(const struct midlex_Token *toks)
{
    struct midpar_AST ast = {};

    midgen_bumpmalloc(&ast.allocs.ast, &ast.root);
    *ast.root = (struct midpar_ASTNode){.type = MIDPAR_ASTNODETYPE_ROOT};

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

void midpar_ast_deinit(struct midpar_AST *ast)
{
    midgen_dyndeinit(&ast->diags);
    midpar_allocators_deinit(&ast->allocs);
}

const char *midpar_ast_node_type_to_str(enum midpar_ASTNodeType type)
{
    switch (type) {
    case MIDPAR_ASTNODETYPE_ROOT:
        return "ROOT";

    case MIDPAR_ASTNODETYPE_EXPR:
        return "EXPR";

    case MIDPAR_ASTNODETYPE_EXPR_STMT:
        return "EXPR_STMT";

    case MIDPAR_ASTNODETYPE_LAMBDA_CAPTURE:
        return "LAMBDA_CAPTURE";

    case MIDPAR_ASTNODETYPE_VAR_DECL_INST:
        return "VAR_DECL_INST";

    case MIDPAR_ASTNODETYPE_FUNC_DECL:
        return "FUNC_DECL";

    case MIDPAR_ASTNODETYPE_CTOR_MEMB_INIT:
        return "CTOR_MEMB_INIT";

    case MIDPAR_ASTNODETYPE_CLASS:
        return "CLASS";

    case MIDPAR_ASTNODETYPE_ENUM:
        return "ENUM";

    case MIDPAR_ASTNODETYPE_NAMESPACE:
        return "NAMESPACE";

    case MIDPAR_ASTNODETYPE_RETURN:
        return "RETURN";

    case MIDPAR_ASTNODETYPE_TMPLT:
        return "TMPLT";

    case MIDPAR_ASTNODETYPE_TMPLT_PARAM:
        return "TMPLT_PARAM";
    }
}
