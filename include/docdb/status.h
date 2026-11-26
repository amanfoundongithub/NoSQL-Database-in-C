#ifndef DOCS_STATUS_H_
#define DOCS_STATUS_H_

/**
 * Status definition related to upload, shared
 * across the application.
 */
typedef enum {
    DOCDB_OK = 0,
    DOCDB_ERR_INVALID_ARG,
    DOCDB_ERR_NOMEM,
    DOCDB_ERR_NOT_FOUND,
    DOCDB_ERR_CORRUPT,
    DOCDB_ERR_BOUNDS,
    DOCDB_ERR_UNSUPPORTED
} docdb_status_t;




#endif