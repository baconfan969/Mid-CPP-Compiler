#include "sema/expr.h"
#include "apint.h"
#include "diag.h"
#include "generics/bumpalloc.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "literal.h"
#include "macros.h"
#include "parser/allocator.h"
#include "parser/ast.h"
#include "parser/expr.h"
#include "parser/expr_type.h"
#include "parser/type.h"
#include "sema/expr_eval.h"
#include "sema/func.h"
#include "sema/type.h"
#include "sema/type_conv.h"
#include "sema/typecheck.h"

bool midsema_is_glvalue(enum midpar_ExprValueType type)
{
    return type == MIDPAR_EXPRVALUE_LVALUE || type == MIDPAR_EXPRVALUE_XVALUE;
}

bool midsema_is_rvalue(enum midpar_ExprValueType type)
{
    return type == MIDPAR_EXPRVALUE_PRVALUE || type == MIDPAR_EXPRVALUE_XVALUE;
}

bool midsema_op_has_side_effects(enum midpar_ExprType type)
{
    return midsema_is_assignment(type) || type == MIDPAR_EXPRTYPE_POSTFIX_INC ||
           type == MIDPAR_EXPRTYPE_POSTFIX_DEC ||
           type == MIDPAR_EXPRTYPE_PREFIX_INC ||
           type == MIDPAR_EXPRTYPE_PREFIX_DEC;
}

bool midsema_is_strlit(enum midpar_ExprType type)
{
    return type == MIDPAR_EXPRTYPE_STRING_LIT ||
           type == MIDPAR_EXPRTYPE_WSTRING_LIT ||
           type == MIDPAR_EXPRTYPE_STRING16_LIT ||
           type == MIDPAR_EXPRTYPE_STRING32_LIT;
}

bool midsema_is_fltlit(enum midpar_ExprType type)
{
    return type > MIDPAR_EXPRTYPE_FLTLIT_START &&
           type < MIDPAR_EXPRTYPE_FLTLIT_END;
}

bool midsema_is_intlit(enum midpar_ExprType type)
{
    return midsema_is_numlit(type) && !midsema_is_fltlit(type);
}

bool midsema_is_numlit(enum midpar_ExprType type)
{
    return type > MIDPAR_EXPRTYPE_NUMLIT_START &&
           type < MIDPAR_EXPRTYPE_NUMLIT_END;
}

bool midsema_is_lit(enum midpar_ExprType type)
{
    return midsema_is_numlit(type) || midsema_is_strlit(type);
}

bool midsema_is_ternaryop(enum midpar_ExprType type)
{
    return type > MIDPAR_EXPRTYPE_TERNARY_OP_START &&
           type < MIDPAR_EXPRTYPE_TERNARY_OP_END;
}

bool midsema_is_binop(enum midpar_ExprType type)
{
    return type > MIDPAR_EXPRTYPE_BIN_OP_START &&
           type < MIDPAR_EXPRTYPE_BIN_OP_END;
}

bool midsema_is_unaryop(enum midpar_ExprType type)
{
    return type > MIDPAR_EXPRTYPE_UNARY_OP_START &&
           type < MIDPAR_EXPRTYPE_UNARY_OP_END;
}

bool midsema_is_miscop(enum midpar_ExprType type)
{
    return type > MIDPAR_EXPRTYPE_MISC_OP_START &&
           type < MIDPAR_EXPRTYPE_MISC_OP_END;
}

bool midsema_is_scope_res(enum midpar_ExprType type)
{
    return type == MIDPAR_EXPRTYPE_BIN_SCOPE_RES ||
           type == MIDPAR_EXPRTYPE_UNARY_SCOPE_RES;
}

bool midsema_is_op(enum midpar_ExprType type)
{
    return midsema_is_ternaryop(type) || midsema_is_binop(type) ||
           midsema_is_unaryop(type) || midsema_is_miscop(type);
}

bool midsema_is_arith_op(enum midpar_ExprType type)
{
    return type == MIDPAR_EXPRTYPE_MUL || type == MIDPAR_EXPRTYPE_DIV ||
           type == MIDPAR_EXPRTYPE_MOD || type == MIDPAR_EXPRTYPE_ADD ||
           type == MIDPAR_EXPRTYPE_SUB || type == MIDPAR_EXPRTYPE_LEFT_SHIFT ||
           type == MIDPAR_EXPRTYPE_RIGHT_SHIFT ||
           type == MIDPAR_EXPRTYPE_BITWISE_AND ||
           type == MIDPAR_EXPRTYPE_BITWISE_XOR ||
           type == MIDPAR_EXPRTYPE_BITWISE_OR ||
           type == MIDPAR_EXPRTYPE_BITWISE_NOT ||
           type == MIDPAR_EXPRTYPE_UNARY_PLUS ||
           type == MIDPAR_EXPRTYPE_UNARY_MINUS;
}

