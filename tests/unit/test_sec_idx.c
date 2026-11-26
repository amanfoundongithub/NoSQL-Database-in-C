#include "docdb/bson.h"
#include "docdb/query/engine.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static docdb_status_t count_doc_cb(const uint8_t *doc_buf, uint16_t doc_len, void *ctx) {
    (void)doc_buf;
    (void)doc_len;
    size_t *cnt = (size_t *)ctx;
    (*cnt)++;
    return DOCDB_OK;
}

static void test_secondary_index_queries_and_mutations(void) {
    const char *path = "build/test_sec_idx.db";
    const char *wal_path = "build/test_sec_idx.db.wal";
    unlink(path);
    unlink(wal_path);

    docdb_collection_t col;
    assert(docdb_collection_open(path, 16, &col) == DOCDB_OK);
    assert(docdb_collection_create_index(&col, "age") == DOCDB_OK);

    int32_t ages[5] = { 18, 22, 25, 30, 45 };
    docdb_oid_t oids[5];

    for (int i = 0; i < 5; ++i) {
        docdb_bson_builder_t b;
        assert(docdb_bson_builder_init(&b, 64) == DOCDB_OK);
        assert(docdb_bson_append_int32(&b, "age", ages[i]) == DOCDB_OK);
        assert(docdb_bson_builder_finish(&b) == DOCDB_OK);
        assert(docdb_collection_insert(&col, b.data, b.size, &oids[i]) == DOCDB_OK);
        docdb_bson_builder_destroy(&b);
    }

    /* Range scan: age >= 25 -> 25, 30, 45 (3 docs) */
    docdb_predicate_t pred_gte_25 = {
        .field = "age",
        .op = DOCDB_OP_GTE,
        .expected = { .kind = DOCDB_VAL_INT32, .as = { .i32 = 25 } }
    };
    size_t cnt = 0;
    assert(docdb_collection_find(&col, &pred_gte_25, count_doc_cb, &cnt) == DOCDB_OK);
    assert(cnt == 3U);

    /* Update age from 18 to 35 via update_by_id */
    docdb_update_spec_t upd = {
        .field = "age",
        .op = DOCDB_UPD_SET,
        .val = { .kind = DOCDB_VAL_INT32, .as = { .i32 = 35 } }
    };
    assert(docdb_collection_update_by_id(&col, &oids[0], &upd, 1U) == DOCDB_OK);

    cnt = 0;
    assert(docdb_collection_find(&col, &pred_gte_25, count_doc_cb, &cnt) == DOCDB_OK);
    assert(cnt == 4U);

    /* Delete oids[4] (age 45) */
    assert(docdb_collection_delete_by_id(&col, &oids[4]) == DOCDB_OK);
    cnt = 0;
    assert(docdb_collection_find(&col, &pred_gte_25, count_doc_cb, &cnt) == DOCDB_OK);
    assert(cnt == 3U);

    assert(docdb_collection_close(&col) == DOCDB_OK);
    unlink(path);
    unlink(wal_path);
}

int main(void) {
    test_secondary_index_queries_and_mutations();
    printf("test_sec_idx passed\n");
    return 0;
}