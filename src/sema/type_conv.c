#include "sema/type_conv.h"

const char *midsema_type_conv_rank_to_str(enum midsema_TypeConvRank rank)
{
    switch (rank) {
    case MIDSEMA_TYPE_CONV_FAILURE:
        return "FAILURE";

    case MIDSEMA_TYPE_CONV_USER_DEFINED_CONVERSION:
        return "USER_DEFINED_CONVERSION";

    case MIDSEMA_TYPE_CONV_CONVERSION:
        return "CONVERSION";

    case MIDSEMA_TYPE_CONV_PROMOTION:
        return "PROMOTION";

    case MIDSEMA_TYPE_CONV_ALMOST_EXACT_MATCH:
        return "ALMOST_EXACT_MATCH";

    case MIDSEMA_TYPE_CONV_REF_ALMOST_EXACT_MATCH:
        return "REF_ALMOST_EXACT_MATCH";

    case MIDSEMA_TYPE_CONV_EXACT_MATCH:
        return "EXACT_MATCH";
    }
}
