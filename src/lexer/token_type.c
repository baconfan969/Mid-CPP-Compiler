#include "lexer/token_type.h"

const char *midlex_tok_type_to_str(enum midlex_TokenType type)
{
    switch (type) {
    case MIDLEX_TOKENTYPE_END:
        return "END";

    case MIDLEX_TOKENTYPE_TERNARYOP_START:
        return "TERNARYOP_START";

    case MIDLEX_TOKENTYPE_CONDITIONAL:
        return "CONDITIONAL";

    case MIDLEX_TOKENTYPE_TERNARYOP_END:
        return "TERNARYOP_END";

    case MIDLEX_TOKENTYPE_BINOP_START:
        return "BINOP_START";

    case MIDLEX_TOKENTYPE_SCOPE_RES:
        return "SCOPE_RES";

    case MIDLEX_TOKENTYPE_MEMB_SEL:
        return "MEMB_SEL";

    case MIDLEX_TOKENTYPE_PTR_MEMB_SEL:
        return "PTR_MEMB_SEL";

    case MIDLEX_TOKENTYPE_PTR_TO_MEMB_SEL:
        return "PTR_TO_MEMB_SEL";

    case MIDLEX_TOKENTYPE_PTR_TO_PTR_MEMB_SEL:
        return "PTR_TO_PTR_MEMB_SEL";

    case MIDLEX_TOKENTYPE_MUL:
        return "MUL";

    case MIDLEX_TOKENTYPE_DIV:
        return "DIV";

    case MIDLEX_TOKENTYPE_MOD:
        return "MOD";

    case MIDLEX_TOKENTYPE_ADD:
        return "ADD";

    case MIDLEX_TOKENTYPE_SUB:
        return "SUB";

    case MIDLEX_TOKENTYPE_LEFT_SHIFT:
        return "LEFT_SHIFT";

    case MIDLEX_TOKENTYPE_RIGHT_SHIFT:
        return "RIGHT_SHIFT";

    case MIDLEX_TOKENTYPE_LT:
        return "LESS_THAN";

    case MIDLEX_TOKENTYPE_GT:
        return "GREATER_THAN";

    case MIDLEX_TOKENTYPE_LTEQ:
        return "LESS_THAN_OR_EQUAL";

    case MIDLEX_TOKENTYPE_GTEQ:
        return "GREATER_THAN_OR_EQUAL";

    case MIDLEX_TOKENTYPE_EQ:
        return "EQUAL";

    case MIDLEX_TOKENTYPE_NEQ:
        return "NOT_EQUAL";

    case MIDLEX_TOKENTYPE_BITWISE_AND:
        return "BITWISE_AND";

    case MIDLEX_TOKENTYPE_BITWISE_XOR:
        return "BITWISE_XOR";

    case MIDLEX_TOKENTYPE_BITWISE_OR:
        return "BITWISE_OR";

    case MIDLEX_TOKENTYPE_LOGICAL_AND:
        return "LOGICAL_AND";

    case MIDLEX_TOKENTYPE_LOGICAL_OR:
        return "LOGICAL_OR";

    case MIDLEX_TOKENTYPE_ASSIGN:
        return "ASSIGN";

    case MIDLEX_TOKENTYPE_MUL_ASSIGN:
        return "MUL_ASSIGN";

    case MIDLEX_TOKENTYPE_DIV_ASSIGN:
        return "DIV_ASSIGN";

    case MIDLEX_TOKENTYPE_MOD_ASSIGN:
        return "MOD_ASSIGN";

    case MIDLEX_TOKENTYPE_ADD_ASSIGN:
        return "ADD_ASSIGN";

    case MIDLEX_TOKENTYPE_SUB_ASSIGN:
        return "DIV_ASSIGN";

    case MIDLEX_TOKENTYPE_LEFT_SHIFT_ASSIGN:
        return "LEFT_SHIFT_ASSIGN";

    case MIDLEX_TOKENTYPE_RIGHT_SHIFT_ASSIGN:
        return "RIGHT_SHIFT_ASSIGN";

    case MIDLEX_TOKENTYPE_AND_ASSIGN:
        return "AND_ASSIGN";

    case MIDLEX_TOKENTYPE_XOR_ASSIGN:
        return "XOR_ASSIGN";

    case MIDLEX_TOKENTYPE_OR_ASSIGN:
        return "OR_ASSIGN";

    case MIDLEX_TOKENTYPE_COMMA:
        return "COMMA";

    case MIDLEX_TOKENTYPE_BINOP_END:
        return "BINOP_END";

    case MIDLEX_TOKENTYPE_UNARYOP_START:
        return "UNARYOP_START";

    case MIDLEX_TOKENTYPE_INC:
        return "INCREMENT";

    case MIDLEX_TOKENTYPE_DEC:
        return "DECREMENT";

    case MIDLEX_TOKENTYPE_TYPEID:
        return "TYPEID";

    case MIDLEX_TOKENTYPE_CONSTCAST:
        return "CONST_CAST";

    case MIDLEX_TOKENTYPE_DYNAMICCAST:
        return "DYNAMIC_CAST";

    case MIDLEX_TOKENTYPE_REINTERPRETCAST:
        return "REINTERPRET_CAST";

    case MIDLEX_TOKENTYPE_STATICCAST:
        return "STATIC_CAST";

    case MIDLEX_TOKENTYPE_SIZEOF:
        return "SIZEOF";

    case MIDLEX_TOKENTYPE_BITWISE_NOT:
        return "BITWISE_NOT";

    case MIDLEX_TOKENTYPE_LOGICAL_NOT:
        return "LOGICAL_NOT";

    case MIDLEX_TOKENTYPE_NEW:
        return "NEW";

    case MIDLEX_TOKENTYPE_DELETE:
        return "DELETE";

    case MIDLEX_TOKENTYPE_THROW:
        return "THROW";

    case MIDLEX_TOKENTYPE_UNARYOP_END:
        return "UNARYOP_END";

    case MIDLEX_TOKENTYPE_NUMLIT_START:
        return "NUMLIT_START";

    case MIDLEX_TOKENTYPE_CHAR_LIT:
        return "CHAR_LIT";

    case MIDLEX_TOKENTYPE_WCHAR_LIT:
        return "WCHAR_LIT";

    case MIDLEX_TOKENTYPE_CHAR16_LIT:
        return "CHAR16_LIT";

    case MIDLEX_TOKENTYPE_CHAR32_LIT:
        return "CHAR32_LIT";

    case MIDLEX_TOKENTYPE_INT_LIT:
        return "INT_LIT";

    case MIDLEX_TOKENTYPE_UINT_LIT:
        return "UINT_LIT";

    case MIDLEX_TOKENTYPE_LONG_LIT:
        return "LONG_LIT";

    case MIDLEX_TOKENTYPE_ULONG_LIT:
        return "ULONG_LIT";

    case MIDLEX_TOKENTYPE_LONGLONG_LIT:
        return "LONGLONG_LIT";

    case MIDLEX_TOKENTYPE_ULONGLONG_LIT:
        return "ULONGLONG_LIT";

    case MIDLEX_TOKENTYPE_FLTLIT_START:
        return "FLTLIT_START";

    case MIDLEX_TOKENTYPE_FLOAT_LIT:
        return "FLOAT_LIT";

    case MIDLEX_TOKENTYPE_DOUBLE_LIT:
        return "DOUBLE_LIT";

    case MIDLEX_TOKENTYPE_LONGDOUBLE_LIT:
        return "LONGDOUBLE_LIT";

    case MIDLEX_TOKENTYPE_FLTLIT_END:
        return "FLTLIT_END";

    case MIDLEX_TOKENTYPE_BOOL_LIT:
        return "BOOL_LIT";

    case MIDLEX_TOKENTYPE_NULLPTR_LIT:
        return "NULLPTR_LIT";

    case MIDLEX_TOKENTYPE_NUMLIT_END:
        return "NUMLIT_END";

    case MIDLEX_TOKENTYPE_STRLIT_START:
        return "STRLIT_START";

    case MIDLEX_TOKENTYPE_STRING_LIT:
        return "STRING_LIT";

    case MIDLEX_TOKENTYPE_WSTRING_LIT:
        return "WSTRING_LIT";

    case MIDLEX_TOKENTYPE_STRING16_LIT:
        return "STRING16_LIT";

    case MIDLEX_TOKENTYPE_STRING32_LIT:
        return "STRING32_LIT";

    case MIDLEX_TOKENTYPE_STRLIT_END:
        return "STRLIT_END";

    case MIDLEX_TOKENTYPE_L_PAREN:
        return "L_PAREN";

    case MIDLEX_TOKENTYPE_R_PAREN:
        return "R_PAREN";

    case MIDLEX_TOKENTYPE_L_SQBRACKET:
        return "L_SQUARE_BRACKET";

    case MIDLEX_TOKENTYPE_R_SQBRACKET:
        return "R_SQUARE_BRACKET";

    case MIDLEX_TOKENTYPE_L_CURLY:
        return "L_CURLY";

    case MIDLEX_TOKENTYPE_R_CURLY:
        return "R_CURLY";

    case MIDLEX_TOKENTYPE_COLON:
        return "COLON";

    case MIDLEX_TOKENTYPE_SEMICOLON:
        return "SEMICOLON";

    case MIDLEX_TOKENTYPE_ELLIPSIS:
        return "ELLIPSIS";

    case MIDLEX_TOKENTYPE_IDENTIFIER:
        return "IDENTIFIER";

    case MIDLEX_TOKENTYPE_THIS:
        return "THIS";

    case MIDLEX_TOKENTYPE_NAMESPACE:
        return "NAMESPACE";

    case MIDLEX_TOKENTYPE_RETURN:
        return "RETURN";

    case MIDLEX_TOKENTYPE_TYPESPEC_START:
        return "TYPESPEC_START";

    case MIDLEX_TOKENTYPE_VOID:
        return "VOID";

    case MIDLEX_TOKENTYPE_CHAR:
        return "CHAR";

    case MIDLEX_TOKENTYPE_WCHAR:
        return "WCHAR";

    case MIDLEX_TOKENTYPE_CHAR16:
        return "CHAR16";

    case MIDLEX_TOKENTYPE_CHAR32:
        return "CHAR32";

    case MIDLEX_TOKENTYPE_BOOL:
        return "BOOL";

    case MIDLEX_TOKENTYPE_INT:
        return "INT";

    case MIDLEX_TOKENTYPE_FLOAT:
        return "FLOAT";

    case MIDLEX_TOKENTYPE_DOUBLE:
        return "DOUBLE";

    case MIDLEX_TOKENTYPE_STRUCT:
        return "STRUCT";

    case MIDLEX_TOKENTYPE_CLASS:
        return "CLASS";

    case MIDLEX_TOKENTYPE_UNION:
        return "UNION";

    case MIDLEX_TOKENTYPE_ENUM:
        return "ENUM";

    case MIDLEX_TOKENTYPE_AUTO:
        return "AUTO";

    case MIDLEX_TOKENTYPE_TYPESPEC_END:
        return "TYPESPEC_END";

    case MIDLEX_TOKENTYPE_TYPEMOD_START:
        return "TYPEMOD_START";

    case MIDLEX_TOKENTYPE_SHORT:
        return "SHORT";

    case MIDLEX_TOKENTYPE_LONG:
        return "LONG";

    case MIDLEX_TOKENTYPE_SIGNED:
        return "SIGNED";

    case MIDLEX_TOKENTYPE_UNSIGNED:
        return "UNSIGNED";

    case MIDLEX_TOKENTYPE_TYPEMOD_END:
        return "TYPEMOD_END";

    case MIDLEX_TOKENTYPE_TYPESTORQUAL_START:
        return "TYPESTORQUAL_START";

    case MIDLEX_TOKENTYPE_STATIC:
        return "STATIC";

    case MIDLEX_TOKENTYPE_CONSTEXPR:
        return "CONSTEXPR";

    case MIDLEX_TOKENTYPE_TYPEDEF:
        return "TYPEDEF";

    case MIDLEX_TOKENTYPE_TYPESTORQUAL_END:
        return "TYPESTORQUAL_END";

    case MIDLEX_TOKENTYPE_TYPEDATAQUAL_START:
        return "TYPEDATAQUAL_START";

    case MIDLEX_TOKENTYPE_CONST:
        return "CONST";

    case MIDLEX_TOKENTYPE_VOLATILE:
        return "VOLATILE";

    case MIDLEX_TOKENTYPE_TYPEDATAQUAL_END:
        return "TYPEDATAQUAL_END";

    case MIDLEX_TOKENTYPE_NOEXCEPT:
        return "NOEXCEPT";

    case MIDLEX_TOKENTYPE_FINAL:
        return "FINAL";

    case MIDLEX_TOKENTYPE_OVERRIDE:
        return "OVERRIDE";

    case MIDLEX_TOKENTYPE_EXPLICIT:
        return "EXPLICIT";

    case MIDLEX_TOKENTYPE_OPERATOR:
        return "OPERATOR";

    case MIDLEX_TOKENTYPE_TEMPLATE:
        return "TEMPLATE";

    case MIDLEX_TOKENTYPE_TYPENAME:
        return "TYPENAME";

    case MIDLEX_TOKENTYPE_DEFAULT:
        return "DEFAULT";

    case MIDLEX_TOKENTYPE_ACCESSSPEC_START:
        return "ACCESSSPEC_START";

    case MIDLEX_TOKENTYPE_PUBLIC:
        return "PUBLIC";

    case MIDLEX_TOKENTYPE_PRIVATE:
        return "PRIVATE";

    case MIDLEX_TOKENTYPE_PROTECTED:
        return "PROTECTED";

    case MIDLEX_TOKENTYPE_ACCESSSPEC_END:
        return "ACCESSSPEC_END";
    }
}
