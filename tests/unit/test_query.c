#include "docdb/bson.h"
#include "docdb/query/engine.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static docdb_status_t make_doc(const docdb_oid_t *oid, const char *city, int32_t age, uint8_t **out_buf, uint32_t *out_len) {
    docdb_bson_builder_t b;
    docdb_status_t st = docdb_bson_builder_init(&b, 128);
    if (st != DOCDB_OK) return st;

    if (oid) {
        st = docdb_bson_append_oid(&b, "_id", oid);
        if (st != DOCDB_OK) {
            docdb_bson_builder_destroy(&b);
            return st;
        }
    }
    st = docdb_bson_append_string(&b, "city", city);
    if (st == DOCDB_OK) st = docdb_bson_append_int32(&b, "age", age);
    if (st == DOCDB_OK) st = docdb_bson_builder_finish(&b);
    if (st != DOCDB_OK) {
        docdb_bson_builder_destroy(&b);
        return st;
    }

    *out_buf = b.data;
    *out_len = b.size;
    return DOCDB_OK;
}

static docdb_status_t count_matches_cb(const uint8_t *doc_buf, uint16_t doc_len, void *ctx) {
    (void)doc_buf;
    (void)doc_len;
    size_t *cnt = (size_t *)ctx;
    (*cnt)++;
    return DOCDB_OK;
}

static void test_collection_crud_and_filters(void) {
    const char *path = "build/test_query.db";
    unlink(path);

    docdb_collection_t col;
    assert(docdb_collection_open(path, 16, &col) == DOCDB_OK);

    docdb_oid_t oid1;
    assert(docdb_oid_generate(&oid1) == DOCDB_OK);

    uint8_t *d1 = NULL;
    uint32_t l1 = 0;
    assert(make_doc(&oid1, "Hyderabad", 25, &d1, &l1) == DOCDB_OK);
    assert(docdb_collection_insert(&col, d1, l1, NULL) == DOCDB_OK);
    assert(docdb_collection_insert(&col, d1, l1, NULL) == DOCDB_ERR_DUPLICATE_KEY);
    free(d1);

    docdb_oid_t oid2;
    uint8_t *d2 = NULL;
    uint32_t l2 = 0;
    assert(make_doc(NULL, "Bengaluru", 32, &d2, &l2) == DOCDB_OK);
    assert(docdb_collection_insert(&col, d2, l2, &oid2) == DOCDB_OK);
    free(d2);

    uint8_t *found_buf = NULL;
    uint16_t found_len = 0;
    assert(docdb_collection_find_by_id(&col, &oid1, &found_buf, &found_len) == DOCDB_OK);
    free(found_buf);

    docdb_predicate_t pred_gte = {
        .field = "age",
        .op = DOCDB_OP_GTE,
        .expected = { .kind = DOCDB_VAL_INT32, .as = { .i32 = 30 } }
    };
    size_t matches = 0;
    assert(docdb_collection_find(&col, &pred_gte, count_matches_cb, &matches) == DOCDB_OK);
    assert(matches == 1U);

    assert(docdb_collection_delete_by_id(&col, &oid1) == DOCDB_OK);
    assert(docdb_collection_find_by_id(&col, &oid1, &found_buf, &found_len) == DOCDB_ERR_NOT_FOUND);

    assert(docdb_collection_close(&col) == DOCDB_OK);

    assert(docdb_collection_open(path, 16, &col) == DOCDB_OK);
    assert(docdb_collection_find_by_id(&col, &oid2, &found_buf, &found_len) == DOCDB_OK);
    free(found_buf);

    assert(docdb_collection_close(&col) == DOCDB_OK);
    unlink(path);
}

int main(void) {
    test_collection_crud_and_filters();
    printf("test_query passed\n");
    return 0;
}