bool midsema_is_logical_op(enum midpar_ExprType type)
{
    return type == MIDPAR_EXPRTYPE_LOGICAL_AND ||
           type == MIDPAR_EXPRTYPE_LOGICAL_OR ||
           type == MIDPAR_EXPRTYPE_LOGICAL_NOT;
}

bool midsema_is_comp_op(enum midpar_ExprType type)
{
    return type == MIDPAR_EXPRTYPE_LT || type == MIDPAR_EXPRTYPE_GT ||
           type == MIDPAR_EXPRTYPE_LTEQ || type == MIDPAR_EXPRTYPE_GTEQ ||
           type == MIDPAR_EXPRTYPE_EQ || type == MIDPAR_EXPRTYPE_NEQ;
}

bool midsema_is_assignment(enum midpar_ExprType type)
{
    return type == MIDPAR_EXPRTYPE_ASSIGN ||
           type == MIDPAR_EXPRTYPE_MUL_ASSIGN ||
           type == MIDPAR_EXPRTYPE_DIV_ASSIGN ||
           type == MIDPAR_EXPRTYPE_MOD_ASSIGN ||
           type == MIDPAR_EXPRTYPE_SUB_ASSIGN ||
           type == MIDPAR_EXPRTYPE_ADD_ASSIGN ||
           type == MIDPAR_EXPRTYPE_LEFT_SHIFT_ASSIGN ||
           type == MIDPAR_EXPRTYPE_RIGHT_SHIFT_ASSIGN ||
           type == MIDPAR_EXPRTYPE_AND_ASSIGN ||
           type == MIDPAR_EXPRTYPE_OR_ASSIGN ||
           type == MIDPAR_EXPRTYPE_XOR_ASSIGN;
}

bool midsema_is_memb_sel(enum midpar_ExprType type)
{
    return type == MIDPAR_EXPRTYPE_MEMB_SEL ||
           type == MIDPAR_EXPRTYPE_PTR_MEMB_SEL ||
           type == MIDPAR_EXPRTYPE_PTR_TO_MEMB_SEL ||
           type == MIDPAR_EXPRTYPE_PTR_TO_PTR_MEMB_SEL;
}

enum midlit_ValueKind midsema_lit_expr_value_kind(enum midpar_ExprType type)
{
    switch (type) {
    case MIDPAR_EXPRTYPE_CHAR_LIT:
        return midtype_char_signed ? MIDLIT_VALUE_SIGNED_INT
                                   : MIDLIT_VALUE_UNSIGNED_INT;

    case MIDPAR_EXPRTYPE_WCHAR_LIT:
        return midtype_wchar_signed ? MIDLIT_VALUE_SIGNED_INT
                                    : MIDLIT_VALUE_UNSIGNED_INT;

    case MIDPAR_EXPRTYPE_CHAR16_LIT:
    case MIDPAR_EXPRTYPE_CHAR32_LIT:
    case MIDPAR_EXPRTYPE_UINT_LIT:
    case MIDPAR_EXPRTYPE_ULONG_LIT:
    case MIDPAR_EXPRTYPE_ULONGLONG_LIT:
        return MIDLIT_VALUE_UNSIGNED_INT;

    case MIDPAR_EXPRTYPE_INT_LIT:
    case MIDPAR_EXPRTYPE_LONG_LIT:
    case MIDPAR_EXPRTYPE_LONGLONG_LIT:
        return MIDLIT_VALUE_SIGNED_INT;

    case MIDPAR_EXPRTYPE_BOOL_LIT:
        return MIDLIT_VALUE_BOOL;

    case MIDPAR_EXPRTYPE_FLOAT_LIT:
    case MIDPAR_EXPRTYPE_DOUBLE_LIT:
    case MIDPAR_EXPRTYPE_LONGDOUBLE_LIT:
        return MIDLIT_VALUE_FLOAT;

    case MIDPAR_EXPRTYPE_STRING_LIT:
    case MIDPAR_EXPRTYPE_WSTRING_LIT:
    case MIDPAR_EXPRTYPE_STRING16_LIT:
    case MIDPAR_EXPRTYPE_STRING32_LIT:
        return MIDLIT_VALUE_STR;

    case MIDPAR_EXPRTYPE_NULLPTR_LIT:
        return MIDLIT_VALUE_PTR;

    default:
        MID_CRASH("expr type is not a literal");
    }
}

