#include "parser/expr.h"
#include "diag.h"
#include "generics/bumpalloc.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "literal.h"
#include "macros.h"
#include "parser/allocator.h"
#include "parser/ast.h"
#include "parser/astvec.h"
#include "parser/expr_type.h"
#include "parser/find_twin.h"
#include "parser/func_decl.h"
#include "parser/return.h"
#include "parser/type.h"
#include "parser/var_decl.h"
#include "sema/expr.h"
#include "sema/ident.h"
#include "sema/scope.h"
#include "sema/typecheck.h"
#include <assert.h>
#include <stdio.h>

static struct midpar_Expr *
parse_expr_impl(struct midpar_ASTNode *parent, midlex_TokenIter start,
                midlex_TokenIter *out_end, bool skip_comma_layer,
                struct midsema_Scope *scope, struct midpar_Allocators *allocs,
                struct mid_DiagVec *diags);

static struct midpar_Expr *create_expr_node(struct midpar_ASTNode *parent,
                                            const struct midlex_Token *tok,
                                            struct midpar_Allocators *allocs)
{
    struct midpar_ASTNode *node;
    midgen_bumpmalloc(&allocs->ast, &node);
    *node = (struct midpar_ASTNode){
        .parent = parent, .start = tok, .type = MIDPAR_ASTNODETYPE_EXPR};

    return &node->expr;
}

static struct midpar_Expr *
create_err_expr_node(struct midpar_ASTNode *parent,
                     const struct midlex_Token *tok,
                     struct midpar_Allocators *allocs)
{
    struct midpar_ASTNode *node;
    midgen_bumpmalloc(&allocs->ast, &node);
    *node = (struct midpar_ASTNode){.parent = parent,
                                    .start = tok,
                                    .type = MIDPAR_ASTNODETYPE_EXPR,
                                    .err = true};

    return &node->expr;
}

struct midpar_Expr *midpar_create_expr_node(struct midpar_ASTNode *parent,
                                            const struct midlex_Token *tok,
                                            struct midpar_Allocators *allocs)
{
    return create_expr_node(parent, tok, allocs);
}

static struct midpar_Expr *lit_tok_to_expr(struct midpar_ASTNode *parent,
                                           const struct midlex_Token *tok,
                                           struct midpar_Allocators *allocs)
{
    assert(midlex_is_lit(tok->type));

    struct midpar_Expr *ret = create_expr_node(parent, tok, allocs);
    *ret = (struct midpar_Expr){.info.val.raw_v = tok->val,
                                .valtype = MIDPAR_EXPRVALUE_PRVALUE};

    switch (tok->type) {
    case MIDLEX_TOKENTYPE_CHAR_LIT:
        ret->type = MIDPAR_EXPRTYPE_CHAR_LIT;
        break;

    case MIDLEX_TOKENTYPE_WCHAR_LIT:
        ret->type = MIDPAR_EXPRTYPE_WCHAR_LIT;
        break;

    case MIDLEX_TOKENTYPE_CHAR16_LIT:
        ret->type = MIDPAR_EXPRTYPE_CHAR16_LIT;
        break;

    case MIDLEX_TOKENTYPE_CHAR32_LIT:
        ret->type = MIDPAR_EXPRTYPE_CHAR32_LIT;
        break;

    case MIDLEX_TOKENTYPE_STRING_LIT:
        ret->type = MIDPAR_EXPRTYPE_STRING_LIT;
        break;

    case MIDLEX_TOKENTYPE_WSTRING_LIT:
        ret->type = MIDPAR_EXPRTYPE_WSTRING_LIT;
        break;

    case MIDLEX_TOKENTYPE_STRING16_LIT:
        ret->type = MIDPAR_EXPRTYPE_STRING16_LIT;
        break;

    case MIDLEX_TOKENTYPE_STRING32_LIT:
        ret->type = MIDPAR_EXPRTYPE_STRING32_LIT;
        break;

    case MIDLEX_TOKENTYPE_INT_LIT:
        ret->type = MIDPAR_EXPRTYPE_INT_LIT;
        break;

    case MIDLEX_TOKENTYPE_UINT_LIT:
        ret->type = MIDPAR_EXPRTYPE_UINT_LIT;
        break;

    case MIDLEX_TOKENTYPE_LONG_LIT:
        ret->type = MIDPAR_EXPRTYPE_LONG_LIT;
        break;

    case MIDLEX_TOKENTYPE_ULONG_LIT:
        ret->type = MIDPAR_EXPRTYPE_ULONG_LIT;
        break;

    case MIDLEX_TOKENTYPE_LONGLONG_LIT:
        ret->type = MIDPAR_EXPRTYPE_LONGLONG_LIT;
        break;

    case MIDLEX_TOKENTYPE_ULONGLONG_LIT:
        ret->type = MIDPAR_EXPRTYPE_ULONGLONG_LIT;
        break;

    case MIDLEX_TOKENTYPE_FLOAT_LIT:
        ret->type = MIDPAR_EXPRTYPE_FLOAT_LIT;
        break;

    case MIDLEX_TOKENTYPE_DOUBLE_LIT:
        ret->type = MIDPAR_EXPRTYPE_DOUBLE_LIT;
        break;

    case MIDLEX_TOKENTYPE_LONGDOUBLE_LIT:
        ret->type = MIDPAR_EXPRTYPE_LONGDOUBLE_LIT;
        break;

    case MIDLEX_TOKENTYPE_BOOL_LIT:
        ret->type = MIDPAR_EXPRTYPE_BOOL_LIT;
        break;

    case MIDLEX_TOKENTYPE_NULLPTR_LIT:
        ret->type = MIDPAR_EXPRTYPE_NULLPTR_LIT;
        break;

    default:
        MID_CRASH("token is not literal");
    }

    ret->info.val.raw_kind = midsema_lit_expr_value_kind(ret->type);

    return ret;
}

static struct midpar_Expr *ident_tok_to_expr(struct midpar_ASTNode *parent,
                                             const struct midlex_Token *tok,
                                             struct midpar_Allocators *allocs)
{
    assert(tok->type == MIDLEX_TOKENTYPE_IDENTIFIER);

    struct midpar_Expr *ret = create_expr_node(parent, tok, allocs);
    *ret = (struct midpar_Expr){.info.ident = tok->ident,
                                .type = MIDPAR_EXPRTYPE_IDENTIFIER};
    return ret;
}

static struct midpar_Expr *this_tok_to_expr(struct midpar_ASTNode *parent,
                                            const struct midlex_Token *tok,
                                            struct midpar_Allocators *allocs)
{
    struct midpar_Expr *ret = create_expr_node(parent, tok, allocs);
    *ret = (struct midpar_Expr){.info.ident = tok->ident,
                                .type = MIDPAR_EXPRTYPE_THIS};
    return ret;
}

// the expressions are appended to exprs
static void parse_exprs(struct midpar_ASTNode *parent,
                        struct midpar_ExprPVec *exprs, midlex_TokenIter start,
                        midlex_TokenIter end, struct midsema_Scope *scope,
                        struct midpar_Allocators *allocs,
                        struct mid_DiagVec *diags)
{
    for (midlex_TokenIter i = start; i < end; ++i) {
        struct midpar_Expr *arg =
            parse_expr_impl(parent, i, &i, true, scope, allocs, diags);
        midgen_dynpush(exprs, arg);

        if (i < end && i->type != MIDLEX_TOKENTYPE_COMMA) {
            midgen_dynpush(diags, middiag_expected_token_err("','", i - 1));
        }
    }
}

static void parse_expr_list_args(struct midpar_ASTNode *parent,
                                 struct midpar_ExprPVec *args,
                                 midlex_TokenIter lparen,
                                 midlex_TokenIter *out_end,
                                 struct midsema_Scope *scope,
                                 struct midpar_Allocators *allocs,
                                 struct mid_DiagVec *diags)
{
    assert(lparen->type == MIDLEX_TOKENTYPE_L_PAREN);

