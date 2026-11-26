#ifndef DOCDB_QUERY_ENGINE_H
#define DOCDB_QUERY_ENGINE_H

#include "docdb/bson.h"
#include "docdb/index/btree.h"
#include "docdb/index/hash_idx.h"
#include "docdb/query/filter.h"
#include "docdb/query/update.h"
#include "docdb/status.h"
#include "docdb/storage/heap.h"
#include "docdb/storage/pager.h"
#include "docdb/storage/wal.h"
#include <stddef.h>
#include <stdint.h>

typedef struct {
    docdb_pager_t    *pager;
    docdb_heap_t      heap;
    docdb_hash_idx_t *id_index;
    docdb_wal_t      *wal;
    docdb_btree_t    *sec_index;
    char             *sec_field;
} docdb_collection_t;

typedef docdb_status_t (*docdb_find_cb)(
    const uint8_t *doc_buf,
    uint16_t doc_len,
    void *user_ctx
);

docdb_status_t docdb_collection_open(
    const char *db_path,
    size_t max_frames,
    docdb_collection_t *out_col
);

docdb_status_t docdb_collection_close(docdb_collection_t *col);

/* Flushes all dirty heap/pager pages to disk and resets the WAL */
docdb_status_t docdb_collection_checkpoint(docdb_collection_t *col);

/* Creates and builds a secondary B-Tree index on a numeric field (INT32 or INT64) */
docdb_status_t docdb_collection_create_index(docdb_collection_t *col, const char *field_name);

/* Drops the active secondary B-Tree index */
void docdb_collection_drop_index(docdb_collection_t *col);

/* Inserts a BSON document; generates _id if absent, enforces uniqueness, and returns final _id */
docdb_status_t docdb_collection_insert(
    docdb_collection_t *col,
    const uint8_t *doc_buf,
    uint32_t doc_len,
    docdb_oid_t *out_oid
);

/* Fetches a document by _id via the primary hash index (caller frees *out_buf) */
docdb_status_t docdb_collection_find_by_id(
    docdb_collection_t *col,
    const docdb_oid_t *oid,
    uint8_t **out_buf,
    uint16_t *out_len
);

/* Updates a document by _id using one or more update specs */
docdb_status_t docdb_collection_update_by_id(
    docdb_collection_t *col,
    const docdb_oid_t *oid,
    const docdb_update_spec_t *specs,
    size_t num_specs
);

/* Deletes a document by _id from both the primary index and heap */
docdb_status_t docdb_collection_delete_by_id(
    docdb_collection_t *col,
    const docdb_oid_t *oid
);

/* Scans live documents matching pred (or all live documents when pred is NULL) */
docdb_status_t docdb_collection_find(
    docdb_collection_t *col,
    const docdb_predicate_t *pred,
    docdb_find_cb cb,
    void *user_ctx
);

#endif