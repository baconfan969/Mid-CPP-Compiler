#include "parser/func_decl.h"
#include "ast/allocator.h"
#include "ast/ast.h"
#include "ast/ast_vec.h"
#include "ast/expr_kind.h"
#include "ast/type.h"
#include "diag.h"
#include "generics/bumpalloc.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "parser/ast.h"
#include "parser/expr.h"
#include "parser/find_twin.h"
#include "parser/scope.h"
#include "parser/type.h"
#include "parser/var_decl.h"
#include "sema/func.h"
#include "sema/ident.h"
#include "sema/scope.h"
#include "sema/type.h"
#include "sema/typecheck.h"
#include <string.h>

// accounts for functions taking a singular void parameter
// example: int f(void)
static void account_for_void_param(struct midast_VarDeclPVec *params)
{
    if (params->len == 1 && midsema_type_is_void(&params->arr[0]->type)) {
        midgen_dyndeinit(params);
    }
}

struct midast_VarDeclPVec
midpar_parse_func_params(midlex_TokenIter lparen, midlex_TokenIter *out_rparen,
                         struct midast_Node *parent, bool skip_init,
                         struct midsema_Scope *scope, bool *out_variadic,
                         struct midast_Allocators *allocs,
                         struct mid_DiagVec *diags)
{
    struct midast_VarDeclPVec params = {};

    midlex_TokenIter rparen = midpar_find_twin_paren(lparen, nullptr);
    if (out_rparen)
        *out_rparen = !rparen ? lparen : rparen;

    if (!rparen) {
        midgen_dynpush(diags, middiag_expected_token_err("')'", lparen));
        return params;
    }

    if (out_variadic)
        *out_variadic = false;

    for (midlex_TokenIter i = lparen + 1; i < rparen; ++i) {
        if (i->type == MIDLEX_TOKENTYPE_ELLIPSIS) {
            if (out_variadic)
                *out_variadic = true;
            if (i + 1 < rparen)
                midgen_dynpush(diags,
                               middiag_expected_token_err("')'", lparen));
            break;
        } else {
            struct midast_Node *child;
            midgen_bumpmalloc(&allocs->ast, &child);
            *child = (struct midast_Node){
                .parent = parent, .start = i, .kind = MIDAST_NODE_VAR_DECL};
            midpar_parse_param_decl(&child->var_decl, i, &i, skip_init, scope,
                                    allocs, diags);

            midgen_dynpush(&params, &child->var_decl);
        }
    }

    account_for_void_param(&params);

    return params;
}

static void set_quals_flag(const struct midlex_Token *tok,
                           struct midast_FuncQuals *quals,
                           struct mid_DiagVec *diags)
{
    switch (tok->type) {
    case MIDLEX_TOKENTYPE_CONST:
        quals->is_const = true;
        break;

    case MIDLEX_TOKENTYPE_CONSTEXPR:
        quals->is_constexpr = true;
        break;

    case MIDLEX_TOKENTYPE_VOLATILE:
        quals->is_volatile = true;
        break;

    case MIDLEX_TOKENTYPE_BITWISE_AND:
        quals->lv_ref = true;
        break;

    case MIDLEX_TOKENTYPE_LOGICAL_AND:
        quals->rv_ref = true;
        break;

    case MIDLEX_TOKENTYPE_NOEXCEPT:
        quals->is_noexcept = true;
        break;

    case MIDLEX_TOKENTYPE_FINAL:
        quals->is_final = true;
        break;

    case MIDLEX_TOKENTYPE_OVERRIDE:
        quals->is_override = true;
        break;

    case MIDLEX_TOKENTYPE_EXPLICIT:
        quals->is_explicit = true;

    default:
        midgen_dynpush(diags, middiag_expected_token_err("qualifier", tok));
        break;
    }
}

static midlex_TokenIter skip_ctor_init_exprs(midlex_TokenIter lparen)
{
    bool uses_curlies = lparen->type == MIDLEX_TOKENTYPE_L_CURLY;

    midlex_TokenIter rparen = uses_curlies
                                  ? midpar_find_twin_curly(lparen, nullptr)
                                  : midpar_find_twin_paren(lparen, nullptr);

    if (!rparen)
        return lparen + 1;
    else
        return rparen + 1;
}