    auto rparen = midpar_find_twin_paren(lparen, nullptr);
    if (rparen == nullptr) {
        midgen_dynpush(diags, middiag_expected_token_err("')'", lparen));
        rparen = lparen;
    }

    *out_end = rparen + 1;

    parse_exprs(parent, args, lparen + 1, rparen, scope, allocs, diags);
}

static void parse_init_list_args(struct midpar_ASTNode *parent,
                                 struct midpar_ExprPVec *args,
                                 midlex_TokenIter lcurly,
                                 midlex_TokenIter *out_end,
                                 struct midsema_Scope *scope,
                                 struct midpar_Allocators *allocs,
                                 struct mid_DiagVec *diags)
{
    assert(lcurly->type == MIDLEX_TOKENTYPE_L_CURLY);

    auto rcurly = midpar_find_twin_curly(lcurly, nullptr);
    if (rcurly == nullptr) {
        midgen_dynpush(diags, middiag_expected_token_err("'}'", lcurly));
        rcurly = lcurly;
    }

    *out_end = rcurly + 1;

    parse_exprs(parent, args, lcurly + 1, rcurly, scope, allocs, diags);
}

// a sub expression is a part of an expression encased in parentheses
static struct midpar_Expr *
parse_sub_expr(struct midpar_ASTNode *parent, midlex_TokenIter l_paren,
               midlex_TokenIter *out_end, struct midsema_Scope *scope,
               struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    struct midpar_Expr *ret = parse_expr_impl(parent, l_paren + 1, out_end,
                                              false, scope, allocs, diags);

    if ((*out_end)->type != MIDLEX_TOKENTYPE_R_PAREN)
        midgen_dynpush(diags, middiag_expected_token_err("')'", l_paren));
    else
        ++*out_end;

    return ret;
}

static bool is_end_type(enum midlex_TokenType type,
                        const enum midlex_TokenType *end_types,
                        mid_isize n_end_types)
{
    for (mid_isize i = 0; i < n_end_types; ++i)
        if (type == end_types[i])
            return true;
    return false;
}

static struct midpar_Expr *create_unary_op(struct midpar_ASTNode *parent,
                                           const struct midlex_Token *tok,
                                           enum midpar_ExprType type,
                                           struct midpar_Expr *child,
                                           struct midpar_Allocators *allocs)
{
    struct midpar_Expr *ret = create_expr_node(parent, tok, allocs);
    MIDPAR_GET_PARENT(child) = MIDPAR_GET_NODE(ret);
    *ret = (struct midpar_Expr){.info.child = child, .type = type};

    return ret;
}

static struct midpar_Expr *
create_bin_op(struct midpar_ASTNode *parent, const struct midlex_Token *tok,
              enum midpar_ExprType type, struct midpar_Expr *lhs,
              struct midpar_Expr *rhs, struct midpar_Allocators *allocs)
{
    struct midpar_Expr *ret = create_expr_node(parent, tok, allocs);
    MIDPAR_GET_PARENT(lhs) = MIDPAR_GET_NODE(ret);
    MIDPAR_GET_PARENT(rhs) = MIDPAR_GET_NODE(ret);
    *ret = (struct midpar_Expr){
        .info.bin.lhs = lhs, .info.bin.rhs = rhs, .type = type};

    return ret;
}

static struct midpar_Expr *
create_tri_op(struct midpar_ASTNode *parent, const struct midlex_Token *tok,
              enum midpar_ExprType type, struct midpar_Expr *e1,
              struct midpar_Expr *e2, struct midpar_Expr *e3,
              struct midpar_Allocators *allocs)
{
    struct midpar_Expr *ret = create_expr_node(parent, tok, allocs);
    MIDPAR_GET_PARENT(e1) = MIDPAR_GET_NODE(ret);
    MIDPAR_GET_PARENT(e2) = MIDPAR_GET_NODE(ret);
    MIDPAR_GET_PARENT(e3) = MIDPAR_GET_NODE(ret);
    *ret = (struct midpar_Expr){.info.tri.args[0] = e1,
                                .info.tri.args[1] = e2,
                                .info.tri.args[2] = e3,
                                .type = type};

    return ret;
}

// start points to the lhs of the scope res
static struct midpar_Expr *parse_identifier(struct midpar_ASTNode *parent,
                                            midlex_TokenIter start,
                                            midlex_TokenIter *out_end,
                                            struct midpar_Allocators *allocs,
                                            struct mid_DiagVec *diags)
{
    assert(start->type == MIDLEX_TOKENTYPE_IDENTIFIER);
    struct midpar_Expr *lhs = ident_tok_to_expr(parent, start, allocs);

    midlex_TokenIter cur = start + 1;

    while (cur->type == MIDLEX_TOKENTYPE_SCOPE_RES) {
        midlex_TokenIter op = cur++;

        if (cur->type != MIDLEX_TOKENTYPE_IDENTIFIER) {
            midgen_dynpush(diags, middiag_expected_token_err("identifier", op));
            break;
        }

        struct midpar_Expr *rhs = ident_tok_to_expr(parent, cur++, allocs);
        lhs = create_bin_op(parent, op, MIDPAR_EXPRTYPE_BIN_SCOPE_RES, lhs, rhs,
                            allocs);
    }

    *out_end = cur;
    return lhs;
}

static struct midpar_Expr *
parse_unary_scope_res(struct midpar_ASTNode *parent, midlex_TokenIter start,
                      midlex_TokenIter *out_end,
                      struct midpar_Allocators *allocs,
                      struct mid_DiagVec *diags)
{
    assert(start->type == MIDLEX_TOKENTYPE_SCOPE_RES);

    midlex_TokenIter ident = start + 1;
    if (ident->type != MIDLEX_TOKENTYPE_IDENTIFIER) {
        midgen_dynpush(diags, middiag_expected_token_err("identifier", start));
        *out_end = ident;
        return create_err_expr_node(parent, start, allocs);
    }

    struct midpar_Expr *child = ident_tok_to_expr(parent, ident, allocs);

    *out_end = ident + 1;
    return create_unary_op(parent, start, MIDPAR_EXPRTYPE_UNARY_SCOPE_RES,
                           child, allocs);
}

// type                 - the type is shallow-copied into the expr.
// lcurly               - can refer to either a left curly brace or a left
//                        parenthesis
static struct midpar_Expr *
parse_functional_cast(struct midpar_ASTNode *parent, struct midpar_Type *type,
                      midlex_TokenIter lcurly, midlex_TokenIter *out_end,
                      struct midsema_Scope *scope,
                      struct midpar_Allocators *allocs,
                      struct mid_DiagVec *diags)
{
    struct midpar_Expr *cast = create_expr_node(parent, lcurly, allocs);
    *cast = (struct midpar_Expr){.type = MIDPAR_EXPRTYPE_FUNCTIONAL_CAST,
                                 .ret = *type,
                                 .uses_list_init =
                                     lcurly->type == MIDLEX_TOKENTYPE_L_CURLY};

    if (lcurly->type == MIDLEX_TOKENTYPE_L_CURLY) {
        parse_init_list_args(MIDPAR_GET_NODE(cast), &cast->info.args, lcurly,
                             out_end, scope, allocs, diags);
    } else {
        parse_expr_list_args(MIDPAR_GET_NODE(cast), &cast->info.args, lcurly,
                             out_end, scope, allocs, diags);
    }

    return cast;
}

