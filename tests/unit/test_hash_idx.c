#include "docdb/bson.h"
#include "docdb/index/hash_idx.h"
#include "docdb/storage/heap.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static docdb_status_t build_doc_with_id(const docdb_oid_t *oid, int32_t seq, uint8_t **out_buf, uint32_t *out_len) {
    docdb_bson_builder_t b;
    docdb_status_t st = docdb_bson_builder_init(&b, 128);
    if (st != DOCDB_OK) return st;

    st = docdb_bson_append_oid(&b, "_id", oid);
    if (st == DOCDB_OK) st = docdb_bson_append_int32(&b, "seq", seq);
    if (st == DOCDB_OK) st = docdb_bson_builder_finish(&b);
    if (st != DOCDB_OK) {
        docdb_bson_builder_destroy(&b);
        return st;
    }

    *out_buf = b.data;
    *out_len = b.size;
    return DOCDB_OK;
}

static void test_index_ops_and_duplicates(void) {
    docdb_hash_idx_t *idx = NULL;
    assert(docdb_hash_idx_create(16, &idx) == DOCDB_OK);

    docdb_oid_t oids[200];
    for (int i = 0; i < 200; ++i) {
        assert(docdb_oid_generate(&oids[i]) == DOCDB_OK);
        docdb_rid_t rid = { .page_id = (uint32_t)i, .slot_idx = (uint16_t)(i % 32) };
        assert(docdb_hash_idx_insert(idx, &oids[i], rid) == DOCDB_OK);
        assert(docdb_hash_idx_insert(idx, &oids[i], rid) == DOCDB_ERR_DUPLICATE_KEY);
    }
    assert(docdb_hash_idx_size(idx) == 200U);

    docdb_rid_t moved = { .page_id = 999U, .slot_idx = 3U };
    assert(docdb_hash_idx_update(idx, &oids[42], moved) == DOCDB_OK);

    docdb_rid_t got = { 0 };
    assert(docdb_hash_idx_get(idx, &oids[42], &got) == DOCDB_OK);
    assert(got.page_id == 999U && got.slot_idx == 3U);

    for (int i = 0; i < 100; ++i) {
        assert(docdb_hash_idx_delete(idx, &oids[i]) == DOCDB_OK);
        assert(docdb_hash_idx_get(idx, &oids[i], &got) == DOCDB_ERR_NOT_FOUND);
    }
    assert(docdb_hash_idx_size(idx) == 100U);

    /* Re-insert deleted keys after tombstones exist */
    for (int i = 0; i < 100; ++i) {
        docdb_rid_t rid = { .page_id = (uint32_t)(500 + i), .slot_idx = 1U };
        assert(docdb_hash_idx_insert(idx, &oids[i], rid) == DOCDB_OK);
        assert(docdb_hash_idx_get(idx, &oids[i], &got) == DOCDB_OK);
        assert(got.page_id == (uint32_t)(500 + i));
    }
    assert(docdb_hash_idx_size(idx) == 200U);

    docdb_hash_idx_destroy(idx);
}

static void test_rebuild_from_heap(void) {
    const char *path = "build/test_hash_idx.db";
    unlink(path);

    docdb_pager_t *pager = NULL;
    assert(docdb_pager_open(path, 8, &pager) == DOCDB_OK);

    docdb_heap_t heap;
    assert(docdb_heap_init(&heap, pager) == DOCDB_OK);

    docdb_oid_t oids[25];
    docdb_rid_t inserted_rids[25];
    for (int i = 0; i < 25; ++i) {
        assert(docdb_oid_generate(&oids[i]) == DOCDB_OK);
        uint8_t *doc = NULL;
        uint32_t doc_len = 0;
        assert(build_doc_with_id(&oids[i], i, &doc, &doc_len) == DOCDB_OK);
        assert(docdb_heap_insert(&heap, doc, (uint16_t)doc_len, &inserted_rids[i]) == DOCDB_OK);
        free(doc);
    }

    assert(docdb_heap_delete(&heap, inserted_rids[5]) == DOCDB_OK);
    assert(docdb_pager_close(pager) == DOCDB_OK);

    assert(docdb_pager_open(path, 8, &pager) == DOCDB_OK);
    assert(docdb_heap_init(&heap, pager) == DOCDB_OK);

    docdb_hash_idx_t *idx = NULL;
    assert(docdb_hash_idx_create(16, &idx) == DOCDB_OK);
    assert(docdb_hash_idx_rebuild_from_heap(idx, &heap) == DOCDB_OK);
    assert(docdb_hash_idx_size(idx) == 24U);

    docdb_rid_t got = { 0 };
    assert(docdb_hash_idx_get(idx, &oids[5], &got) == DOCDB_ERR_NOT_FOUND);
    assert(docdb_hash_idx_get(idx, &oids[12], &got) == DOCDB_OK);
    assert(got.page_id == inserted_rids[12].page_id && got.slot_idx == inserted_rids[12].slot_idx);

    docdb_hash_idx_destroy(idx);
    assert(docdb_pager_close(pager) == DOCDB_OK);
    unlink(path);
}

int main(void) {
    test_index_ops_and_duplicates();
    test_rebuild_from_heap();
    printf("test_hash_idx passed\n");
    return 0;
}