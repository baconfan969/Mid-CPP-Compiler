#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum midsema_StorageDuration {
    MIDSEMA_STORAGE_DURATION_AUTO,
    MIDSEMA_STORAGE_DURATION_STATIC,
    MIDSEMA_STORAGE_DURATION_THREAD_LOCAL,
    MIDSEMA_STORAGE_DURATION_DYNAMIC,
};

#ifdef __cplusplus
}
#endif