int32_t midsema_op_precedence(enum midpar_ExprType op)
{
    // goes from 16 to 1
    int32_t flipped;

    switch (op) {
    case MIDPAR_EXPRTYPE_BIN_SCOPE_RES:
    case MIDPAR_EXPRTYPE_UNARY_SCOPE_RES:
        flipped = 1;
        break;

    case MIDPAR_EXPRTYPE_MEMB_SEL:
    case MIDPAR_EXPRTYPE_PTR_MEMB_SEL:
    case MIDPAR_EXPRTYPE_ARRAY_SUBSCR:
    case MIDPAR_EXPRTYPE_FUNC_CALL:
    case MIDPAR_EXPRTYPE_POSTFIX_INC:
    case MIDPAR_EXPRTYPE_POSTFIX_DEC:
    case MIDPAR_EXPRTYPE_TYPEID:
    case MIDPAR_EXPRTYPE_CONSTCAST:
    case MIDPAR_EXPRTYPE_DYNAMICCAST:
    case MIDPAR_EXPRTYPE_REINTERPRETCAST:
    case MIDPAR_EXPRTYPE_STATICCAST:
        flipped = 2;
        break;

    case MIDPAR_EXPRTYPE_SIZEOF:
    case MIDPAR_EXPRTYPE_PREFIX_INC:
    case MIDPAR_EXPRTYPE_PREFIX_DEC:
    case MIDPAR_EXPRTYPE_BITWISE_NOT:
    case MIDPAR_EXPRTYPE_LOGICAL_NOT:
    case MIDPAR_EXPRTYPE_UNARY_MINUS:
    case MIDPAR_EXPRTYPE_UNARY_PLUS:
    case MIDPAR_EXPRTYPE_REF:
    case MIDPAR_EXPRTYPE_DEREF:
    case MIDPAR_EXPRTYPE_NEW:
    case MIDPAR_EXPRTYPE_DELETE:
    case MIDPAR_EXPRTYPE_CAST:
        flipped = 3;
        break;

    case MIDPAR_EXPRTYPE_PTR_TO_MEMB_SEL:
    case MIDPAR_EXPRTYPE_PTR_TO_PTR_MEMB_SEL:
        flipped = 4;
        break;

    case MIDPAR_EXPRTYPE_MUL:
    case MIDPAR_EXPRTYPE_DIV:
    case MIDPAR_EXPRTYPE_MOD:
        flipped = 5;
        break;

    case MIDPAR_EXPRTYPE_ADD:
    case MIDPAR_EXPRTYPE_SUB:
        flipped = 6;
        break;

    case MIDPAR_EXPRTYPE_LEFT_SHIFT:
    case MIDPAR_EXPRTYPE_RIGHT_SHIFT:
        flipped = 7;
        break;

    case MIDPAR_EXPRTYPE_LT:
    case MIDPAR_EXPRTYPE_GT:
    case MIDPAR_EXPRTYPE_LTEQ:
    case MIDPAR_EXPRTYPE_GTEQ:
        flipped = 8;
        break;

    case MIDPAR_EXPRTYPE_EQ:
    case MIDPAR_EXPRTYPE_NEQ:
        flipped = 9;
        break;

    case MIDPAR_EXPRTYPE_BITWISE_AND:
        flipped = 10;
        break;

    case MIDPAR_EXPRTYPE_BITWISE_XOR:
        flipped = 11;
        break;

    case MIDPAR_EXPRTYPE_BITWISE_OR:
        flipped = 12;
        break;

    case MIDPAR_EXPRTYPE_LOGICAL_AND:
        flipped = 13;
        break;

    case MIDPAR_EXPRTYPE_LOGICAL_OR:
        flipped = 14;
        break;

    case MIDPAR_EXPRTYPE_CONDITIONAL:
    case MIDPAR_EXPRTYPE_ASSIGN:
    case MIDPAR_EXPRTYPE_MUL_ASSIGN:
    case MIDPAR_EXPRTYPE_DIV_ASSIGN:
    case MIDPAR_EXPRTYPE_MOD_ASSIGN:
    case MIDPAR_EXPRTYPE_ADD_ASSIGN:
    case MIDPAR_EXPRTYPE_SUB_ASSIGN:
    case MIDPAR_EXPRTYPE_LEFT_SHIFT_ASSIGN:
    case MIDPAR_EXPRTYPE_RIGHT_SHIFT_ASSIGN:
    case MIDPAR_EXPRTYPE_AND_ASSIGN:
    case MIDPAR_EXPRTYPE_XOR_ASSIGN:
    case MIDPAR_EXPRTYPE_OR_ASSIGN:
    case MIDPAR_EXPRTYPE_THROW:
        flipped = 15;
        break;

    case MIDPAR_EXPRTYPE_COMMA:
        flipped = 16;
        break;

    default:
        MID_CRASH("expr isn't an operator");
    }

    return 16 - flipped;
}

