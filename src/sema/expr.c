#include "sema/expr.h"
#include "apint.h"
#include "ast/allocator.h"
#include "ast/ast.h"
#include "ast/expr.h"
#include "ast/expr_kind.h"
#include "ast/type.h"
#include "diag.h"
#include "generics/bumpalloc.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "literal.h"
#include "macros.h"
#include "sema/expr_eval.h"
#include "sema/func.h"
#include "sema/type.h"
#include "sema/type_conv.h"
#include "sema/typecheck.h"

bool midsema_is_glvalue(enum midast_ExprValueCat type)
{
    return type == MIDAST_EXPRVALUE_LVALUE || type == MIDAST_EXPRVALUE_XVALUE;
}

bool midsema_is_rvalue(enum midast_ExprValueCat type)
{
    return type == MIDAST_EXPRVALUE_PRVALUE || type == MIDAST_EXPRVALUE_XVALUE;
}

bool midsema_op_has_side_effects(enum midast_ExprKind type)
{
    return midsema_is_assignment(type) || type == MIDAST_EXPR_POSTFIX_INC ||
           type == MIDAST_EXPR_POSTFIX_DEC || type == MIDAST_EXPR_PREFIX_INC ||
           type == MIDAST_EXPR_PREFIX_DEC;
}

bool midsema_is_strlit(enum midast_ExprKind type)
{
    return type == MIDAST_EXPR_STRING_LIT || type == MIDAST_EXPR_WSTRING_LIT ||
           type == MIDAST_EXPR_STRING16_LIT || type == MIDAST_EXPR_STRING32_LIT;
}

bool midsema_is_fltlit(enum midast_ExprKind type)
{
    return type > MIDAST_EXPR_FLTLIT_START && type < MIDAST_EXPR_FLTLIT_END;
}

bool midsema_is_intlit(enum midast_ExprKind type)
{
    return midsema_is_numlit(type) && !midsema_is_fltlit(type);
}

bool midsema_is_numlit(enum midast_ExprKind type)
{
    return type > MIDAST_EXPR_NUMLIT_START && type < MIDAST_EXPR_NUMLIT_END;
}

bool midsema_is_lit(enum midast_ExprKind type)
{
    return midsema_is_numlit(type) || midsema_is_strlit(type);
}

bool midsema_is_ternaryop(enum midast_ExprKind type)
{
    return type > MIDAST_EXPR_TERNARY_OP_START &&
           type < MIDAST_EXPR_TERNARY_OP_END;
}

bool midsema_is_binop(enum midast_ExprKind type)
{
    return type > MIDAST_EXPR_BIN_OP_START && type < MIDAST_EXPR_BIN_OP_END;
}

bool midsema_is_unaryop(enum midast_ExprKind type)
{
    return type > MIDAST_EXPR_UNARY_OP_START && type < MIDAST_EXPR_UNARY_OP_END;
}

bool midsema_is_miscop(enum midast_ExprKind type)
{
    return type > MIDAST_EXPR_MISC_OP_START && type < MIDAST_EXPR_MISC_OP_END;
}

bool midsema_is_scope_res(enum midast_ExprKind type)
{
    return type == MIDAST_EXPR_BIN_SCOPE_RES ||
           type == MIDAST_EXPR_UNARY_SCOPE_RES;
}

bool midsema_is_op(enum midast_ExprKind type)
{
    return midsema_is_ternaryop(type) || midsema_is_binop(type) ||
           midsema_is_unaryop(type) || midsema_is_miscop(type);
}

bool midsema_is_arith_op(enum midast_ExprKind type)
{
    return type == MIDAST_EXPR_MUL || type == MIDAST_EXPR_DIV ||
           type == MIDAST_EXPR_MOD || type == MIDAST_EXPR_ADD ||
           type == MIDAST_EXPR_SUB || type == MIDAST_EXPR_LEFT_SHIFT ||
           type == MIDAST_EXPR_RIGHT_SHIFT || type == MIDAST_EXPR_BITWISE_AND ||
           type == MIDAST_EXPR_BITWISE_XOR || type == MIDAST_EXPR_BITWISE_OR ||
           type == MIDAST_EXPR_BITWISE_NOT || type == MIDAST_EXPR_UNARY_PLUS ||
           type == MIDAST_EXPR_UNARY_MINUS;
}