// if init is NULL then the initializer is skipped
static midlex_TokenIter
parse_ctor_init_exprs(struct midast_CtorMemberInit *init,
                      struct midsema_Scope *scope, midlex_TokenIter lparen,
                      struct midast_Allocators *allocs,
                      struct mid_DiagVec *diags)
{
    enum midlex_TokenType end_type = init->uses_curlies
                                         ? MIDLEX_TOKENTYPE_R_CURLY
                                         : MIDLEX_TOKENTYPE_R_PAREN;

    midlex_TokenIter i;
    for (i = lparen + 1; i->type != end_type; ++i) {
        midgen_dynpush(&init->args,
                       midpar_parse_assign_expr(MIDAST_GET_NODE(init), i, &i,
                                                scope, allocs, diags));

        if (i->type == MIDLEX_TOKENTYPE_COMMA)
            continue;
        else if (i->type != end_type)
            midgen_dynpush(diags,
                           middiag_expected_token_err(
                               init->uses_curlies ? "'}'" : "')'", i - 1));
        break;
    }

    if (i->type == end_type)
        return i + 1;
    else
        return i;
}

// if self is NULL the initializer is skipped
static midlex_TokenIter parse_ctor_init(struct midast_FuncDecl *self,
                                        midlex_TokenIter start,
                                        struct midast_Allocators *allocs,
                                        struct mid_DiagVec *diags)
{
    // a ctor initializer goes like: a(<assign-expr>, <assign-expr>, ...)

    assert(start->type == MIDLEX_TOKENTYPE_IDENTIFIER);

    bool uses_curlies = false;
    midlex_TokenIter lparen = start + 1;
    if (lparen->type == MIDLEX_TOKENTYPE_L_CURLY) {
        uses_curlies = true;
    } else if (lparen->type != MIDLEX_TOKENTYPE_L_PAREN) {
        midgen_dynpush(diags, middiag_expected_token_err("(", start));
        return lparen;
    }

    midlex_TokenIter end;
    if (self) {
        struct midsema_Scope *scope =
            midsema_deref_identptr(&self->ident)->func_info.def_scope;

        struct midast_Node *node;
        midgen_bumpcalloc(&allocs->ast, &node);
        node->parent = MIDAST_GET_NODE(self);
        node->start = start;
        node->kind = MIDAST_NODE_CTOR_MEMB_INIT;

        struct midast_CtorMemberInit *init = &node->memb_init;
        init->name = start->ident;
        init->uses_curlies = uses_curlies;
        end = parse_ctor_init_exprs(init, scope, lparen, allocs, diags);

        midgen_dynpush(&self->memb_inits, init);
    } else {
        end = skip_ctor_init_exprs(lparen);
    }

    return end;
}

// if self is NULL the initializer list is simply skipped
static midlex_TokenIter parse_ctor_init_list(struct midast_FuncDecl *self,
                                             midlex_TokenIter start,
                                             struct midast_Allocators *allocs,
                                             struct mid_DiagVec *diags)
{
    // initializer lists go like: Class(...) : a(1, 2, 3), b(1, 2, 3), ... {}
    //                                       ^
    //                                     start

    assert(start->type == MIDLEX_TOKENTYPE_COLON);

    midlex_TokenIter i;
    for (i = start + 1;; ++i) {
        i = parse_ctor_init(self, i, allocs, diags);

        if (i->type == MIDLEX_TOKENTYPE_COMMA)
            continue;
        else if (i->type != MIDLEX_TOKENTYPE_L_CURLY &&
                 i->type != MIDLEX_TOKENTYPE_SEMICOLON &&
                 i->type != MIDLEX_TOKENTYPE_ASSIGN && diags)
            midgen_dynpush(diags, middiag_expected_token_err("{", i - 1));
        break;
    }

    return i;
}

