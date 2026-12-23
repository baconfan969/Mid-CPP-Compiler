#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum midsema_StorageDuration {
    MIDSEMA_STORAGE_CLASS_AUTO,
    MIDSEMA_STORAGE_CLASS_STATIC,
    MIDSEMA_STORAGE_CLASS_THREAD_LOCAL,
    MIDSEMA_STORAGE_CLASS_DYNAMIC,
};

#ifdef __cplusplus
}
#endif