bool midsema_is_logical_op(enum midast_ExprKind type)
{
    return type == MIDAST_EXPR_LOGICAL_AND || type == MIDAST_EXPR_LOGICAL_OR ||
           type == MIDAST_EXPR_LOGICAL_NOT;
}

bool midsema_is_comp_op(enum midast_ExprKind type)
{
    return type == MIDAST_EXPR_LT || type == MIDAST_EXPR_GT ||
           type == MIDAST_EXPR_LTEQ || type == MIDAST_EXPR_GTEQ ||
           type == MIDAST_EXPR_EQ || type == MIDAST_EXPR_NEQ;
}

bool midsema_is_assignment(enum midast_ExprKind type)
{
    return type == MIDAST_EXPR_ASSIGN || type == MIDAST_EXPR_MUL_ASSIGN ||
           type == MIDAST_EXPR_DIV_ASSIGN || type == MIDAST_EXPR_MOD_ASSIGN ||
           type == MIDAST_EXPR_SUB_ASSIGN || type == MIDAST_EXPR_ADD_ASSIGN ||
           type == MIDAST_EXPR_LEFT_SHIFT_ASSIGN ||
           type == MIDAST_EXPR_RIGHT_SHIFT_ASSIGN ||
           type == MIDAST_EXPR_AND_ASSIGN || type == MIDAST_EXPR_OR_ASSIGN ||
           type == MIDAST_EXPR_XOR_ASSIGN;
}

bool midsema_is_memb_sel(enum midast_ExprKind type)
{
    return type == MIDAST_EXPR_MEMB_SEL || type == MIDAST_EXPR_PTR_MEMB_SEL ||
           type == MIDAST_EXPR_PTR_TO_MEMB_SEL ||
           type == MIDAST_EXPR_PTR_TO_PTR_MEMB_SEL;
}

enum midlit_ValueKind midsema_lit_expr_value_kind(enum midast_ExprKind type)
{
    switch (type) {
    case MIDAST_EXPR_CHAR_LIT:
        return midtype_char_signed ? MIDLIT_VALUE_SIGNED_INT
                                   : MIDLIT_VALUE_UNSIGNED_INT;

    case MIDAST_EXPR_WCHAR_LIT:
        return midtype_wchar_signed ? MIDLIT_VALUE_SIGNED_INT
                                    : MIDLIT_VALUE_UNSIGNED_INT;

    case MIDAST_EXPR_CHAR16_LIT:
    case MIDAST_EXPR_CHAR32_LIT:
    case MIDAST_EXPR_UINT_LIT:
    case MIDAST_EXPR_ULONG_LIT:
    case MIDAST_EXPR_ULONGLONG_LIT:
        return MIDLIT_VALUE_UNSIGNED_INT;

    case MIDAST_EXPR_INT_LIT:
    case MIDAST_EXPR_LONG_LIT:
    case MIDAST_EXPR_LONGLONG_LIT:
        return MIDLIT_VALUE_SIGNED_INT;

    case MIDAST_EXPR_BOOL_LIT:
        return MIDLIT_VALUE_BOOL;

    case MIDAST_EXPR_FLOAT_LIT:
    case MIDAST_EXPR_DOUBLE_LIT:
    case MIDAST_EXPR_LONGDOUBLE_LIT:
        return MIDLIT_VALUE_FLOAT;

    case MIDAST_EXPR_STRING_LIT:
    case MIDAST_EXPR_WSTRING_LIT:
    case MIDAST_EXPR_STRING16_LIT:
    case MIDAST_EXPR_STRING32_LIT:
        return MIDLIT_VALUE_STR;

    case MIDAST_EXPR_NULLPTR_LIT:
        return MIDLIT_VALUE_PTR;

    default:
        MID_CRASH("expr type is not a literal");
    }
}