static midlex_TokenIter parse_func_quals(midlex_TokenIter start,
                                         struct midast_FuncQuals *quals,
                                         struct mid_DiagVec *diags)
{
    midlex_TokenIter i;
    for (i = start;
         midlex_is_funcqual(i->type) || i->type == MIDLEX_TOKENTYPE_CONSTEXPR;
         ++i) {
        set_quals_flag(i, quals, diags);
    }

    return i;
}

static bool is_trailing_func_qual(enum midlex_TokenType type)
{
    return type == MIDLEX_TOKENTYPE_CONST ||
           type == MIDLEX_TOKENTYPE_VOLATILE ||
           type == MIDLEX_TOKENTYPE_BITWISE_AND ||
           type == MIDLEX_TOKENTYPE_LOGICAL_AND ||
           type == MIDLEX_TOKENTYPE_NOEXCEPT ||
           type == MIDLEX_TOKENTYPE_OVERRIDE || type == MIDLEX_TOKENTYPE_FINAL;
}

static midlex_TokenIter
parse_trailing_func_quals(midlex_TokenIter start,
                          struct midast_FuncQuals *quals,
                          struct mid_DiagVec *diags)
{
    midlex_TokenIter i;
    for (i = start; is_trailing_func_qual(i->type); ++i) {
        set_quals_flag(i, quals, diags);
    }

    return i;
}

// definition specifiers are one of the following:
//      = default, = delete, = 0
// self                         - optional
// diags                        - optional
static midlex_TokenIter parse_def_spec(struct midast_FuncDecl *self,
                                       midlex_TokenIter eq_sign,
                                       struct mid_DiagVec *diags)
{
    assert(eq_sign->type == MIDLEX_TOKENTYPE_ASSIGN);

    midlex_TokenIter spec = eq_sign + 1;
    midlex_TokenIter end = spec + 1;

    if (spec->type == MIDLEX_TOKENTYPE_DEFAULT) {
        if (self)
            self->quals.is_default = true;
    } else if (spec->type == MIDLEX_TOKENTYPE_DELETE) {
        if (self)
            self->quals.is_delete = true;
    } else {
        if (diags) {
            midgen_dynpush(diags, middiag_expected_token_err(
                                      "definition specifier", spec));
        }
        --end;
    }

    if (end->type != MIDLEX_TOKENTYPE_SEMICOLON) {
        if (diags) {
            midgen_dynpush(diags, middiag_expected_token_err("';'", spec));
        }
        --end;
    }

    return end + 1;
}

midlex_TokenIter midpar_parse_func_body(struct midast_FuncDecl *self,
                                        midlex_TokenIter start,
                                        struct midast_Allocators *allocs,
                                        struct mid_DiagVec *diags)
{
    struct midsema_Scope *def = midsema_setup_func_def_scope(self, allocs);

    if (start->type == MIDLEX_TOKENTYPE_ASSIGN) {
        midlex_TokenIter end = parse_def_spec(self, start, diags);
        midsema_typecheck_func_body(self, allocs, diags);
        return end;
    } else if (start->type == MIDLEX_TOKENTYPE_COLON) {
        start = parse_ctor_init_list(self, start, allocs, diags);
    }

    auto lcurly = start;
    auto rcurly = midpar_find_twin_curly(lcurly, nullptr);
    if (!rcurly) {
        midgen_dynpush(diags, middiag_expected_token_err("'}'", lcurly));
        MIDAST_GET_ERR(self) = true;
        return lcurly + 1;
    }

    for (auto i = lcurly + 1; i < rcurly;) {
        midpar_parse_node(&self->nodes, i, &i, MIDAST_GET_NODE(self), def,
                          (struct midpar_ParseNodeFlags){.skip_def = false},
                          allocs, diags);
    }

    midsema_typecheck_func_body(self, allocs, diags);

    return rcurly;
}

// op is the index of the operator
// Type operator+(const Type &a, const Type &b)
//              ^
//              op
// returns MIDAST_EXPR_INVALID if the operator cant be overloaded.
// NOTE: can't capture information dependent on other stuff, like whether an
//       increment overload is postfix or prefix. assumes postfix by default and
//       binary operators instead of unary operators by default for stuff like
//       '+' and '-'
static enum midast_ExprKind parse_operator_overload(midlex_TokenIter op,
                                                    midlex_TokenIter *out_end,
                                                    struct mid_DiagVec *diags)
{
    if (out_end)
        *out_end = op + 1;