bool midsema_op_ltr_assoc(enum midpar_ExprType op)
{
    int32_t prec = midsema_op_precedence(op);
    return prec != 15 && prec != 13 && prec != 1;
}

bool midsema_expr_uses_args(enum midpar_ExprType type)
{
    return type == MIDPAR_EXPRTYPE_INIT_LIST ||
           type == MIDPAR_EXPRTYPE_AGGR_INIT ||
           type == MIDPAR_EXPRTYPE_FUNCTIONAL_CAST ||
           type == MIDPAR_EXPRTYPE_IMPLICIT_CTOR_CALL;
}

bool midsema_expr_uses_val(enum midpar_ExprType type)
{
    return midsema_is_lit(type) || type == MIDPAR_EXPRTYPE_CONST_FOLD;
}

bool midsema_expr_uses_extra_node(enum midpar_ExprType type)
{
    return type == MIDPAR_EXPRTYPE_SPECIAL_MEMB_FUNC_PARAM_FIELD;
}

bool midsema_is_cast(enum midpar_ExprType type)
{
    return type == MIDPAR_EXPRTYPE_IMPLICIT_CAST ||
           type == MIDPAR_EXPRTYPE_FUNCTIONAL_CAST ||
           type == MIDPAR_EXPRTYPE_CONSTCAST ||
           type == MIDPAR_EXPRTYPE_DYNAMICCAST ||
           type == MIDPAR_EXPRTYPE_REINTERPRETCAST ||
           type == MIDPAR_EXPRTYPE_STATICCAST ||
           type == MIDPAR_EXPRTYPE_C_STYLE_CAST;
}

// creates a new expr node with src as its parent.
// the new node is a shallow copy of src.
static struct midpar_Expr *insert_new_expr(struct midpar_Expr *src,
                                           struct midpar_Allocators *allocs)
{
    struct midpar_ASTNode *src_node = MIDPAR_GET_NODE(src);

    struct midpar_ASTNode *child;
    midgen_bumpmalloc(&allocs->ast, &child);
    *child = *src_node;
    child->parent = src_node;

    return &child->expr;
}

void midsema_add_implicit_cast(const struct midpar_Type *dest,
                               struct midpar_Expr *src,
                               struct midpar_FuncDecl *conv,
                               enum midsema_TypeConvRank rank,
                               const struct midsema_Scope *scope,
                               struct midpar_Allocators *allocs)
{
    assert(rank != MIDSEMA_TYPE_CONV_EXACT_MATCH);
    // if a conv function is passed then this has to be a user defined
    // conversion, and vice versa
    assert((conv != nullptr) ==
           (rank == MIDSEMA_TYPE_CONV_USER_DEFINED_CONVERSION));

    enum midpar_ExprValueType val_cat =
        rank == MIDSEMA_TYPE_CONV_REF_ALMOST_EXACT_MATCH
            ? MIDPAR_EXPRVALUE_LVALUE
            : MIDPAR_EXPRVALUE_PRVALUE;

    if (conv && !midsema_func_is_ctor(conv))
        val_cat = midsema_func_ret_val_cat(conv);

    bool preserve_quals = rank == MIDSEMA_TYPE_CONV_REF_ALMOST_EXACT_MATCH;

    struct midpar_Expr *child = insert_new_expr(src, allocs);

