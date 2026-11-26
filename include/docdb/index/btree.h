#ifndef DOCDB_INDEX_BTREE_H
#define DOCDB_INDEX_BTREE_H

#include "docdb/status.h"
#include "docdb/storage/heap.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct docdb_btree docdb_btree_t;

typedef docdb_status_t (*docdb_btree_scan_cb)(
    int64_t key,
    docdb_rid_t rid,
    void *user_ctx
);

docdb_status_t docdb_btree_create(docdb_btree_t **out_tree);
void docdb_btree_destroy(docdb_btree_t *tree);

size_t docdb_btree_size(const docdb_btree_t *tree);

docdb_status_t docdb_btree_insert(docdb_btree_t *tree, int64_t key, docdb_rid_t rid);
docdb_status_t docdb_btree_delete(docdb_btree_t *tree, int64_t key, docdb_rid_t rid);
docdb_status_t docdb_btree_range_scan(
    const docdb_btree_t *tree,
    bool has_min,
    int64_t min_key,
    bool has_max,
    int64_t max_key,
    docdb_btree_scan_cb cb,
    void *user_ctx
);
docdb_status_t docdb_btree_rebuild_from_heap(
    docdb_btree_t *tree,
    docdb_heap_t *heap,
    const char *field_name
);

#endif