static struct midpar_Expr *
parse_type(struct midpar_ASTNode *parent, midlex_TokenIter start,
           midlex_TokenIter *out_end, struct midsema_Scope *scope,
           struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    struct midpar_Type type =
        midpar_parse_type_in_expr(start, out_end, scope, allocs, diags);

    if ((*out_end)->type == MIDLEX_TOKENTYPE_L_PAREN ||
        (*out_end)->type == MIDLEX_TOKENTYPE_L_CURLY) {
        return parse_functional_cast(parent, &type, *out_end, out_end, scope,
                                     allocs, diags);
    } else {
        midgen_dynpush(diags, middiag_create_simple(
                                  MIDDIAG_TYPE_ERROR, start,
                                  "expected '(' or '{' for a functional cast"));
        midpar_type_deinit(&type);
        return create_err_expr_node(parent, start, allocs);
    }
}

static struct midpar_Expr *
parse_init_list(struct midpar_ASTNode *parent, midlex_TokenIter start,
                midlex_TokenIter *out_end, struct midsema_Scope *scope,
                struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    assert(start->type == MIDLEX_TOKENTYPE_L_CURLY);

    struct midpar_Expr *list = create_expr_node(parent, start, allocs);
    *list = (struct midpar_Expr){.type = MIDPAR_EXPRTYPE_INIT_LIST};

    parse_init_list_args(MIDPAR_GET_NODE(list), &list->info.args, start,
                         out_end, scope, allocs, diags);

    return list;
}

static struct midpar_LambdaCapture *
create_lambda_capture_node_ex(struct midpar_ASTNode *parent,
                              const struct midlex_Token *tok,
                              struct midpar_Allocators *allocs, bool err)
{
    struct midpar_ASTNode *node;
    midgen_bumpmalloc(&allocs->ast, &node);

    *node = (struct midpar_ASTNode){.parent = parent,
                                    .start = tok,
                                    .type = MIDPAR_ASTNODETYPE_LAMBDA_CAPTURE,
                                    .err = err};

    return &node->lambda_capture;
}

static struct midpar_LambdaCapture *
create_lambda_capture_node(struct midpar_ASTNode *parent,
                           const struct midlex_Token *tok,
                           struct midpar_Allocators *allocs)
{
    return create_lambda_capture_node_ex(parent, tok, allocs, false);
}

static struct midpar_LambdaCapture *
create_err_lambda_capture_node(struct midpar_ASTNode *parent,
                               const struct midlex_Token *tok,
                               struct midpar_Allocators *allocs)
{
    return create_lambda_capture_node_ex(parent, tok, allocs, true);
}

static struct mid_Diag capture_this_by_ref_err(const struct midlex_Token *tok)
{
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                 "can't capture 'this' by reference");
}

static struct midpar_LambdaCapture *
parse_lambda_capture(struct midpar_ASTNode *parent, midlex_TokenIter start,
                     midlex_TokenIter *out_end,
                     struct midpar_Allocators *allocs,
                     struct mid_DiagVec *diags)
{
    *out_end = start + 1;

    if (start->type == MIDLEX_TOKENTYPE_IDENTIFIER) {
        struct midpar_LambdaCapture *capture =
            create_lambda_capture_node(parent, start, allocs);
        capture->name = start->ident;
        return capture;
    } else if (start->type == MIDLEX_TOKENTYPE_THIS) {
        struct midpar_LambdaCapture *capture =
            create_lambda_capture_node(parent, start, allocs);
        capture->is_this = true;
        return capture;
    } else if (start->type == MIDLEX_TOKENTYPE_BITWISE_AND) {
        midlex_TokenIter ident = start + 1;
        // make sure not to skip the end of the capture list
        if (ident->type != MIDLEX_TOKENTYPE_R_SQBRACKET)
            *out_end = ident + 1;

        if (ident->type == MIDLEX_TOKENTYPE_THIS) {
            midgen_dynpush(diags, capture_this_by_ref_err(ident));
            return create_err_lambda_capture_node(parent, start, allocs);
        }
        if (ident->type != MIDLEX_TOKENTYPE_IDENTIFIER) {
            midgen_dynpush(diags,
                           middiag_expected_token_err("identifier", start));
            return create_err_lambda_capture_node(parent, start, allocs);
        }

        struct midpar_LambdaCapture *capture =
            create_lambda_capture_node(parent, start, allocs);
        capture->name = ident->ident;
        capture->by_ref = true;
        return capture;
    } else {
        midgen_dynpush(diags, middiag_expected_token_err("identifier", start));
        midlex_TokenIter next = start + 1;
        // slightly better error recovery in case the user made a typo and meant
        // to write '&'
        if (next->type != MIDLEX_TOKENTYPE_R_SQBRACKET &&
            next->type != MIDLEX_TOKENTYPE_COMMA) {
            *out_end = start + 2;
        }
        return create_err_lambda_capture_node(parent, start, allocs);
    }
}

static enum midpar_LambdaCaptureDefault
parse_lambda_capture_default(midlex_TokenIter start, midlex_TokenIter *out_end)
{
    enum midpar_LambdaCaptureDefault cap_def;
    if (start->type == MIDLEX_TOKENTYPE_BITWISE_AND) {
        cap_def = MIDPAR_LAMBDA_CAPTURE_DEFAULT_BY_REF;
    } else if (start->type == MIDLEX_TOKENTYPE_ASSIGN) {
        cap_def = MIDPAR_LAMBDA_CAPTURE_DEFAULT_BY_VALUE;
    } else {
        *out_end = start;
        return MIDPAR_LAMBDA_CAPTURE_DEFAULT_NONE;
    }

    midlex_TokenIter next = start + 1;
    if (next->type == MIDLEX_TOKENTYPE_R_SQBRACKET) {
        *out_end = next;
        return cap_def;
    } else if (next->type == MIDLEX_TOKENTYPE_COMMA) {
        *out_end = next + 1;
        return cap_def;
    } else {
        *out_end = start;
        return MIDPAR_LAMBDA_CAPTURE_DEFAULT_NONE;
    }
}

static void parse_lambda_capture_list(struct midpar_ExprLambda *lambda,
                                      midlex_TokenIter l_sqbracket,
                                      midlex_TokenIter *out_r_sqbracket,
                                      struct midpar_Allocators *allocs,
                                      struct mid_DiagVec *diags)
{
    midlex_TokenIter i = l_sqbracket + 1;
    lambda->cap_default = parse_lambda_capture_default(i, &i);

    for (; i->type != MIDLEX_TOKENTYPE_R_SQBRACKET; ++i) {
        struct midpar_LambdaCapture *cap =
            parse_lambda_capture(MIDPAR_GET_NODE(lambda), i, &i, allocs, diags);
        midgen_dynpush(&lambda->captures, cap);

        if (i->type == MIDLEX_TOKENTYPE_R_SQBRACKET) {
            break;
        } else if (i->type == MIDLEX_TOKENTYPE_COMMA) {
            continue;
        } else {
            midgen_dynpush(diags, middiag_expected_token_err("']'", i));
            break;
        }
    }

    if (i->type == MIDLEX_TOKENTYPE_R_SQBRACKET)
        *out_r_sqbracket = i;
    else
        *out_r_sqbracket = i - 1; // if the user accidentally missed the ']'
                                  // it's likely i now points to the next
                                  // token after the capture list.
}

static void
parse_lambda_body(struct midpar_ExprLambda *lambda, midlex_TokenIter l_curly,
                  midlex_TokenIter *out_r_curly, struct midsema_Scope *scope,
                  struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    midlex_TokenIter r_curly = midpar_find_twin_curly(l_curly, nullptr);
    if (!r_curly) {
        midgen_dynpush(diags, middiag_expected_token_err("'}'", r_curly));
        MIDPAR_GET_ERR(lambda) = true;
        *out_r_curly = l_curly;
        return;
    }

    *out_r_curly = r_curly;

    midsema_setup_lambda_def_scope(lambda, scope, allocs);

    for (midlex_TokenIter i = l_curly + 1; i < r_curly;) {
        struct midpar_ASTNode *child = midpar_parse_node(
            i, &i, MIDPAR_GET_NODE(lambda), lambda->body_scope,
            (struct midpar_ParseNodeFlags){}, allocs, diags);

        midgen_dynpush(&lambda->body, child);
    }
}