    midlex_TokenIter next = op + 1;
    midlex_TokenIter next2 = next + 1;

    switch (op->type) {
    case MIDLEX_TOKENTYPE_ADD:
        return MIDAST_EXPR_ADD;

    case MIDLEX_TOKENTYPE_SUB:
        return MIDAST_EXPR_SUB;

    case MIDLEX_TOKENTYPE_MUL:
        return MIDAST_EXPR_MUL;

    case MIDLEX_TOKENTYPE_DIV:
        return MIDAST_EXPR_DIV;

    case MIDLEX_TOKENTYPE_MOD:
        return MIDAST_EXPR_MOD;

    case MIDLEX_TOKENTYPE_INC:
        return MIDAST_EXPR_POSTFIX_INC;

    case MIDLEX_TOKENTYPE_DEC:
        return MIDAST_EXPR_POSTFIX_DEC;

    case MIDLEX_TOKENTYPE_EQ:
        return MIDAST_EXPR_EQ;

    case MIDLEX_TOKENTYPE_NEQ:
        return MIDAST_EXPR_NEQ;

    case MIDLEX_TOKENTYPE_GT:
        return MIDAST_EXPR_GT;

    case MIDLEX_TOKENTYPE_LT:
        return MIDAST_EXPR_LT;

    case MIDLEX_TOKENTYPE_GTEQ:
        return MIDAST_EXPR_GTEQ;

    case MIDLEX_TOKENTYPE_LTEQ:
        return MIDAST_EXPR_LTEQ;

    case MIDLEX_TOKENTYPE_LOGICAL_NOT:
        return MIDAST_EXPR_LOGICAL_NOT;

    case MIDLEX_TOKENTYPE_LOGICAL_AND:
        return MIDAST_EXPR_LOGICAL_AND;

    case MIDLEX_TOKENTYPE_LOGICAL_OR:
        return MIDAST_EXPR_LOGICAL_OR;

    case MIDLEX_TOKENTYPE_BITWISE_NOT:
        return MIDAST_EXPR_BITWISE_NOT;

    case MIDLEX_TOKENTYPE_BITWISE_AND:
        return MIDAST_EXPR_BITWISE_AND;

    case MIDLEX_TOKENTYPE_BITWISE_OR:
        return MIDAST_EXPR_BITWISE_OR;

    case MIDLEX_TOKENTYPE_BITWISE_XOR:
        return MIDAST_EXPR_BITWISE_XOR;

    case MIDLEX_TOKENTYPE_LEFT_SHIFT:
        return MIDAST_EXPR_LEFT_SHIFT;

    case MIDLEX_TOKENTYPE_RIGHT_SHIFT:
        return MIDAST_EXPR_RIGHT_SHIFT;

    case MIDLEX_TOKENTYPE_ASSIGN:
        return MIDAST_EXPR_ASSIGN;

    case MIDLEX_TOKENTYPE_ADD_ASSIGN:
        return MIDAST_EXPR_ADD_ASSIGN;

    case MIDLEX_TOKENTYPE_SUB_ASSIGN:
        return MIDAST_EXPR_SUB_ASSIGN;

    case MIDLEX_TOKENTYPE_MUL_ASSIGN:
        return MIDAST_EXPR_MUL_ASSIGN;

    case MIDLEX_TOKENTYPE_DIV_ASSIGN:
        return MIDAST_EXPR_DIV_ASSIGN;

    case MIDLEX_TOKENTYPE_MOD_ASSIGN:
        return MIDAST_EXPR_MOD_ASSIGN;

    case MIDLEX_TOKENTYPE_AND_ASSIGN:
        return MIDAST_EXPR_AND_ASSIGN;

    case MIDLEX_TOKENTYPE_OR_ASSIGN:
        return MIDAST_EXPR_OR_ASSIGN;

    case MIDLEX_TOKENTYPE_XOR_ASSIGN:
        return MIDAST_EXPR_XOR_ASSIGN;

    case MIDLEX_TOKENTYPE_LEFT_SHIFT_ASSIGN:
        return MIDAST_EXPR_LEFT_SHIFT_ASSIGN;

    case MIDLEX_TOKENTYPE_RIGHT_SHIFT_ASSIGN:
        return MIDAST_EXPR_RIGHT_SHIFT_ASSIGN;

    case MIDLEX_TOKENTYPE_L_SQBRACKET:
        if (next->type != MIDLEX_TOKENTYPE_R_SQBRACKET)
            midgen_dynpush(diags, middiag_expected_token_err("']'", op));
        else if (out_end)
            ++*out_end;
        return MIDAST_EXPR_ARRAY_SUBSCR;

    case MIDLEX_TOKENTYPE_PTR_MEMB_SEL:
        return MIDAST_EXPR_PTR_MEMB_SEL;

    case MIDLEX_TOKENTYPE_PTR_TO_PTR_MEMB_SEL:
        return MIDAST_EXPR_PTR_TO_PTR_MEMB_SEL;

    case MIDLEX_TOKENTYPE_L_PAREN:
        if (next->type != MIDLEX_TOKENTYPE_R_PAREN)
            midgen_dynpush(diags, middiag_expected_token_err("')'", op));
        else if (out_end)
            ++*out_end;
        return MIDAST_EXPR_FUNC_CALL;

    case MIDLEX_TOKENTYPE_COMMA:
        return MIDAST_EXPR_COMMA;

    case MIDLEX_TOKENTYPE_NEW:
        if (next->type == MIDLEX_TOKENTYPE_L_SQBRACKET) {
            if (out_end)
                ++*out_end;

            if (next2->type != MIDLEX_TOKENTYPE_R_SQBRACKET)
                midgen_dynpush(diags, middiag_expected_token_err("']'", next));
            else if (out_end)
                ++*out_end;
            return MIDAST_EXPR_NEW_ARR;
        } else {
            return MIDAST_EXPR_NEW;
        }

    case MIDLEX_TOKENTYPE_DELETE:
        if (next->type == MIDLEX_TOKENTYPE_L_SQBRACKET) {
            if (out_end)
                ++*out_end;

            if (next2->type != MIDLEX_TOKENTYPE_R_SQBRACKET)
                midgen_dynpush(diags, middiag_expected_token_err("']'", next));
            else if (out_end)
                ++*out_end;
            return MIDAST_EXPR_DELETE_ARR;
        } else {
            return MIDAST_EXPR_DELETE;
        }

    default:
        midgen_dynpush(diags, middiag_create_simple(MIDDIAG_TYPE_ERROR, op,
                                                    "can't overload operator"));
        if (out_end)
            --*out_end;
        return MIDAST_EXPR_INVALID;
    }
}