int32_t midsema_op_precedence(enum midast_ExprKind op)
{
    // goes from 16 to 1
    int32_t flipped;

    switch (op) {
    case MIDAST_EXPR_BIN_SCOPE_RES:
    case MIDAST_EXPR_UNARY_SCOPE_RES:
        flipped = 1;
        break;

    case MIDAST_EXPR_MEMB_SEL:
    case MIDAST_EXPR_PTR_MEMB_SEL:
    case MIDAST_EXPR_ARRAY_SUBSCR:
    case MIDAST_EXPR_FUNC_CALL:
    case MIDAST_EXPR_POSTFIX_INC:
    case MIDAST_EXPR_POSTFIX_DEC:
    case MIDAST_EXPR_TYPEID:
    case MIDAST_EXPR_CONSTCAST:
    case MIDAST_EXPR_DYNAMICCAST:
    case MIDAST_EXPR_REINTERPRETCAST:
    case MIDAST_EXPR_STATICCAST:
        flipped = 2;
        break;

    case MIDAST_EXPR_SIZEOF:
    case MIDAST_EXPR_PREFIX_INC:
    case MIDAST_EXPR_PREFIX_DEC:
    case MIDAST_EXPR_BITWISE_NOT:
    case MIDAST_EXPR_LOGICAL_NOT:
    case MIDAST_EXPR_UNARY_MINUS:
    case MIDAST_EXPR_UNARY_PLUS:
    case MIDAST_EXPR_REF:
    case MIDAST_EXPR_DEREF:
    case MIDAST_EXPR_NEW:
    case MIDAST_EXPR_DELETE:
    case MIDAST_EXPR_CAST:
        flipped = 3;
        break;

    case MIDAST_EXPR_PTR_TO_MEMB_SEL:
    case MIDAST_EXPR_PTR_TO_PTR_MEMB_SEL:
        flipped = 4;
        break;

    case MIDAST_EXPR_MUL:
    case MIDAST_EXPR_DIV:
    case MIDAST_EXPR_MOD:
        flipped = 5;
        break;

    case MIDAST_EXPR_ADD:
    case MIDAST_EXPR_SUB:
        flipped = 6;
        break;

    case MIDAST_EXPR_LEFT_SHIFT:
    case MIDAST_EXPR_RIGHT_SHIFT:
        flipped = 7;
        break;

    case MIDAST_EXPR_LT:
    case MIDAST_EXPR_GT:
    case MIDAST_EXPR_LTEQ:
    case MIDAST_EXPR_GTEQ:
        flipped = 8;
        break;

    case MIDAST_EXPR_EQ:
    case MIDAST_EXPR_NEQ:
        flipped = 9;
        break;

    case MIDAST_EXPR_BITWISE_AND:
        flipped = 10;
        break;

    case MIDAST_EXPR_BITWISE_XOR:
        flipped = 11;
        break;

    case MIDAST_EXPR_BITWISE_OR:
        flipped = 12;
        break;

    case MIDAST_EXPR_LOGICAL_AND:
        flipped = 13;
        break;

    case MIDAST_EXPR_LOGICAL_OR:
        flipped = 14;
        break;

    case MIDAST_EXPR_CONDITIONAL:
    case MIDAST_EXPR_ASSIGN:
    case MIDAST_EXPR_MUL_ASSIGN:
    case MIDAST_EXPR_DIV_ASSIGN:
    case MIDAST_EXPR_MOD_ASSIGN:
    case MIDAST_EXPR_ADD_ASSIGN:
    case MIDAST_EXPR_SUB_ASSIGN:
    case MIDAST_EXPR_LEFT_SHIFT_ASSIGN:
    case MIDAST_EXPR_RIGHT_SHIFT_ASSIGN:
    case MIDAST_EXPR_AND_ASSIGN:
    case MIDAST_EXPR_XOR_ASSIGN:
    case MIDAST_EXPR_OR_ASSIGN:
    case MIDAST_EXPR_THROW:
        flipped = 15;
        break;

    case MIDAST_EXPR_COMMA:
        flipped = 16;
        break;

    default:
        MID_CRASH("expr isn't an operator");
    }

    return 16 - flipped;
}