static void parse_lambda_trailing_ret(struct midpar_ExprLambda *lambda,
                                      midlex_TokenIter start,
                                      midlex_TokenIter *out_end,
                                      struct midsema_Scope *scope,
                                      struct midpar_Allocators *allocs,
                                      struct mid_DiagVec *diags)
{
    if (start->type != MIDLEX_TOKENTYPE_PTR_MEMB_SEL) {
        *out_end = start;
        return;
    }

    midlex_TokenIter type_start = start + 1;
    lambda->explicit_ret_type = true;
    lambda->ret = midpar_parse_type(type_start, out_end, scope, nullptr, true,
                                    allocs, diags);
}

static struct midpar_Expr *
parse_lambda(struct midpar_ASTNode *parent, midlex_TokenIter start,
             midlex_TokenIter *out_end, struct midsema_Scope *scope,
             struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    assert(start->type == MIDLEX_TOKENTYPE_L_SQBRACKET);

    // lambdas have the following syntax (for now):
    //      [<capture>, ...](<param>, ...) { ... }
    // where each capure has the syntax:
    //      identifier,
    //      &identifier,
    //      this,

    struct midpar_Expr *lambda = create_expr_node(parent, start, allocs);
    lambda->type = MIDPAR_EXPRTYPE_LAMBDA;

    struct midpar_ASTNode *lambda_node = MIDPAR_GET_NODE(lambda);
    struct midpar_ExprLambda *info = &lambda->info.lambda;

    midlex_TokenIter r_sqbracket;
    parse_lambda_capture_list(info, start, &r_sqbracket, allocs, diags);
    midsema_typecheck_lambda_captures(info, scope, diags);

    // the parameter scope is created regardless of whether there's a parameter
    // list to make it easier to reference a direct child scope of the lambda
    info->param_scope = midsema_create_scope(scope, lambda_node, allocs,
                                             MIDSEMA_SCOPETYPE_FUNC_PARAMS);

    midlex_TokenIter l_paren = r_sqbracket + 1;
    midlex_TokenIter l_curly;
    if (l_paren->type == MIDLEX_TOKENTYPE_L_PAREN) {
        midlex_TokenIter r_paren;
        info->params = midpar_parse_func_params(l_paren, &r_paren, lambda_node,
                                                info->param_scope, true,
                                                &info->variadic, allocs, diags);
        l_curly = r_paren + 1;
    } else {
        l_curly = l_paren;
    }

    parse_lambda_trailing_ret(info, l_curly, &l_curly, scope, allocs, diags);

    if (l_curly->type != MIDLEX_TOKENTYPE_L_CURLY) {
        midgen_dynpush(diags, middiag_expected_token_err("'{'", l_curly - 1));
        MIDPAR_GET_ERR(lambda) = true;
        *out_end = l_curly;
        return lambda;
    }

    midlex_TokenIter r_curly;
    parse_lambda_body(info, l_curly, &r_curly, scope, allocs, diags);

    *out_end = r_curly + 1;
    return lambda;
}

// out_end          - can not be NULL.
static struct midpar_Expr *
parse_primary(struct midpar_ASTNode *parent, midlex_TokenIter start,
              midlex_TokenIter *out_end, struct midsema_Scope *scope,
              struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    *out_end = start + 1;

    if (midpar_valid_type_start(start, scope)) {
        return parse_type(parent, start, out_end, scope, allocs, diags);
    } else if (start->type == MIDLEX_TOKENTYPE_IDENTIFIER) {
        return parse_identifier(parent, start, out_end, allocs, diags);
    } else if (start->type == MIDLEX_TOKENTYPE_THIS) {
        return this_tok_to_expr(parent, start, allocs);
    } else if (midlex_is_lit(start->type)) {
        return lit_tok_to_expr(parent, start, allocs);
    } else if (start->type == MIDLEX_TOKENTYPE_L_PAREN) {
        return parse_sub_expr(parent, start, out_end, scope, allocs, diags);
    } else if (start->type == MIDLEX_TOKENTYPE_L_CURLY) {
        return parse_init_list(parent, start, out_end, scope, allocs, diags);
    } else if (start->type == MIDLEX_TOKENTYPE_L_SQBRACKET) {
        return parse_lambda(parent, start, out_end, scope, allocs, diags);
    } else if (start->type == MIDLEX_TOKENTYPE_SCOPE_RES) {
        return parse_unary_scope_res(parent, start, out_end, allocs, diags);
    }

    midgen_dynpush(diags, middiag_expected_token_err("expression", start));
    return create_err_expr_node(parent, start, allocs);
}

// memb_sel_kind            - can refer to either ".", "->", ".*" or "->*"
static struct midpar_Expr *
parse_memb_sel(struct midpar_ASTNode *parent, struct midpar_Expr *lhs,
               midlex_TokenIter rhs_start, midlex_TokenIter *out_end,
               enum midpar_ExprType memb_sel_kind,
               struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    midlex_TokenIter op = rhs_start - 1;
    *out_end = rhs_start + 1;

    if (rhs_start->type != MIDLEX_TOKENTYPE_IDENTIFIER) {
        midgen_dynpush(diags, middiag_expected_token_err("identifier", op));
        *out_end = rhs_start;
        return create_err_expr_node(parent, op, allocs);
    }

    struct midpar_Expr *rhs = ident_tok_to_expr(parent, rhs_start, allocs);
    return create_bin_op(parent, op, memb_sel_kind, lhs, rhs, allocs);
}

static enum midpar_ExprType memb_sel_tok_to_expr_type(enum midlex_TokenType tok)
{
    if (tok == MIDLEX_TOKENTYPE_MEMB_SEL)
        return MIDPAR_EXPRTYPE_MEMB_SEL;
    else if (tok == MIDLEX_TOKENTYPE_PTR_MEMB_SEL)
        return MIDPAR_EXPRTYPE_PTR_MEMB_SEL;
    else if (tok == MIDLEX_TOKENTYPE_PTR_TO_MEMB_SEL)
        return MIDPAR_EXPRTYPE_PTR_TO_MEMB_SEL;
    else if (tok == MIDLEX_TOKENTYPE_PTR_TO_PTR_MEMB_SEL)
        return MIDPAR_EXPRTYPE_PTR_TO_PTR_MEMB_SEL;

    MID_CRASH("not a memb sel token");
}

static struct midpar_Expr *
parse_func_call(struct midpar_ASTNode *parent, struct midpar_Expr *lhs,
                midlex_TokenIter lparen, midlex_TokenIter *out_end,
                struct midsema_Scope *scope, struct midpar_Allocators *allocs,
                struct mid_DiagVec *diags)
{
    struct midpar_Expr *call = create_expr_node(parent, lparen, allocs);
    *call = (struct midpar_Expr){.info.call.callee = lhs,
                                 .type = MIDPAR_EXPRTYPE_FUNC_CALL};
    MIDPAR_GET_PARENT(lhs) = MIDPAR_GET_NODE(call);

    parse_expr_list_args(MIDPAR_GET_NODE(call), &call->info.call.args, lparen,
                         out_end, scope, allocs, diags);
    return call;
}

static struct midpar_Expr *
parse_array_subscr(struct midpar_ASTNode *parent, struct midpar_Expr *lhs,
                   midlex_TokenIter l_bracket, midlex_TokenIter *out_end,
                   struct midsema_Scope *scope,
                   struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    struct midpar_Expr *rhs = parse_expr_impl(parent, l_bracket + 1, out_end,
                                              false, scope, allocs, diags);

    if ((*out_end)->type != MIDLEX_TOKENTYPE_R_SQBRACKET) {
        midgen_dynpush(diags, middiag_expected_token_err("']'", l_bracket));
    } else {
        ++*(out_end);
    }

    return create_bin_op(parent, l_bracket, MIDPAR_EXPRTYPE_ARRAY_SUBSCR, lhs,
                         rhs, allocs);
}

