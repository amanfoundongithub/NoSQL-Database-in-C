#ifndef DOCDB_STORAGE_WAL_H
#define DOCDB_STORAGE_WAL_H

#include "docdb/bson.h"
#include "docdb/status.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    DOCDB_WAL_OP_INSERT = 1U,
    DOCDB_WAL_OP_DELETE = 2U
} docdb_wal_op_t;

typedef struct {
    docdb_wal_op_t op;
    docdb_oid_t    oid;
    const uint8_t *doc_buf; 
    uint32_t       doc_len; 
} docdb_wal_record_t;

typedef docdb_status_t (*docdb_wal_replay_cb)(
    const docdb_wal_record_t *rec,
    void *user_ctx
);

typedef struct docdb_wal docdb_wal_t;

docdb_status_t docdb_wal_open(const char *wal_path, docdb_wal_t **out_wal);
docdb_status_t docdb_wal_close(docdb_wal_t *wal);
docdb_status_t docdb_wal_append_insert(docdb_wal_t *wal, const docdb_oid_t *oid, const uint8_t *doc_buf, uint32_t doc_len);
docdb_status_t docdb_wal_append_delete(docdb_wal_t *wal, const docdb_oid_t *oid);
docdb_status_t docdb_wal_replay(docdb_wal_t *wal, docdb_wal_replay_cb cb, void *user_ctx, size_t *out_replayed_count);
docdb_status_t docdb_wal_reset(docdb_wal_t *wal);

#endif