bool midsema_op_ltr_assoc(enum midast_ExprKind op)
{
    int32_t prec = midsema_op_precedence(op);
    return prec != 15 && prec != 13 && prec != 1;
}

bool midsema_expr_uses_args(enum midast_ExprKind type)
{
    return type == MIDAST_EXPR_INIT_LIST || type == MIDAST_EXPR_AGGR_INIT ||
           type == MIDAST_EXPR_FUNCTIONAL_CAST ||
           type == MIDAST_EXPR_IMPLICIT_CTOR_CALL;
}

bool midsema_expr_uses_val(enum midast_ExprKind type)
{
    return midsema_is_lit(type) || type == MIDAST_EXPR_CONST_FOLD;
}

bool midsema_expr_uses_extra_node(enum midast_ExprKind type)
{
    return type == MIDAST_EXPR_SPECIAL_MEMB_FUNC_PARAM_FIELD;
}

bool midsema_is_cast(enum midast_ExprKind type)
{
    return type == MIDAST_EXPR_IMPLICIT_CAST ||
           type == MIDAST_EXPR_FUNCTIONAL_CAST ||
           type == MIDAST_EXPR_CONSTCAST || type == MIDAST_EXPR_DYNAMICCAST ||
           type == MIDAST_EXPR_REINTERPRETCAST ||
           type == MIDAST_EXPR_STATICCAST || type == MIDAST_EXPR_C_STYLE_CAST;
}

// creates a new expr node with src as its parent.
// the new node is a shallow copy of src.
static struct midast_Expr *insert_new_expr(struct midast_Expr *src,
                                           struct midast_Allocators *allocs)
{
    struct midast_Node *src_node = MIDAST_GET_NODE(src);

    struct midast_Node *child;
    midgen_bumpmalloc(&allocs->ast, &child);
    *child = *src_node;
    child->parent = src_node;

    return &child->expr;
}

void midsema_add_implicit_cast(const struct midast_Type *dest,
                               struct midast_Expr *src,
                               struct midast_FuncDecl *conv,
                               enum midsema_TypeConvRank rank,
                               const struct midsema_Scope *scope,
                               struct midast_Allocators *allocs)
{
    assert(rank != MIDSEMA_TYPE_CONV_EXACT_MATCH);
    // if a conv function is passed then this has to be a user defined
    // conversion, and vice versa
    assert((conv != nullptr) ==
           (rank == MIDSEMA_TYPE_CONV_USER_DEFINED_CONVERSION));

    enum midast_ExprValueCat val_cat =
        rank == MIDSEMA_TYPE_CONV_REF_ALMOST_EXACT_MATCH
            ? MIDAST_EXPRVALUE_LVALUE
            : MIDAST_EXPRVALUE_PRVALUE;

    if (conv && !midsema_func_is_ctor(conv))
        val_cat = midsema_func_ret_val_cat(conv);

    bool preserve_quals = rank == MIDSEMA_TYPE_CONV_REF_ALMOST_EXACT_MATCH;

    struct midast_Expr *child = insert_new_expr(src, allocs);

    MIDAST_GET_IS_IMPLICIT(src) = true;
    *src = (struct midast_Expr){.info.child = child,
                                .node = MIDAST_GET_NODE(conv),
                                .ret = preserve_quals
                                           ? midast_copy_type(dest)
                                           : midsema_cvref_unqualify_type(dest),
                                .kind = MIDAST_EXPR_IMPLICIT_CAST,
                                .val_cat = val_cat,
                                .conv_rank = rank,
                                .typechecked = true};

    if (midsema_is_root_of_expr_tree(src))
        midsema_const_fold_expr(src, scope, true);
}

