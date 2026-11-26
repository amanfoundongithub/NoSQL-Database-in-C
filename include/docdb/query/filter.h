#ifndef DOCDB_QUERY_FILTER_H
#define DOCDB_QUERY_FILTER_H

#include "docdb/bson.h"
#include "docdb/status.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    DOCDB_OP_EQ = 0,
    DOCDB_OP_NE,
    DOCDB_OP_GT,
    DOCDB_OP_GTE,
    DOCDB_OP_LT,
    DOCDB_OP_LTE,
    DOCDB_OP_EXISTS
} docdb_cmp_op_t;

typedef enum {
    DOCDB_VAL_NONE = 0,
    DOCDB_VAL_NULL,
    DOCDB_VAL_BOOL,
    DOCDB_VAL_INT32,
    DOCDB_VAL_INT64,
    DOCDB_VAL_DOUBLE,
    DOCDB_VAL_STRING,
    DOCDB_VAL_OID
} docdb_val_kind_t;

typedef struct {
    docdb_val_kind_t kind;
    union {
        bool        b;
        int32_t     i32;
        int64_t     i64;
        double      f64;
        docdb_oid_t oid;
        struct {
            const char *ptr;
            uint32_t    len;
        } str;
    } as;
} docdb_val_t;

typedef struct {
    const char    *field;
    docdb_cmp_op_t op;
    docdb_val_t    expected; 
} docdb_predicate_t;

docdb_status_t docdb_filter_eval(
    const uint8_t *doc_buf,
    uint32_t doc_len,
    const docdb_predicate_t *pred,
    bool *out_matched
);

#endif