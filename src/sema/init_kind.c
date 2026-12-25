#include "sema/init_kind.h"

const char *midsema_init_kind_to_str(enum midsema_InitKind kind)
{
    switch (kind) {
    case MIDSEMA_INIT_ERROR:
        return "ERROR";

    case MIDSEMA_INIT_DEFAULT_INIT:
        return "DEFAULT";

    case MIDSEMA_INIT_VALUE_INIT:
        return "VALUE";

    case MIDSEMA_INIT_COPY_VALUE_INIT:
        return "COPY_VALUE";

    case MIDSEMA_INIT_COPY_INIT:
        return "COPY";

    case MIDSEMA_INIT_DIRECT_INIT:
        return "DIRECT";

    case MIDSEMA_INIT_DIRECT_LIST_INIT:
        return "DIRECT_LIST";

    case MIDSEMA_INIT_COPY_DIRECT_LIST_INIT:
        return "COPY_DIRECT_LIST";

    case MIDSEMA_INIT_AGGREGATE_INIT:
        return "AGGREGATE";

    case MIDSEMA_INIT_COPY_AGGREGATE_INIT:
        return "COPY_AGGREGATE";

    case MIDSEMA_INIT_REF_COPY_INIT:
        return "REF_COPY";

    case MIDSEMA_INIT_REF_DIRECT_INIT:
        return "REF_DIRECT";

    case MIDSEMA_INIT_REF_DIRECT_LIST_INIT:
        return "REF_DIRECT_LIST";

    case MIDSEMA_INIT_REF_COPY_DIRECT_LIST_INIT:
        return "REF_COPY_DIRECT_LIST";

    case MIDSEMA_INIT_ARRAY_INIT:
        return "ARRAY_INIT";
    }
}

const char *midsema_init_kind_to_pretty_str(enum midsema_InitKind kind)
{
    switch (kind) {
    case MIDSEMA_INIT_ERROR:
        return "erroneous";

    case MIDSEMA_INIT_DEFAULT_INIT:
        return "default";

    case MIDSEMA_INIT_VALUE_INIT:
        return "value";

    case MIDSEMA_INIT_COPY_VALUE_INIT:
        return "empty copy-list";

    case MIDSEMA_INIT_COPY_INIT:
        return "copy";

    case MIDSEMA_INIT_DIRECT_INIT:
        return "direct";

    case MIDSEMA_INIT_DIRECT_LIST_INIT:
        return "direct-list";

    case MIDSEMA_INIT_COPY_DIRECT_LIST_INIT:
        return "copy-list";

    case MIDSEMA_INIT_AGGREGATE_INIT:
        return "aggregate";

    case MIDSEMA_INIT_COPY_AGGREGATE_INIT:
        return "aggregate copy-list";

    case MIDSEMA_INIT_REF_COPY_INIT:
        return "reference copy";

    case MIDSEMA_INIT_REF_DIRECT_INIT:
        return "reference direct";

    case MIDSEMA_INIT_REF_DIRECT_LIST_INIT:
        return "reference direct-list";

    case MIDSEMA_INIT_REF_COPY_DIRECT_LIST_INIT:
        return "reference copy-list";

    case MIDSEMA_INIT_ARRAY_INIT:
        return "array init";
    }
}