static bool is_valid_post_unary(enum midlex_TokenType tok)
{
    return tok == MIDLEX_TOKENTYPE_INC || tok == MIDLEX_TOKENTYPE_DEC ||
           tok == MIDLEX_TOKENTYPE_MEMB_SEL ||
           tok == MIDLEX_TOKENTYPE_PTR_MEMB_SEL ||
           tok == MIDLEX_TOKENTYPE_L_PAREN ||
           tok == MIDLEX_TOKENTYPE_L_SQBRACKET;
}

static struct midpar_Expr *
parse_post_unary(struct midpar_ASTNode *parent, midlex_TokenIter start,
                 midlex_TokenIter *out_end, struct midsema_Scope *scope,
                 struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    struct midpar_Expr *expr =
        parse_primary(parent, start, out_end, scope, allocs, diags);

    while (is_valid_post_unary((*out_end)->type)) {
        enum midlex_TokenType type = (*out_end)->type;

        if (type == MIDLEX_TOKENTYPE_INC)
            expr = create_unary_op(parent, (*out_end)++,
                                   MIDPAR_EXPRTYPE_POSTFIX_INC, expr, allocs);
        else if (type == MIDLEX_TOKENTYPE_DEC)
            expr = create_unary_op(parent, (*out_end)++,
                                   MIDPAR_EXPRTYPE_POSTFIX_DEC, expr, allocs);
        else if (type == MIDLEX_TOKENTYPE_MEMB_SEL ||
                 type == MIDLEX_TOKENTYPE_PTR_MEMB_SEL)
            expr =
                parse_memb_sel(parent, expr, (*out_end) + 1, out_end,
                               memb_sel_tok_to_expr_type(type), allocs, diags);
        else if (type == MIDLEX_TOKENTYPE_L_PAREN)
            expr = parse_func_call(parent, expr, *out_end, out_end, scope,
                                   allocs, diags);
        else if (type == MIDLEX_TOKENTYPE_L_SQBRACKET)
            expr = parse_array_subscr(parent, expr, *out_end, out_end, scope,
                                      allocs, diags);
        else
            MID_CRASH("invalid postfix unary token type");
    }

    return expr;
}

static struct midpar_Expr *
parse_pre_unary(struct midpar_ASTNode *parent, midlex_TokenIter start,
                midlex_TokenIter *out_end, struct midsema_Scope *scope,
                struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    enum midpar_ExprType op_type = MIDPAR_EXPRTYPE_INVALID;

    if (start->type == MIDLEX_TOKENTYPE_INC)
        op_type = MIDPAR_EXPRTYPE_PREFIX_INC;
    else if (start->type == MIDLEX_TOKENTYPE_DEC)
        op_type = MIDPAR_EXPRTYPE_PREFIX_DEC;
    else if (start->type == MIDLEX_TOKENTYPE_ADD)
        op_type = MIDPAR_EXPRTYPE_UNARY_PLUS;
    else if (start->type == MIDLEX_TOKENTYPE_SUB)
        op_type = MIDPAR_EXPRTYPE_UNARY_MINUS;
    else if (start->type == MIDLEX_TOKENTYPE_LOGICAL_NOT)
        op_type = MIDPAR_EXPRTYPE_LOGICAL_NOT;
    else if (start->type == MIDLEX_TOKENTYPE_BITWISE_NOT)
        op_type = MIDPAR_EXPRTYPE_BITWISE_NOT;
    else if (start->type == MIDLEX_TOKENTYPE_MUL)
        op_type = MIDPAR_EXPRTYPE_DEREF;
    else if (start->type == MIDLEX_TOKENTYPE_BITWISE_AND)
        op_type = MIDPAR_EXPRTYPE_REF;
    else if (start->type == MIDLEX_TOKENTYPE_SIZEOF)
        op_type = MIDPAR_EXPRTYPE_SIZEOF;
    else if (start->type == MIDLEX_TOKENTYPE_NEW)
        op_type = MIDPAR_EXPRTYPE_NEW;
    else if (start->type == MIDLEX_TOKENTYPE_DELETE)
        op_type = MIDPAR_EXPRTYPE_DELETE;

    struct midpar_Expr *child =
        op_type == MIDPAR_EXPRTYPE_INVALID
            ? parse_post_unary(parent, start, out_end, scope, allocs, diags)
            : parse_pre_unary(parent, start + 1, out_end, scope, allocs, diags);

    if (op_type == MIDPAR_EXPRTYPE_INVALID)
        return child;
    else
        return create_unary_op(parent, start, op_type, child, allocs);
}

typedef struct midpar_Expr *(*BinOpLayer)(struct midpar_ASTNode *parent,
                                          midlex_TokenIter start,
                                          midlex_TokenIter *out_end,
                                          struct midsema_Scope *,
                                          struct midpar_Allocators *,
                                          struct mid_DiagVec *);

static bool is_tok_type_in_arr(enum midlex_TokenType type,
                               const enum midlex_TokenType *arr, mid_isize len)
{
    for (mid_isize i = 0; i < len; ++i) {
        if (type == arr[i])
            return true;
    }

    return false;
}

static enum midpar_ExprType
translate_tok_type(enum midlex_TokenType type,
                   const enum midlex_TokenType *toks,
                   const enum midpar_ExprType *translations, mid_isize n)
{
    for (mid_isize i = 0; i < n; ++i) {
        if (type == toks[i])
            return translations[i];
    }

    MID_CRASH("cant translate token type");
}

// for grammar layers consisting of binary operators with left to right
// associativity
static struct midpar_Expr *
parse_lr_bin_op_layer(struct midpar_ASTNode *parent, midlex_TokenIter start,
                      midlex_TokenIter *out_end, BinOpLayer next,
                      const enum midlex_TokenType *valid_toks,
                      const enum midpar_ExprType *translations, int n_valids,
                      struct midsema_Scope *scope,
                      struct midpar_Allocators *allocs,
                      struct mid_DiagVec *diags)
{
    midlex_TokenIter cur = start;
    struct midpar_Expr *lhs = next(parent, cur, &cur, scope, allocs, diags);

    while (is_tok_type_in_arr(cur->type, valid_toks, n_valids)) {
        midlex_TokenIter op = cur++;
        struct midpar_Expr *rhs = next(parent, cur, &cur, scope, allocs, diags);

        enum midpar_ExprType type =
            translate_tok_type(op->type, valid_toks, translations, n_valids);
        lhs = create_bin_op(parent, op, type, lhs, rhs, allocs);
    }

    *out_end = cur;
    return lhs;
}

static struct midpar_Expr *
parse_factor(struct midpar_ASTNode *parent, midlex_TokenIter start,
             midlex_TokenIter *out_end, struct midsema_Scope *scope,
             struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    enum midlex_TokenType valid_toks[] = {
        MIDLEX_TOKENTYPE_MUL, MIDLEX_TOKENTYPE_DIV, MIDLEX_TOKENTYPE_MOD};
    enum midpar_ExprType translations[] = {
        MIDPAR_EXPRTYPE_MUL, MIDPAR_EXPRTYPE_DIV, MIDPAR_EXPRTYPE_MOD};

    return parse_lr_bin_op_layer(parent, start, out_end, parse_pre_unary,
                                 valid_toks, translations,
                                 MID_ARRLEN(valid_toks), scope, allocs, diags);
}