    MIDPAR_GET_IS_IMPLICIT(src) = true;
    *src = (struct midpar_Expr){.info.child = child,
                                .node = MIDPAR_GET_NODE(conv),
                                .ret = preserve_quals
                                           ? midpar_copy_type(dest)
                                           : midsema_cvref_unqualify_type(dest),
                                .type = MIDPAR_EXPRTYPE_IMPLICIT_CAST,
                                .valtype = val_cat,
                                .conv_rank = rank,
                                .typechecked = true};

    if (midsema_is_root_of_expr_tree(src))
        midsema_const_fold_expr(src, scope, true);
}

void midsema_add_implicit_ctor_call(struct midpar_Expr *src,
                                    struct midpar_FuncDecl *ctor,
                                    const struct midsema_Scope *scope,
                                    struct midpar_Allocators *allocs)
{
    assert(ctor);

    struct midpar_ASTNode *src_node = MIDPAR_GET_NODE(src);

    struct midpar_Expr *child = insert_new_expr(src, allocs);

    src_node->is_implicit = true;
    *src = (struct midpar_Expr){.node = MIDPAR_GET_NODE(ctor),
                                .ret = midpar_copy_type(&ctor->ret),
                                .type = MIDPAR_EXPRTYPE_IMPLICIT_CTOR_CALL,
                                .valtype = MIDPAR_EXPRVALUE_PRVALUE,
                                .typechecked = true};
    midgen_dynpush(&src->info.args, child);

    if (midsema_is_root_of_expr_tree(src))
        midsema_const_fold_expr(src, scope, true);
}

void midsema_init_list_to_implicit_ctor_call(struct midpar_FuncDecl *ctor,
                                             struct midpar_Expr *src,
                                             const struct midsema_Scope *scope)
{
    assert(ctor);
    assert(src->type == MIDPAR_EXPRTYPE_INIT_LIST);

    struct midpar_Expr call = {.info.args = src->info.args,
                               .node = MIDPAR_GET_NODE(ctor),
                               .ret = midpar_copy_type(&ctor->ret),
                               .type = MIDPAR_EXPRTYPE_IMPLICIT_CTOR_CALL,
                               .valtype = MIDPAR_EXPRVALUE_PRVALUE,
                               .typechecked = true};
    *src = call;
    MIDPAR_GET_IS_IMPLICIT(src) = true;

    if (midsema_is_root_of_expr_tree(src))
        midsema_const_fold_expr(src, scope, true);
}

void midsema_add_this_memb_sel(struct midpar_Expr *field,
                               struct midsema_Scope *scope,
                               struct midpar_Allocators *allocs)
{
    struct midpar_Expr *const memb_sel = field;
    field = insert_new_expr(memb_sel, allocs);

    MIDPAR_GET_IS_IMPLICIT(memb_sel) = true;
    *memb_sel = (struct midpar_Expr){.type = MIDPAR_EXPRTYPE_PTR_MEMB_SEL};

    struct midpar_Expr *this = midpar_create_expr_node(
        MIDPAR_GET_NODE(memb_sel), MIDPAR_GET_START(field), allocs);
    MIDPAR_GET_IS_IMPLICIT(this) = true;
    *this = (struct midpar_Expr){.type = MIDPAR_EXPRTYPE_THIS};

    memb_sel->info.bin.lhs = this;
    memb_sel->info.bin.rhs = field;

    struct mid_DiagVec diags_mask = {};

    midsema_typecheck_expr(memb_sel, scope, allocs, &diags_mask);

    assert(diags_mask.len == 0);
    midgen_dyndeinit(&diags_mask, middiag_deinit);
}

bool midsema_is_root_of_expr_tree(const struct midpar_Expr *self)
{
    struct midpar_ASTNode *parent = MIDPAR_GET_PARENT(self);
    return !parent || parent->type != MIDPAR_ASTNODETYPE_EXPR;
}

bool midsema_is_null_pointer_constant(const struct midpar_Expr *expr)
{
    if (expr->valtype == MIDPAR_EXPRVALUE_PRVALUE &&
        midsema_type_is_nullptr_t(&expr->ret)) {
        return true;
    } else if (expr->type == MIDPAR_EXPRTYPE_INT_LIT &&
               midint_is_zero(&midlit_v(&expr->info.val)->i)) {
        return true;
    }

    return false;
}

bool midsema_lambda_captures_this(const struct midpar_ExprLambda *self)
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
midsema_lambda_parent(const struct midpar_ExprLambda *self)
{
    assert(self->param_scope);
    return self->param_scope->parent;
}
