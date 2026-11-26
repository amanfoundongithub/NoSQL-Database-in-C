#include "docdb/bson.h"
#include "docdb/storage/heap.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static docdb_status_t build_user_doc(const char *name, int32_t score, uint8_t **out_buf, uint32_t *out_len) {
    docdb_bson_builder_t b;
    docdb_status_t st = docdb_bson_builder_init(&b, 128);
    if (st != DOCDB_OK) return st;

    st = docdb_bson_append_string(&b, "name", name);
    if (st == DOCDB_OK) st = docdb_bson_append_int32(&b, "score", score);
    if (st == DOCDB_OK) st = docdb_bson_builder_finish(&b);
    if (st != DOCDB_OK) {
        docdb_bson_builder_destroy(&b);
        return st;
    }

    *out_buf = b.data;
    *out_len = b.size;
    return DOCDB_OK;
}

static docdb_status_t count_live_cb(docdb_rid_t rid, const uint8_t *rec_data, uint16_t rec_len, void *ctx) {
    (void)rid;
    (void)rec_data;
    (void)rec_len;
    size_t *count = (size_t *)ctx;
    (*count)++;
    return DOCDB_OK;
}

static void test_heap_crud_compaction_and_persist(void) {
    const char *path = "build/test_heap.db";
    unlink(path);

    docdb_pager_t *pager = NULL;
    assert(docdb_pager_open(path, 8, &pager) == DOCDB_OK);

    docdb_heap_t heap;
    assert(docdb_heap_init(&heap, pager) == DOCDB_OK);

    docdb_rid_t rids[60];
    for (int i = 0; i < 60; ++i) {
        char label[32];
        snprintf(label, sizeof(label), "user_%02d_payload_padding", i);

        uint8_t *doc = NULL;
        uint32_t doc_len = 0;
        assert(build_user_doc(label, i * 10, &doc, &doc_len) == DOCDB_OK);
        assert(doc_len <= UINT16_MAX);
        assert(docdb_heap_insert(&heap, doc, (uint16_t)doc_len, &rids[i]) == DOCDB_OK);
        free(doc);
    }

    assert(docdb_pager_num_pages(pager) >= 2U);

    uint8_t *fetched = NULL;
    uint16_t fetched_len = 0;
    assert(docdb_heap_get(&heap, rids[7], &fetched, &fetched_len) == DOCDB_OK);

    docdb_bson_iter_t it;
    assert(docdb_bson_iter_init(&it, fetched, fetched_len) == DOCDB_OK);
    bool found = false;
    int32_t score = 0;
    assert(docdb_bson_iter_find(&it, "score", &found) == DOCDB_OK && found);
    assert(docdb_bson_iter_as_int32(&it, &score) == DOCDB_OK);
    assert(score == 70);
    free(fetched);

    /* Delete every even record and confirm subsequent get returns NOT_FOUND */
    for (int i = 0; i < 60; i += 2) {
        assert(docdb_heap_delete(&heap, rids[i]) == DOCDB_OK);
        assert(docdb_heap_get(&heap, rids[i], &fetched, &fetched_len) == DOCDB_ERR_NOT_FOUND);
    }

    size_t live_count = 0;
    assert(docdb_heap_scan(&heap, count_live_cb, &live_count) == DOCDB_OK);
    assert(live_count == 30U);

    assert(docdb_pager_close(pager) == DOCDB_OK);

    /* Reopen and re-scan */
    assert(docdb_pager_open(path, 8, &pager) == DOCDB_OK);
    assert(docdb_heap_init(&heap, pager) == DOCDB_OK);
    live_count = 0;
    assert(docdb_heap_scan(&heap, count_live_cb, &live_count) == DOCDB_OK);
    assert(live_count == 30U);

    assert(docdb_pager_close(pager) == DOCDB_OK);
    unlink(path);
}

int main(void) {
    test_heap_crud_compaction_and_persist();
    printf("test_heap passed\n");
    return 0;
}