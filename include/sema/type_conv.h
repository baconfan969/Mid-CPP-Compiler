#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// ordered from worst to best
enum midsema_TypeConvRank {
    MIDSEMA_TYPE_CONV_FAILURE,
    MIDSEMA_TYPE_CONV_USER_DEFINED_CONVERSION,
    MIDSEMA_TYPE_CONV_CONVERSION,
    MIDSEMA_TYPE_CONV_PROMOTION,
    MIDSEMA_TYPE_CONV_ALMOST_EXACT_MATCH,     // very minor adjustments like
                                              // array decay
    MIDSEMA_TYPE_CONV_REF_ALMOST_EXACT_MATCH, // minor differences in qualifiers
    MIDSEMA_TYPE_CONV_EXACT_MATCH,
};

const char *midsema_type_conv_rank_to_str(enum midsema_TypeConvRank rank);

#ifdef __cplusplus
}
#endif
