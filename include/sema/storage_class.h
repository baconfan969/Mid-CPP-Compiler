#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum midsema_StorageClass {
    MIDSEMA_STORAGE_CLASS_AUTO,
    MIDSEMA_STORAGE_CLASS_STATIC,
    MIDSEMA_STORAGE_CLASS_EXTERN,
    MIDSEMA_STORAGE_CLASS_THREAD_LOCAL,
};

#ifdef __cplusplus
}
#endif