static void make_op_overload(struct midast_FuncDecl *self, midlex_TokenIter op,
                             midlex_TokenIter *out_end,
                             struct mid_DiagVec *diags)
{
    self->is_op_overload = true;
    self->op_overload = parse_operator_overload(op, out_end, diags);
    if (self->op_overload == MIDAST_EXPR_INVALID)
        MIDAST_GET_ERR(self) = true;
}

// out_res_scope                - gets set to the scope the function is in
static midlex_TokenIter parse_func_type(struct midast_FuncDecl *self,
                                        midlex_TokenIter start,
                                        struct midsema_Scope *parent_scope,
                                        struct midsema_Scope **out_res_scope,
                                        struct midast_Allocators *allocs,
                                        struct mid_DiagVec *diags)
{
    midlex_TokenIter type_end;
    midlex_TokenIter name_start;
    self->ret = midpar_parse_type(start, &type_end, parent_scope, &name_start,
                                  false, allocs, diags);

    if (out_res_scope)
        *out_res_scope = parent_scope;

    if (!name_start) {
        midgen_dynpush(diags, middiag_expected_token_err("identifier", start));
        MIDAST_GET_ERR(self) = true;
    } else if (name_start->type == MIDLEX_TOKENTYPE_OPERATOR) {
        make_op_overload(self, type_end, &type_end, diags);
    } else if (midpar_is_scope_res(name_start)) {
        struct midpar_ScopeResResult scope_res =
            midpar_parse_scope_res(name_start, &type_end, parent_scope, diags);

        if (scope_res.failed) {
            MIDAST_GET_ERR(self) = true;
        } else if (scope_res.is_operator) {
            if (out_res_scope)
                *out_res_scope = scope_res.parent;
            self->has_qualified_name = true;
            make_op_overload(self, type_end, &type_end, diags);
        } else {
            if (out_res_scope)
                *out_res_scope = scope_res.ident->parent;
            self->name = scope_res.ident->name;
            self->has_qualified_name = true;
        }
    } else {
        assert(name_start->type == MIDLEX_TOKENTYPE_IDENTIFIER);
        self->name = name_start->ident;
    }

