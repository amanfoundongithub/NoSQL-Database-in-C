#ifndef DOCDB_QUERY_UPDATE_H
#define DOCDB_QUERY_UPDATE_H

#include "docdb/bson.h"
#include "docdb/query/filter.h"
#include "docdb/status.h"
#include <stddef.h>
#include <stdint.h>

typedef enum {
    DOCDB_UPD_SET = 0,
    DOCDB_UPD_INC,
    DOCDB_UPD_UNSET
} docdb_update_op_t;

typedef struct {
    const char       *field;
    docdb_update_op_t op;
    docdb_val_t       val;
} docdb_update_spec_t;

docdb_status_t docdb_update_apply(
    const uint8_t *doc_buf,
    uint32_t doc_len,
    const docdb_update_spec_t *specs,
    size_t num_specs,
    uint8_t **out_buf,
    uint32_t *out_len
);

#endif