static struct midpar_Expr *
parse_term(struct midpar_ASTNode *parent, midlex_TokenIter start,
           midlex_TokenIter *out_end, struct midsema_Scope *scope,
           struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    enum midlex_TokenType valid_toks[] = {MIDLEX_TOKENTYPE_ADD,
                                          MIDLEX_TOKENTYPE_SUB};
    enum midpar_ExprType translations[] = {MIDPAR_EXPRTYPE_ADD,
                                           MIDPAR_EXPRTYPE_SUB};

    return parse_lr_bin_op_layer(parent, start, out_end, parse_factor,
                                 valid_toks, translations,
                                 MID_ARRLEN(valid_toks), scope, allocs, diags);
}

static struct midpar_Expr *
parse_shift(struct midpar_ASTNode *parent, midlex_TokenIter start,
            midlex_TokenIter *out_end, struct midsema_Scope *scope,
            struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    enum midlex_TokenType valid_toks[] = {MIDLEX_TOKENTYPE_LEFT_SHIFT,
                                          MIDLEX_TOKENTYPE_RIGHT_SHIFT};
    enum midpar_ExprType translations[] = {MIDPAR_EXPRTYPE_LEFT_SHIFT,
                                           MIDPAR_EXPRTYPE_RIGHT_SHIFT};

    return parse_lr_bin_op_layer(parent, start, out_end, parse_term, valid_toks,
                                 translations, MID_ARRLEN(valid_toks), scope,
                                 allocs, diags);
}

static struct midpar_Expr *
parse_comparison(struct midpar_ASTNode *parent, midlex_TokenIter start,
                 midlex_TokenIter *out_end, struct midsema_Scope *scope,
                 struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    enum midlex_TokenType valid_toks[] = {
        MIDLEX_TOKENTYPE_LT, MIDLEX_TOKENTYPE_LTEQ, MIDLEX_TOKENTYPE_GT,
        MIDLEX_TOKENTYPE_GTEQ};
    enum midpar_ExprType translations[] = {
        MIDPAR_EXPRTYPE_LT, MIDPAR_EXPRTYPE_LTEQ, MIDPAR_EXPRTYPE_GT,
        MIDPAR_EXPRTYPE_GTEQ};

    return parse_lr_bin_op_layer(parent, start, out_end, parse_shift,
                                 valid_toks, translations,
                                 MID_ARRLEN(valid_toks), scope, allocs, diags);
}

static struct midpar_Expr *
parse_equality(struct midpar_ASTNode *parent, midlex_TokenIter start,
               midlex_TokenIter *out_end, struct midsema_Scope *scope,
               struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    enum midlex_TokenType valid_toks[] = {MIDLEX_TOKENTYPE_EQ,
                                          MIDLEX_TOKENTYPE_NEQ};
    enum midpar_ExprType translations[] = {MIDPAR_EXPRTYPE_EQ,
                                           MIDPAR_EXPRTYPE_NEQ};

    return parse_lr_bin_op_layer(parent, start, out_end, parse_comparison,
                                 valid_toks, translations,
                                 MID_ARRLEN(valid_toks), scope, allocs, diags);
}

static struct midpar_Expr *
parse_bitwise_and(struct midpar_ASTNode *parent, midlex_TokenIter start,
                  midlex_TokenIter *out_end, struct midsema_Scope *scope,
                  struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    enum midlex_TokenType valid_toks[] = {MIDLEX_TOKENTYPE_BITWISE_AND};
    enum midpar_ExprType translations[] = {MIDPAR_EXPRTYPE_BITWISE_AND};

    return parse_lr_bin_op_layer(parent, start, out_end, parse_equality,
                                 valid_toks, translations,
                                 MID_ARRLEN(valid_toks), scope, allocs, diags);
}

static struct midpar_Expr *
parse_bitwise_xor(struct midpar_ASTNode *parent, midlex_TokenIter start,
                  midlex_TokenIter *out_end, struct midsema_Scope *scope,
                  struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    enum midlex_TokenType valid_toks[] = {MIDLEX_TOKENTYPE_BITWISE_XOR};
    enum midpar_ExprType translations[] = {MIDPAR_EXPRTYPE_BITWISE_XOR};

    return parse_lr_bin_op_layer(parent, start, out_end, parse_bitwise_and,
                                 valid_toks, translations,
                                 MID_ARRLEN(valid_toks), scope, allocs, diags);
}

static struct midpar_Expr *
parse_bitwise_or(struct midpar_ASTNode *parent, midlex_TokenIter start,
                 midlex_TokenIter *out_end, struct midsema_Scope *scope,
                 struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    enum midlex_TokenType valid_toks[] = {MIDLEX_TOKENTYPE_BITWISE_OR};
    enum midpar_ExprType translations[] = {MIDPAR_EXPRTYPE_BITWISE_OR};

    return parse_lr_bin_op_layer(parent, start, out_end, parse_bitwise_xor,
                                 valid_toks, translations,
                                 MID_ARRLEN(valid_toks), scope, allocs, diags);
}

static struct midpar_Expr *
parse_logical_and(struct midpar_ASTNode *parent, midlex_TokenIter start,
                  midlex_TokenIter *out_end, struct midsema_Scope *scope,
                  struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    enum midlex_TokenType valid_toks[] = {MIDLEX_TOKENTYPE_LOGICAL_AND};
    enum midpar_ExprType translations[] = {MIDPAR_EXPRTYPE_LOGICAL_AND};

    return parse_lr_bin_op_layer(parent, start, out_end, parse_bitwise_or,
                                 valid_toks, translations,
                                 MID_ARRLEN(valid_toks), scope, allocs, diags);
}

static struct midpar_Expr *
parse_logical_or(struct midpar_ASTNode *parent, midlex_TokenIter start,
                 midlex_TokenIter *out_end, struct midsema_Scope *scope,
                 struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    enum midlex_TokenType valid_toks[] = {MIDLEX_TOKENTYPE_LOGICAL_OR};
    enum midpar_ExprType translations[] = {MIDPAR_EXPRTYPE_LOGICAL_OR};

    return parse_lr_bin_op_layer(parent, start, out_end, parse_logical_and,
                                 valid_toks, translations,
                                 MID_ARRLEN(valid_toks), scope, allocs, diags);
}

static struct midpar_Expr *
parse_assignment(struct midpar_ASTNode *parent, midlex_TokenIter start,
                 midlex_TokenIter *out_end, struct midsema_Scope *scope,
                 struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    enum midlex_TokenType valid_toks[] = {
        MIDLEX_TOKENTYPE_ASSIGN,
        MIDLEX_TOKENTYPE_ADD_ASSIGN,
        MIDLEX_TOKENTYPE_SUB_ASSIGN,
        MIDLEX_TOKENTYPE_MUL_ASSIGN,
        MIDLEX_TOKENTYPE_DIV_ASSIGN,
        MIDLEX_TOKENTYPE_MOD_ASSIGN,
        MIDLEX_TOKENTYPE_LEFT_SHIFT_ASSIGN,
        MIDLEX_TOKENTYPE_RIGHT_SHIFT_ASSIGN,
        MIDLEX_TOKENTYPE_AND_ASSIGN,
        MIDLEX_TOKENTYPE_XOR_ASSIGN,
        MIDLEX_TOKENTYPE_OR_ASSIGN,
        MIDLEX_TOKENTYPE_CONDITIONAL,
    };

    enum midpar_ExprType translations[] = {
        MIDPAR_EXPRTYPE_ASSIGN,
        MIDPAR_EXPRTYPE_ADD_ASSIGN,
        MIDPAR_EXPRTYPE_SUB_ASSIGN,
        MIDPAR_EXPRTYPE_MUL_ASSIGN,
        MIDPAR_EXPRTYPE_DIV_ASSIGN,
        MIDPAR_EXPRTYPE_MOD_ASSIGN,
        MIDPAR_EXPRTYPE_LEFT_SHIFT_ASSIGN,
        MIDPAR_EXPRTYPE_RIGHT_SHIFT_ASSIGN,
        MIDPAR_EXPRTYPE_AND_ASSIGN,
        MIDPAR_EXPRTYPE_XOR_ASSIGN,
        MIDPAR_EXPRTYPE_OR_ASSIGN,
        MIDPAR_EXPRTYPE_CONDITIONAL,
    };

    mid_isize n_valids = MID_ARRLEN(valid_toks);

    midlex_TokenIter cur = start;
    struct midpar_Expr *lhs =
        parse_logical_or(parent, cur, &cur, scope, allocs, diags);

    if (is_tok_type_in_arr(cur->type, valid_toks, n_valids)) {
        midlex_TokenIter op = cur++;

        struct midpar_Expr *rhs =
            parse_assignment(parent, cur, &cur, scope, allocs, diags);

        enum midpar_ExprType type =
            translate_tok_type(op->type, valid_toks, translations, n_valids);

        if (type == MIDPAR_EXPRTYPE_CONDITIONAL) {
            struct midpar_Expr *e3;
            if (cur->type != MIDLEX_TOKENTYPE_COLON) {
                e3 = create_err_expr_node(parent, cur, allocs);
                midgen_dynpush(diags, middiag_expected_token_err("':'", cur));
            } else {
                e3 = parse_assignment(parent, cur + 1, &cur, scope, allocs,
                                      diags);
            }
            lhs = create_tri_op(parent, op, type, lhs, rhs, e3, allocs);
        } else {
            lhs = create_bin_op(parent, op, type, lhs, rhs, allocs);
        }
    }

    *out_end = cur;
    return lhs;
}