    return type_end;
}

static struct mid_Diag bad_tor_name_err(const char *name,
                                        const char *class_name, bool is_dtor,
                                        const struct midlex_Token *tok)
{
    return middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok, "%s name '%s' does not match class name '%s'",
        is_dtor ? "destructor" : "constructor", name, class_name);
}

static struct mid_Diag expected_ctor_err(const struct midlex_Token *tok)
{
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                 "expected a constructor");
}

static bool ident_is_ctor(const struct midsema_Ident *ident)
{
    if (ident->type != MIDSEMA_IDENTTYPE_FUNC)
        return false;

    return midsema_func_is_ctor(&ident->decl->func_decl);
}

static midlex_TokenIter parse_tor_type(struct midast_FuncDecl *self,
                                       midlex_TokenIter start,
                                       struct midast_Class **out_class,
                                       struct midsema_Scope *parent_scope,
                                       struct mid_DiagVec *diags)
{
    if (start->type == MIDLEX_TOKENTYPE_CONSTEXPR) {
        ++start;
        self->quals.is_constexpr = true;
    }

    struct midast_Class *class_;
    midlex_TokenIter end = start + 1;

    if (midpar_is_scope_res(start)) {
        struct midpar_ScopeResResult scope_res =
            midpar_parse_scope_res(start, &end, parent_scope, diags);
        self->has_qualified_name = true;

        self->is_dtor = scope_res.is_dtor;

        class_ = nullptr;
        if (scope_res.failed || scope_res.is_operator) {
            // if its a dtor the scope res parser would already have logged an
            // error
            if (!scope_res.is_dtor) {
                midgen_dynpush(
                    diags, middiag_expected_token_err("identifier", end - 1));
                MIDAST_GET_ERR(self) = true;
            }
        } else if (!scope_res.is_dtor && !ident_is_ctor(scope_res.ident)) {
            midgen_dynpush(diags, expected_ctor_err(end - 1));
            MIDAST_GET_ERR(self) = true;
        } else {
            class_ = &scope_res.ident->parent->node->class_;
        }
    } else {
        midlex_TokenIter name = start;
        if (start->type == MIDLEX_TOKENTYPE_BITWISE_NOT) {
            self->is_dtor = true;
            ++name;
            ++end;
        }

        assert(MIDAST_GET_PARENT(self)->kind == MIDAST_NODE_CLASS);
        class_ = &MIDAST_GET_PARENT(self)->class_;

        if (strcmp(class_->name, name->ident)) {
            midgen_dynpush(diags, bad_tor_name_err(name->ident, class_->name,
                                                   self->is_dtor, start));
        }
    }

    if (out_class)
        *out_class = class_;

    if (class_)
        self->ret = midsema_node_type(MIDAST_GET_NODE(class_));
    else
        self->ret = midast_create_unknown_type();

    return end;
}

