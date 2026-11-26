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
    DOCDB_ERR_UNSUPPORTED,
    DOCDB_ERR_IO,
    DOCDB_ERR_DUPLICATE_KEY
} docdb_status_t;

/**
 * Gives the string format for the enum.
 * 
 * @param Status the status of the upload 
 */
const char *docdb_status_str(docdb_status_t status);

#endif