static struct midpar_Expr *
parse_comma(struct midpar_ASTNode *parent, midlex_TokenIter start,
            midlex_TokenIter *out_end, struct midsema_Scope *scope,
            struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    enum midlex_TokenType valid_toks[] = {MIDLEX_TOKENTYPE_COMMA};
    enum midpar_ExprType translations[] = {MIDPAR_EXPRTYPE_COMMA};

    return parse_lr_bin_op_layer(parent, start, out_end, parse_assignment,
                                 valid_toks, translations,
                                 MID_ARRLEN(valid_toks), scope, allocs, diags);
}

// doesnt do any type checking
// out_end              - can be NULL
static struct midpar_Expr *
parse_expr_impl(struct midpar_ASTNode *parent, midlex_TokenIter start,
                midlex_TokenIter *out_end, bool skip_comma_layer,
                struct midsema_Scope *scope, struct midpar_Allocators *allocs,
                struct mid_DiagVec *diags)
{
    midlex_TokenIter extra_out_end;
    if (!out_end)
        out_end = &extra_out_end;
    else
        *out_end = start + 1; // defaults to ending right after start in case
                              // of some kinda error

    if (skip_comma_layer)
        return parse_assignment(parent, start, out_end, scope, allocs, diags);
    else
        return parse_comma(parent, start, out_end, scope, allocs, diags);
}

struct midpar_Expr *midpar_parse_assign_expr(struct midpar_ASTNode *parent,
                                             midlex_TokenIter start,
                                             midlex_TokenIter *out_end,
                                             struct midsema_Scope *scope,
                                             struct midpar_Allocators *allocs,
                                             struct mid_DiagVec *diags)
{
    struct midpar_Expr *ret =
        parse_expr_impl(parent, start, out_end, true, scope, allocs, diags);
    midsema_typecheck_expr(ret, scope, allocs, diags);
    return ret;
}

struct midpar_Expr *midpar_parse_full_expr(struct midpar_ASTNode *parent,
                                           midlex_TokenIter start,
                                           midlex_TokenIter *out_end,
                                           struct midsema_Scope *scope,
                                           struct midpar_Allocators *allocs,
                                           struct mid_DiagVec *diags)
{
    struct midpar_Expr *ret =
        parse_expr_impl(parent, start, out_end, false, scope, allocs, diags);
    midsema_typecheck_expr(ret, scope, allocs, diags);
    return ret;
}

midlex_TokenIter midpar_skip_expr(midlex_TokenIter start,
                                  const enum midlex_TokenType *end_types,
                                  mid_isize n_end_types,
                                  struct mid_DiagVec *diags)
{
    midlex_TokenIter i;
    for (i = start; !is_end_type(i->type, end_types, n_end_types); ++i) {
        if (i->type == MIDLEX_TOKENTYPE_L_PAREN) {
            auto rparen = midpar_find_twin_paren(i, nullptr);
            if (rparen == nullptr && diags)
                midgen_dynpush(diags, middiag_expected_token_err("')'", i));
            i = rparen == nullptr ? i : rparen;
        } else if (i->type == MIDLEX_TOKENTYPE_L_CURLY) {
            auto rcurly = midpar_find_twin_curly(i, nullptr);
            if (rcurly == nullptr && diags)
                midgen_dynpush(diags, middiag_expected_token_err("'}'", i));
            i = rcurly == nullptr ? i : rcurly;
        } else if (i->type == MIDLEX_TOKENTYPE_L_SQBRACKET) {
            auto rsqbracket = midpar_find_twin_sqbracket(i, nullptr);
            if (rsqbracket == nullptr && diags)
                midgen_dynpush(diags, middiag_expected_token_err("']'", i));
            i = rsqbracket == nullptr ? i : rsqbracket;
        } else if (i->type == MIDLEX_TOKENTYPE_LT) {
            auto rangle = midpar_find_twin_angle(i, nullptr);
            if (rangle == nullptr && diags)
                midgen_dynpush(diags, middiag_expected_token_err("'>'", i));
            i = rangle == nullptr ? i : rangle;
        }
    }

    return i;
}

static void deinit_lambda(struct midpar_ExprLambda *lambda)
{
    midgen_dyndeinit(&lambda->body);
    midgen_dyndeinit(&lambda->params);
    midgen_dyndeinit(&lambda->ret_stmts);
    midgen_dyndeinit(&lambda->captures);
    midgen_dyndeinit(&lambda->implicit_caps);
    midpar_type_deinit(&lambda->this_type);
    midpar_type_deinit(&lambda->ret);
}

void midpar_expr_deinit(struct midpar_Expr *expr)
{
    if (expr->type == MIDPAR_EXPRTYPE_FUNC_CALL)
        midgen_dyndeinit(&expr->info.call.args);
    else if (expr->type == MIDPAR_EXPRTYPE_LAMBDA)
        deinit_lambda(&expr->info.lambda);
    else if (midsema_expr_uses_args(expr->type))
        midgen_dyndeinit(&expr->info.args);

    midlit_value_deinit(&expr->info.val);
    midpar_type_deinit(&expr->ret);
}

static struct midpar_Expr *alloc_expr_node(struct midpar_Allocators *allocs)
{
    struct midpar_ASTNode *node;
    midgen_bumpmalloc(&allocs->ast, &node);
    return &node->expr;
}

struct midpar_ExprPVec midpar_copy_expr_vec(struct midpar_ASTNode *dest_parent,
                                            const struct midpar_ExprPVec *src,
                                            struct midsema_Scope *dest_scope,
                                            struct midpar_Allocators *allocs,
                                            struct mid_DiagVec *diags)
{
    struct midpar_ExprPVec dest = {};
    midgen_dynreserve(&dest, src->len);

    for (mid_isize i = 0; i < src->len; ++i) {
        struct midpar_Expr *expr =
            create_expr_node(dest_parent, nullptr, allocs);
        midpar_copy_node(MIDPAR_GET_NODE(expr), MIDPAR_GET_NODE(src->arr[i]),
                         dest_parent, dest_scope, allocs, diags);

        midgen_dynpush(&dest, expr);
    }

    return dest;
}

