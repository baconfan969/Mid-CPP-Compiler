#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum midsema_InitKind {
    MIDSEMA_INIT_ERROR,
    MIDSEMA_INIT_DEFAULT_INIT,
    MIDSEMA_INIT_ZERO_INIT,
    MIDSEMA_INIT_VALUE_INIT,
    MIDSEMA_INIT_COPY_INIT,
    MIDSEMA_INIT_DIRECT_INIT,
    MIDSEMA_INIT_LIST_INIT,
    MIDSEMA_INIT_AGGREGATE_INIT,
    MIDSEMA_INIT_REFERENCE_INIT,
};

#ifdef __cplusplus
}
#endif