// some operator overloads are ambiguous until the parameters have been parsed
static void disambig_operator_overload(struct midast_FuncDecl *self)
{
    assert(self->is_op_overload);

    bool implicit_this =
        midast_func_parent(self)->type == MIDSEMA_SCOPETYPE_CLASS;
    mid_isize n_params = self->params.len + implicit_this;
    if (n_params == 1) {
        switch (self->op_overload) {
        case MIDAST_EXPR_ADD:
            self->op_overload = MIDAST_EXPR_UNARY_PLUS;
            break;

        case MIDAST_EXPR_SUB:
            self->op_overload = MIDAST_EXPR_UNARY_MINUS;
            break;

        case MIDAST_EXPR_MUL:
            self->op_overload = MIDAST_EXPR_DEREF;
            break;

        case MIDAST_EXPR_BITWISE_AND:
            self->op_overload = MIDAST_EXPR_REF;
            break;

        case MIDAST_EXPR_POSTFIX_INC:
            self->op_overload = MIDAST_EXPR_PREFIX_INC;
            break;

        case MIDAST_EXPR_POSTFIX_DEC:
            self->op_overload = MIDAST_EXPR_PREFIX_DEC;
            break;

        default:
            break;
        }
    }
}

static midlex_TokenIter skip_func_body(midlex_TokenIter tok)
{
    if (tok->type == MIDLEX_TOKENTYPE_ASSIGN)
        return parse_def_spec(nullptr, tok, nullptr);

    if (tok->type == MIDLEX_TOKENTYPE_COLON)
        tok = parse_ctor_init_list(nullptr, tok, nullptr, nullptr);

    if (tok->type == MIDLEX_TOKENTYPE_L_CURLY)
        return midpar_find_twin_curly(tok, nullptr) + 1;
    else
        return tok;
}

static bool valid_body_start(const struct midlex_Token *tok)
{
    return tok->type == MIDLEX_TOKENTYPE_L_CURLY ||
           tok->type == MIDLEX_TOKENTYPE_COLON ||
           tok->type == MIDLEX_TOKENTYPE_ASSIGN;
}

static void get_func_quals_from_ret(struct midast_FuncQuals *quals,
                                    const struct midast_Type *ret)
{
    quals->is_constexpr = ret->squals.is_constexpr;
    quals->is_explicit = ret->squals.is_explicit;
}

static void add_func_def(struct midast_FuncDecl *func,
                         struct mid_DiagVec *diags)
{
    struct midsema_Ident *ident = midsema_deref_identptr(&func->ident);
    if (!ident)
        return;

    if (ident->def) {
        // if the func is implicit an error should already have been generated
        // when adding the func to the scope
        if (!ident->def->is_implicit) {
            midgen_dynpush(diags, middiag_func_redefined_err(func));
            midgen_dynpush(diags, middiag_create_simple(MIDDIAG_TYPE_NOTE,
                                                        ident->def->start,
                                                        "defined here"));
        }
    }
    ident->def = MIDAST_GET_NODE(func);
}

static midlex_TokenIter parse_func_decl_end(struct midast_FuncDecl *self,
                                            midlex_TokenIter body_start,
                                            bool skip_def,
                                            struct midast_Allocators *allocs,
                                            struct mid_DiagVec *diags)
{
    midsema_register_default_args(self, diags);

    self->has_def = valid_body_start(body_start);
    if (self->has_def) {
        self->def_start = body_start;
        add_func_def(self, diags);
    }

    if (!skip_def)
        midsema_typecheck_func_decl(self, diags);

    if (!self->has_def)
        return body_start;

    if (skip_def) {
        return skip_func_body(body_start);
    } else {
        midlex_TokenIter body_end =
            midpar_parse_func_body(self, body_start, allocs, diags);
        return body_end + 1;
    }
}

midlex_TokenIter midpar_parse_func_decl(struct midast_FuncDecl *self,
                                        midlex_TokenIter start,
                                        struct midsema_Scope *parent_scope,
                                        bool skip_def,
                                        struct midast_Allocators *allocs,
                                        struct mid_DiagVec *diags)
{
    *self = (struct midast_FuncDecl){};

    struct midsema_Scope *res;
    midlex_TokenIter type_end =
        parse_func_type(self, start, parent_scope, &res, allocs, diags);

    get_func_quals_from_ret(&self->quals, &self->ret);

    if (type_end->type != MIDLEX_TOKENTYPE_L_PAREN) {
        midgen_dynpush(diags, middiag_expected_token_err("'('", type_end - 1));
        return type_end;
    }

    self->param_scope = midsema_create_scope(res, MIDAST_GET_NODE(self), allocs,
                                             MIDSEMA_SCOPETYPE_FUNC_PARAMS);