void midsema_add_implicit_ctor_call(struct midast_Expr *src,
                                    struct midast_FuncDecl *ctor,
                                    const struct midsema_Scope *scope,
                                    struct midast_Allocators *allocs)
{
    assert(ctor);

    struct midast_Node *src_node = MIDAST_GET_NODE(src);

    struct midast_Expr *child = insert_new_expr(src, allocs);

    src_node->is_implicit = true;
    *src = (struct midast_Expr){.node = MIDAST_GET_NODE(ctor),
                                .ret = midast_copy_type(&ctor->ret),
                                .kind = MIDAST_EXPR_IMPLICIT_CTOR_CALL,
                                .val_cat = MIDAST_EXPRVALUE_PRVALUE,
                                .typechecked = true};
    midgen_dynpush(&src->info.args, child);

    if (midsema_is_root_of_expr_tree(src))
        midsema_const_fold_expr(src, scope, true);
}

void midsema_init_list_to_implicit_ctor_call(struct midast_FuncDecl *ctor,
                                             struct midast_Expr *src,
                                             const struct midsema_Scope *scope)
{
    assert(ctor);
    assert(src->kind == MIDAST_EXPR_INIT_LIST);

    struct midast_Expr call = {.info.args = src->info.args,
                               .node = MIDAST_GET_NODE(ctor),
                               .ret = midast_copy_type(&ctor->ret),
                               .kind = MIDAST_EXPR_IMPLICIT_CTOR_CALL,
                               .val_cat = MIDAST_EXPRVALUE_PRVALUE,
                               .typechecked = true};
    *src = call;
    MIDAST_GET_IS_IMPLICIT(src) = true;

    if (midsema_is_root_of_expr_tree(src))
        midsema_const_fold_expr(src, scope, true);
}

void midsema_add_this_memb_sel(struct midast_Expr *field,
                               struct midsema_Scope *scope,
                               struct midast_Allocators *allocs)
{
    struct midast_Expr *const memb_sel = field;
    field = insert_new_expr(memb_sel, allocs);

    MIDAST_GET_IS_IMPLICIT(memb_sel) = true;
    *memb_sel = (struct midast_Expr){.kind = MIDAST_EXPR_PTR_MEMB_SEL};

    struct midast_Expr *this = midast_create_expr_node(
        MIDAST_GET_NODE(memb_sel), MIDAST_GET_START(field), allocs);
    MIDAST_GET_IS_IMPLICIT(this) = true;
    *this = (struct midast_Expr){.kind = MIDAST_EXPR_THIS};

    memb_sel->info.bin.lhs = this;
    memb_sel->info.bin.rhs = field;

    struct mid_DiagVec diags_mask = {};

    midsema_typecheck_expr(memb_sel, scope, allocs, &diags_mask);

    assert(diags_mask.len == 0);
    midgen_dyndeinit(&diags_mask, middiag_deinit);
}

bool midsema_is_root_of_expr_tree(const struct midast_Expr *self)
{
    struct midast_Node *parent = MIDAST_GET_PARENT(self);
    return !parent || parent->kind != MIDAST_NODE_EXPR;
}

bool midsema_is_null_pointer_constant(const struct midast_Expr *expr)
{
    if (expr->val_cat == MIDAST_EXPRVALUE_PRVALUE &&
        midsema_type_is_nullptr_t(&expr->ret)) {
        return true;
    } else if (expr->kind == MIDAST_EXPR_INT_LIT &&
               midint_is_zero(&midlit_v(&expr->info.val)->i)) {
        return true;
    }

    return false;
}

bool midsema_lambda_captures_this(const struct midast_ExprLambda *self)
{
    if (self->implicitly_cap_this)
        return true;

    for (mid_isize i = 0; i < self->captures.len; ++i) {
        if (self->captures.arr[i]->is_this)
            return true;
    }

    return false;
}

struct midsema_Scope *
midsema_lambda_parent(const struct midast_ExprLambda *self)
{
    assert(self->param_scope);
    return self->param_scope->parent;
}
