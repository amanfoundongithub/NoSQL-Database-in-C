#include "docdb/status.h"

const char *docdb_status_str(docdb_status_t status) {
    switch (status) {
        case DOCDB_OK:              return "OK";
        case DOCDB_ERR_INVALID_ARG: return "INVALID_ARG";
        case DOCDB_ERR_NOMEM:       return "NOMEM";
        case DOCDB_ERR_NOT_FOUND:   return "NOT_FOUND";
        case DOCDB_ERR_CORRUPT:     return "CORRUPT";
        case DOCDB_ERR_BOUNDS:      return "BOUNDS";
        case DOCDB_ERR_UNSUPPORTED: return "UNSUPPORTED";
        case DOCDB_ERR_IO:          return "IO";
        case DOCDB_ERR_DUPLICATE_KEY:   return "DUPLICATE_KEY";
        default:                    return "UNKNOWN";
    }
}