    auto lparen = type_end;
    midlex_TokenIter rparen;
    self->params = midpar_parse_func_params(
        lparen, &rparen, MIDAST_GET_NODE(self), skip_def, self->param_scope,
        &self->variadic, allocs, diags);

    midlex_TokenIter body_start =
        parse_trailing_func_quals(rparen + 1, &self->quals, diags);

    if (self->is_op_overload)
        disambig_operator_overload(self);
    midsema_add_func_to_scope(res, self, false, diags);

    return parse_func_decl_end(self, body_start, skip_def, allocs, diags);
}

midlex_TokenIter
midpar_parse_tor(struct midast_FuncDecl *self, midlex_TokenIter start,
                 struct midsema_Scope *parent_scope, bool skip_def,
                 struct midast_Allocators *allocs, struct mid_DiagVec *diags)
{
    *self = (struct midast_FuncDecl){.is_tor = true};

    midlex_TokenIter type_start = parse_func_quals(start, &self->quals, diags);

    struct midast_Class *class_;
    midlex_TokenIter lparen =
        parse_tor_type(self, type_start, &class_, parent_scope, diags);
    if (lparen->type != MIDLEX_TOKENTYPE_L_PAREN) {
        midgen_dynpush(diags, middiag_expected_token_err("'('", lparen - 1));
        return lparen;
    }

    self->param_scope =
        midsema_create_scope(parent_scope, MIDAST_GET_NODE(self), allocs,
                             MIDSEMA_SCOPETYPE_FUNC_PARAMS);

    midlex_TokenIter rparen;
    self->params = midpar_parse_func_params(
        lparen, &rparen, MIDAST_GET_NODE(self), skip_def, self->param_scope,
        &self->variadic, allocs, diags);

    midlex_TokenIter body_start =
        parse_trailing_func_quals(rparen + 1, &self->quals, diags);

    struct midsema_Scope *c_scope =
        class_ ? midsema_deref_identptr(&class_->ident)->class_info.def_scope
               : parent_scope;
    midsema_add_func_to_scope(c_scope, self, false, diags);

    return parse_func_decl_end(self, body_start, skip_def, allocs, diags);
}

midlex_TokenIter midpar_parse_type_cast_overload(
    struct midast_FuncDecl *self, midlex_TokenIter start,
    struct midsema_Scope *scope, bool skip_def,
    struct midast_Allocators *allocs, struct mid_DiagVec *diags)
{
    *self = (struct midast_FuncDecl){
        .is_op_overload = true, .op_overload = MIDAST_EXPR_TYPE_CAST_OVERLOAD};

    struct midsema_Scope *res = scope;
    midlex_TokenIter type_start = start + 1;
    if (midpar_is_scope_res(start)) {
        self->has_qualified_name = true;

        struct midpar_ScopeResResult scope_res =
            midpar_parse_scope_res(start, &type_start, scope, diags);
        // we shouldn't have ever gotten this far if the scope res wasnt valid
        assert(!scope_res.failed && scope_res.is_operator);
        res = scope_res.parent;
    }

    midlex_TokenIter type_end;
    self->ret =
        midpar_parse_type_in_expr(type_start, &type_end, scope, allocs, diags);

    midlex_TokenIter lparen = type_end;
    if (lparen->type != MIDLEX_TOKENTYPE_L_PAREN) {
        midgen_dynpush(diags, middiag_expected_token_err("'('", lparen - 1));
        return lparen;
    }

    self->param_scope = midsema_create_scope(
        scope, MIDAST_GET_NODE(self), allocs, MIDSEMA_SCOPETYPE_FUNC_PARAMS);

    midlex_TokenIter rparen;
    self->params = midpar_parse_func_params(
        lparen, &rparen, MIDAST_GET_NODE(self), skip_def, self->param_scope,
        &self->variadic, allocs, diags);

    midlex_TokenIter body_start =
        parse_trailing_func_quals(rparen + 1, &self->quals, diags);

    midsema_add_func_to_scope(res, self, false, diags);

    return parse_func_decl_end(self, body_start, skip_def, allocs, diags);
}