static void copy_lambda_captures(struct midpar_ExprLambda *dest,
                                 const struct midpar_ExprLambda *src,
                                 struct midsema_Scope *dest_scope,
                                 struct midpar_Allocators *allocs,
                                 struct mid_DiagVec *diags)
{
    struct midpar_ASTNodePVec src_param_nodes = {
        .arr = (struct midpar_ASTNode **)src->captures.arr,
        .len = src->captures.len,
        .cap = src->captures.cap,
    };

    struct midpar_ASTNodePVec param_nodes = midpar_copy_nodepvec(
        &src_param_nodes, MIDPAR_GET_NODE(dest), dest_scope, allocs, diags);

    dest->captures = (struct midpar_LambdaCapturePVec){
        .arr = (struct midpar_LambdaCapture **)param_nodes.arr,
        .len = src->captures.len,
        .cap = src->captures.cap,
    };
}

static void copy_lambda(struct midpar_ExprLambda *dest,
                        const struct midpar_ExprLambda *src,
                        struct midsema_Scope *dest_scope,
                        struct midpar_Allocators *allocs,
                        struct mid_DiagVec *diags)
{
    *dest = *src;

    dest->captures = (struct midpar_LambdaCapturePVec){};
    dest->implicit_caps = (struct midsema_IdentPtrVec){};
    dest->ret_stmts = (struct midpar_ReturnPVec){};

    dest->param_scope =
        midsema_create_scope(dest_scope, MIDPAR_GET_NODE(dest), allocs,
                             MIDSEMA_SCOPETYPE_FUNC_PARAMS);
    dest->body_scope =
        midsema_create_scope(dest_scope, MIDPAR_GET_NODE(dest), allocs,
                             MIDSEMA_SCOPETYPE_FUNC_PARAMS);
    midgen_dynpush(&dest_scope->childs, dest->param_scope);
    midgen_dynpush(&dest_scope->childs, dest->body_scope);

    dest->ret = midpar_copy_type(&src->ret);
    dest->this_type = midpar_copy_type(&src->this_type);

    copy_lambda_captures(dest, src, dest_scope, allocs, diags);

    struct midpar_ASTNodePVec param_nodes = midpar_copy_nodepvec(
        (struct midpar_ASTNodePVec *)&src->params, MIDPAR_GET_PARENT(dest),
        dest->param_scope, allocs, diags);
    dest->params = (struct midpar_VarDeclPVec){
        .arr = (struct midpar_VarDecl **)param_nodes.arr,
        .len = param_nodes.len,
        .cap = param_nodes.cap};

    dest->body = midpar_copy_nodepvec(&src->body, MIDPAR_GET_NODE(dest),
                                      dest->body_scope, allocs, diags);
}

void midpar_copy_expr(struct midpar_Expr *dest, const struct midpar_Expr *src,
                      struct midsema_Scope *dest_scope,
                      struct midpar_Allocators *allocs,
                      struct mid_DiagVec *diags)
{
    *dest = *src;
    MIDPAR_GET_START(dest) = MIDPAR_GET_START(src);
    dest->ret = midpar_copy_type(&src->ret);

    struct midpar_ASTNode *dest_node = MIDPAR_GET_NODE(dest);

    if (midsema_is_unaryop(src->type)) {
        dest->info.child = alloc_expr_node(allocs);
        midpar_copy_node(MIDPAR_GET_NODE(dest->info.child),
                         MIDPAR_GET_NODE(src->info.child), dest_node,
                         dest_scope, allocs, diags);
    } else if (midsema_is_binop(src->type)) {
        dest->info.bin.lhs = alloc_expr_node(allocs);
        dest->info.bin.rhs = alloc_expr_node(allocs);
        midpar_copy_node(MIDPAR_GET_NODE(dest->info.bin.lhs),
                         MIDPAR_GET_NODE(src->info.bin.lhs), dest_node,
                         dest_scope, allocs, diags);
        midpar_copy_node(MIDPAR_GET_NODE(dest->info.bin.rhs),
                         MIDPAR_GET_NODE(src->info.bin.rhs), dest_node,
                         dest_scope, allocs, diags);
    } else if (midsema_is_ternaryop(src->type)) {
        for (int i = 0; i < MID_SARRLEN(src->info.tri.args); ++i) {
            dest->info.tri.args[i] = alloc_expr_node(allocs);
            midpar_copy_node(MIDPAR_GET_NODE(dest->info.tri.args[i]),
                             MIDPAR_GET_NODE(src->info.tri.args[i]), dest_node,
                             dest_scope, allocs, diags);
        }
    } else if (midsema_expr_uses_args(src->type)) {
        dest->info.args = midpar_copy_expr_vec(dest_node, &src->info.args,
                                               dest_scope, allocs, diags);
    } else if (src->type == MIDPAR_EXPRTYPE_FUNC_CALL) {
        dest->info.call.callee = alloc_expr_node(allocs);
        midpar_copy_node(MIDPAR_GET_NODE(dest->info.call.callee),
                         MIDPAR_GET_NODE(src->info.call.callee), dest_node,
                         dest_scope, allocs, diags);
        dest->info.call.args = midpar_copy_expr_vec(
            dest_node, &src->info.call.args, dest_scope, allocs, diags);
    } else if (src->type == MIDPAR_EXPRTYPE_LAMBDA) {
        copy_lambda(&dest->info.lambda, &src->info.lambda, dest_scope, allocs,
                    diags);
    } else if (midsema_expr_uses_val(src->type)) {
        dest->info.val = midlit_copy_value(&src->info.val);
    }

    midsema_typecheck_expr(dest, dest_scope, allocs, diags);
}

void midpar_copy_lambda_capture(struct midpar_LambdaCapture *dest,
                                const struct midpar_LambdaCapture *src)
{
    *dest = *src;
    dest->ident = (struct midsema_IdentPtr){};
}

void midpar_copy_expr_stmt(struct midpar_ExprStmt *dest,
                           const struct midpar_ExprStmt *src,
                           struct midsema_Scope *dest_scope,
                           struct midpar_Allocators *allocs,
                           struct mid_DiagVec *diags)
{
    *dest = *src;

    if (src->expr_tree) {
        dest->expr_tree = alloc_expr_node(allocs);
        midpar_copy_expr(dest->expr_tree, src->expr_tree, dest_scope, allocs,
                         diags);
    }
}

void midpar_parse_expr_stmt(struct midpar_ExprStmt *self,
                            midlex_TokenIter start, midlex_TokenIter *out_end,
                            struct midsema_Scope *scope,
                            struct midpar_Allocators *allocs,
                            struct mid_DiagVec *diags)
{
    *self = (struct midpar_ExprStmt){};

    if (start->type != MIDLEX_TOKENTYPE_SEMICOLON) {
        self->expr_tree = midpar_parse_full_expr(MIDPAR_GET_NODE(self), start,
                                                 out_end, scope, allocs, diags);
    } else if (out_end) {
        *out_end = start;
    }
}

const char *midpar_expr_value_type_to_str(enum midpar_ExprValueType val_cat)
{
    switch (val_cat) {
    case MIDPAR_EXPRVALUE_PRVALUE:
        return "PRVALUE";

    case MIDPAR_EXPRVALUE_LVALUE:
        return "LVALUE";

    case MIDPAR_EXPRVALUE_XVALUE:
        return "XVALUE";
    }
}

const char *
midpar_lambda_capture_default_to_str(enum midpar_LambdaCaptureDefault type)
{
    switch (type) {
    case MIDPAR_LAMBDA_CAPTURE_DEFAULT_NONE:
        return "NONE";

    case MIDPAR_LAMBDA_CAPTURE_DEFAULT_BY_VALUE:
        return "BY_VALUE";

    case MIDPAR_LAMBDA_CAPTURE_DEFAULT_BY_REF:
        return "BY_REFERENCE";
    }
}
