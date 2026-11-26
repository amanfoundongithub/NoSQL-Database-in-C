#ifndef DOCDB_INDEX_HASH_IDX_H
#define DOCDB_INDEX_HASH_IDX_H

#include "docdb/bson.h"
#include "docdb/status.h"
#include "docdb/storage/heap.h"
#include <stddef.h>
#include <stdint.h>

typedef struct docdb_hash_idx docdb_hash_idx_t;

docdb_status_t docdb_hash_idx_create(size_t initial_cap, docdb_hash_idx_t **out_idx);
docdb_status_t docdb_hash_idx_insert(docdb_hash_idx_t *idx, const docdb_oid_t *oid, docdb_rid_t rid);
docdb_status_t docdb_hash_idx_get(const docdb_hash_idx_t *idx, const docdb_oid_t *oid, docdb_rid_t *out_rid);
docdb_status_t docdb_hash_idx_update(docdb_hash_idx_t *idx, const docdb_oid_t *oid, docdb_rid_t new_rid);
docdb_status_t docdb_hash_idx_delete(docdb_hash_idx_t *idx, const docdb_oid_t *oid);
docdb_status_t docdb_hash_idx_rebuild_from_heap(docdb_hash_idx_t *idx, docdb_heap_t *heap);
void docdb_hash_idx_destroy(docdb_hash_idx_t *idx);
size_t docdb_hash_idx_size(const docdb_hash_idx_t *idx);

#endif