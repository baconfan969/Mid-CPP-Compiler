#include "ast/expr_kind.h"

const char *midast_expr_kind_to_str(enum midast_ExprKind type)
{
    switch (type) {
    case MIDAST_EXPR_INVALID:
        return "INVALID";

    case MIDAST_EXPR_NUMLIT_START:
        return "NUMLIT_START";

    case MIDAST_EXPR_CHAR_LIT:
        return "CHAR_LIT";

    case MIDAST_EXPR_WCHAR_LIT:
        return "WCHAR_LIT";

    case MIDAST_EXPR_CHAR16_LIT:
        return "CHAR16_LIT";

    case MIDAST_EXPR_CHAR32_LIT:
        return "CHAR32_LIT";

    case MIDAST_EXPR_STRING_LIT:
        return "STRING_LIT";

    case MIDAST_EXPR_WSTRING_LIT:
        return "WSTRING_LIT";

    case MIDAST_EXPR_STRING16_LIT:
        return "STRING16_LIT";

    case MIDAST_EXPR_STRING32_LIT:
        return "STRING32_LIT";

    case MIDAST_EXPR_INT_LIT:
        return "INT_LIT";

    case MIDAST_EXPR_UINT_LIT:
        return "UINT_LIT";

    case MIDAST_EXPR_LONG_LIT:
        return "LONG_INT";

    case MIDAST_EXPR_ULONG_LIT:
        return "ULONG_INT";

    case MIDAST_EXPR_LONGLONG_LIT:
        return "LONGLONG_INT";

    case MIDAST_EXPR_ULONGLONG_LIT:
        return "ULONGLONG_INT";

    case MIDAST_EXPR_FLTLIT_START:
        return "FLTLIT_START";

    case MIDAST_EXPR_FLOAT_LIT:
        return "FLOAT_LIT";

    case MIDAST_EXPR_DOUBLE_LIT:
        return "DOUBLE_LIT";

    case MIDAST_EXPR_LONGDOUBLE_LIT:
        return "LONGDOUBLE_LIT";

    case MIDAST_EXPR_FLTLIT_END:
        return "FLTLIT_END";

    case MIDAST_EXPR_BOOL_LIT:
        return "BOOL_LIT";

    case MIDAST_EXPR_NULLPTR_LIT:
        return "NULLPTR_LIT";

    case MIDAST_EXPR_NUMLIT_END:
        return "NUMLIT_END";

    case MIDAST_EXPR_CONST_FOLD:
        return "CONST_FOLD";

    case MIDAST_EXPR_IDENTIFIER:
        return "IDENTIFIER";

    case MIDAST_EXPR_THIS:
        return "THIS";

    case MIDAST_EXPR_TERNARY_OP_START:
        return "TERNARY_OP_START";

    case MIDAST_EXPR_CONDITIONAL:
        return "CONDITIONAL";

    case MIDAST_EXPR_TERNARY_OP_END:
        return "TERNARY_OP_END";

    case MIDAST_EXPR_BIN_OP_START:
        return "BIN_OP_START";

    case MIDAST_EXPR_BIN_SCOPE_RES:
        return "BIN_SCOPE_RES";

    case MIDAST_EXPR_MEMB_SEL:
        return "MEMB_SEL";

    case MIDAST_EXPR_PTR_MEMB_SEL:
        return "PTR_MEMB_SEL";

    case MIDAST_EXPR_ARRAY_SUBSCR:
        return "ARRAY_SUBSCR";

    case MIDAST_EXPR_NEW_ARR:
        return "NEW_ARR";

    case MIDAST_EXPR_DELETE_ARR:
        return "DELETE_ARR";

    case MIDAST_EXPR_PTR_TO_MEMB_SEL:
        return "PTR_TO_MEMB_SEL";

    case MIDAST_EXPR_PTR_TO_PTR_MEMB_SEL:
        return "PTR_TO_PTR_MEMB_SEL";

    case MIDAST_EXPR_MUL:
        return "MUL";

    case MIDAST_EXPR_DIV:
        return "DIV";

    case MIDAST_EXPR_MOD:
        return "MOD";

    case MIDAST_EXPR_ADD:
        return "ADD";

    case MIDAST_EXPR_SUB:
        return "SUB";

    case MIDAST_EXPR_LEFT_SHIFT:
        return "LEFT_SHIFT";

    case MIDAST_EXPR_RIGHT_SHIFT:
        return "RIGHT_SHIFT";

    case MIDAST_EXPR_LT:
        return "LT";

    case MIDAST_EXPR_GT:
        return "GT";

    case MIDAST_EXPR_LTEQ:
        return "LTEQ";

    case MIDAST_EXPR_GTEQ:
        return "GTEQ";

    case MIDAST_EXPR_EQ:
        return "EQ";

    case MIDAST_EXPR_NEQ:
        return "NEQ";

    case MIDAST_EXPR_BITWISE_AND:
        return "BITWISE_AND";

    case MIDAST_EXPR_BITWISE_XOR:
        return "BITWISE_XOR";

    case MIDAST_EXPR_BITWISE_OR:
        return "BITWISE_OR";

    case MIDAST_EXPR_LOGICAL_AND:
        return "LOGICAL_AND";

    case MIDAST_EXPR_LOGICAL_OR:
        return "LOGICAL_OR";

    case MIDAST_EXPR_ASSIGN:
        return "ASSIGN";

    case MIDAST_EXPR_MUL_ASSIGN:
        return "MUL_ASSIGN";

    case MIDAST_EXPR_DIV_ASSIGN:
        return "DIV_ASSIGN";

    case MIDAST_EXPR_MOD_ASSIGN:
        return "MOD_ASSIGN";

    case MIDAST_EXPR_ADD_ASSIGN:
        return "ADD_ASSIGN";

    case MIDAST_EXPR_SUB_ASSIGN:
        return "SUB_ASSIGN";

    case MIDAST_EXPR_LEFT_SHIFT_ASSIGN:
        return "LEFT_SHIFT_ASSIGN";

    case MIDAST_EXPR_RIGHT_SHIFT_ASSIGN:
        return "RIGHT_SHIFT_ASSIGN";

    case MIDAST_EXPR_AND_ASSIGN:
        return "AND_ASSIGN";

    case MIDAST_EXPR_OR_ASSIGN:
        return "OR_ASSIGN";

    case MIDAST_EXPR_XOR_ASSIGN:
        return "XOR_ASSIGN";

    case MIDAST_EXPR_COMMA:
        return "COMMA";

    case MIDAST_EXPR_BIN_OP_END:
        return "BINOP_END";

    case MIDAST_EXPR_UNARY_OP_START:
        return "UNARYOP_START";

    case MIDAST_EXPR_IMPLICIT_CAST:
        return "IMPLICIT_CAST";

    case MIDAST_EXPR_UNARY_SCOPE_RES:
        return "UNARY_SCOPE_RES";

    case MIDAST_EXPR_FUNC_CALL:
        return "FUNC_CALL";

    case MIDAST_EXPR_FUNCTIONAL_CAST:
        return "FUNCTIONAL_CAST";

    case MIDAST_EXPR_TYPE_CAST_OVERLOAD:
        return "TYPE_CAST_OVERLOAD";

    case MIDAST_EXPR_POSTFIX_INC:
        return "POSTFIX_INC";

    case MIDAST_EXPR_POSTFIX_DEC:
        return "POSTFIX_DEC";

    case MIDAST_EXPR_TYPEID:
        return "TYPEID";

    case MIDAST_EXPR_CONSTCAST:
        return "CONSTCAST";

    case MIDAST_EXPR_DYNAMICCAST:
        return "DYNAMICCAST";

    case MIDAST_EXPR_REINTERPRETCAST:
        return "REINTERPRETCAST";

    case MIDAST_EXPR_STATICCAST:
        return "STATICCAST";

    case MIDAST_EXPR_SIZEOF:
        return "SIZEOF";

    case MIDAST_EXPR_PREFIX_INC:
        return "PREFIX_INC";

    case MIDAST_EXPR_PREFIX_DEC:
        return "PREFIX_DEC";

    case MIDAST_EXPR_BITWISE_NOT:
        return "BITWISE_NOT";

    case MIDAST_EXPR_LOGICAL_NOT:
        return "LOGICAL_NOT";

    case MIDAST_EXPR_C_STYLE_CAST:
        return "C_STYLE_CAST";

    case MIDAST_EXPR_UNARY_PLUS:
        return "UNARY_PLUS";

    case MIDAST_EXPR_UNARY_MINUS:
        return "UNARY_MINUS";

    case MIDAST_EXPR_DEREF:
        return "DEREF";

    case MIDAST_EXPR_REF:
        return "REF";

    case MIDAST_EXPR_NEW:
        return "NEW";

    case MIDAST_EXPR_DELETE:
        return "DELETE";

    case MIDAST_EXPR_CAST:
        return "CAST";

    case MIDAST_EXPR_THROW:
        return "THROW";

    case MIDAST_EXPR_UNARY_OP_END:
        return "UNARYOP_END";

    case MIDAST_EXPR_MISC_OP_START:
        return "MISC_OP_START";

    case MIDAST_EXPR_MISC_OP_END:
        return "MISC_OP_END";

    case MIDAST_EXPR_INIT_LIST:
        return "INIT_LIST";

    case MIDAST_EXPR_IMPLICIT_CTOR_CALL:
        return "IMPLICIT_CTOR_CALL";

    case MIDAST_EXPR_AGGR_INIT:
        return "AGGR_INIT";

    case MIDAST_EXPR_SPECIAL_MEMB_FUNC_PARAM_FIELD:
        return "SPECIAL_MEMB_FUNC_PARAM_FIELD";

    case MIDAST_EXPR_LAMBDA:
        return "LAMBDA";
    }
}
