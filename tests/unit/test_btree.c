#include "docdb/bson.h"
#include "docdb/index/btree.h"
#include "docdb/storage/heap.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

typedef struct {
    int64_t keys[128];
    size_t  count;
} scan_log_t;

static docdb_status_t on_range_key(int64_t key, docdb_rid_t rid, void *ctx) {
    (void)rid;
    scan_log_t *log = (scan_log_t *)ctx;
    assert(log->count < 128U);
    log->keys[log->count++] = key;
    return DOCDB_OK;
}

static void test_btree_splits_ranges_and_deletes(void) {
    docdb_btree_t *tree = NULL;
    assert(docdb_btree_create(&tree) == DOCDB_OK);

    for (int i = 0; i < 60; ++i) {
        docdb_rid_t rid = { .page_id = (uint32_t)i, .slot_idx = (uint16_t)(i % 16) };
        assert(docdb_btree_insert(tree, (int64_t)(i * 5), rid) == DOCDB_OK);
    }

    /* Insert a duplicate key with a different rid */
    docdb_rid_t dup_rid = { .page_id = 999U, .slot_idx = 2U };
    assert(docdb_btree_insert(tree, 100, dup_rid) == DOCDB_OK);
    assert(docdb_btree_size(tree) == 61U);

    scan_log_t log = { 0 };
    assert(docdb_btree_range_scan(tree, true, 95, true, 110, on_range_key, &log) == DOCDB_OK);
    /* Keys in [95, 110]: 95, 100 (orig), 100 (dup), 105, 110 -> 5 entries */
    assert(log.count == 5U);
    assert(log.keys[0] == 95);
    assert(log.keys[1] == 100);
    assert(log.keys[2] == 100);
    assert(log.keys[3] == 105);
    assert(log.keys[4] == 110);

    assert(docdb_btree_delete(tree, 100, dup_rid) == DOCDB_OK);
    assert(docdb_btree_size(tree) == 60U);

    /* Delete most entries to exercise borrow and merge paths */
    for (int i = 0; i < 55; ++i) {
        docdb_rid_t rid = { .page_id = (uint32_t)i, .slot_idx = (uint16_t)(i % 16) };
        assert(docdb_btree_delete(tree, (int64_t)(i * 5), rid) == DOCDB_OK);
    }
    assert(docdb_btree_size(tree) == 5U);

    docdb_btree_destroy(tree);
}

static void test_btree_rebuild_from_heap(void) {
    const char *path = "build/test_btree.db";
    unlink(path);

    docdb_pager_t *pager = NULL;
    assert(docdb_pager_open(path, 8, &pager) == DOCDB_OK);

    docdb_heap_t heap;
    assert(docdb_heap_init(&heap, pager) == DOCDB_OK);

    int32_t ages[4] = { 40, 18, 29, 25 };
    for (int i = 0; i < 4; ++i) {
        docdb_bson_builder_t b;
        assert(docdb_bson_builder_init(&b, 64) == DOCDB_OK);
        assert(docdb_bson_append_int32(&b, "age", ages[i]) == DOCDB_OK);
        assert(docdb_bson_builder_finish(&b) == DOCDB_OK);

        docdb_rid_t rid;
        assert(docdb_heap_insert(&heap, b.data, (uint16_t)b.size, &rid) == DOCDB_OK);
        docdb_bson_builder_destroy(&b);
    }

    docdb_btree_t *tree = NULL;
    assert(docdb_btree_create(&tree) == DOCDB_OK);
    assert(docdb_btree_rebuild_from_heap(tree, &heap, "age") == DOCDB_OK);
    assert(docdb_btree_size(tree) == 4U);

    scan_log_t log = { 0 };
    assert(docdb_btree_range_scan(tree, true, 20, false, 0, on_range_key, &log) == DOCDB_OK);
    assert(log.count == 3U);
    assert(log.keys[0] == 25);
    assert(log.keys[1] == 29);
    assert(log.keys[2] == 40);

    docdb_btree_destroy(tree);
    assert(docdb_pager_close(pager) == DOCDB_OK);
    unlink(path);
}

int main(void) {
    test_btree_splits_ranges_and_deletes();
    test_btree_rebuild_from_heap();
    printf("test_btree passed\n");
    return 0;
}