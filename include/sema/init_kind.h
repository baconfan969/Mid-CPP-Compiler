#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum midsema_InitKind {
    MIDSEMA_INIT_ERROR,
    MIDSEMA_INIT_DEFAULT_INIT,
    MIDSEMA_INIT_VALUE_INIT,
    MIDSEMA_INIT_COPY_VALUE_INIT,
    MIDSEMA_INIT_COPY_INIT,
    MIDSEMA_INIT_DIRECT_INIT,
    MIDSEMA_INIT_DIRECT_LIST_INIT,
    MIDSEMA_INIT_COPY_DIRECT_LIST_INIT,
    MIDSEMA_INIT_AGGREGATE_INIT,
    MIDSEMA_INIT_COPY_AGGREGATE_INIT,
    MIDSEMA_INIT_REF_COPY_INIT,
    MIDSEMA_INIT_REF_DIRECT_INIT,
    MIDSEMA_INIT_REF_DIRECT_LIST_INIT,
    MIDSEMA_INIT_REF_COPY_DIRECT_LIST_INIT,
    MIDSEMA_INIT_ARRAY_INIT, // uses an array to init another array
};

const char *midsema_init_kind_to_str(enum midsema_InitKind kind);
// converts the enum to a more natural string
const char *midsema_init_kind_to_pretty_str(enum midsema_InitKind kind);

#ifdef __cplusplus
}
#endif
