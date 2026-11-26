#include "docdb/bson.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_scalar_and_oid_roundtrip(void) {
    docdb_oid_t oid;
    assert(docdb_oid_generate(&oid) == DOCDB_OK);

    char hex[25];
    docdb_oid_to_hex(&oid, hex);
    assert(strlen(hex) == 24);

    docdb_oid_t parsed_oid;
    assert(docdb_oid_from_hex(hex, &parsed_oid) == DOCDB_OK);
    assert(memcmp(oid.bytes, parsed_oid.bytes, 12) == 0);

    docdb_bson_builder_t b;
    assert(docdb_bson_builder_init(&b, 64) == DOCDB_OK);
    assert(docdb_bson_append_oid(&b, "_id", &oid) == DOCDB_OK);
    assert(docdb_bson_append_string(&b, "city", "Hyderabad") == DOCDB_OK);
    assert(docdb_bson_append_int32(&b, "tier", 1) == DOCDB_OK);
    assert(docdb_bson_append_int64(&b, "events", 9000000000LL) == DOCDB_OK);
    assert(docdb_bson_append_double(&b, "score", 99.5) == DOCDB_OK);
    assert(docdb_bson_append_bool(&b, "active", true) == DOCDB_OK);
    assert(docdb_bson_append_null(&b, "deleted_at") == DOCDB_OK);
    assert(docdb_bson_builder_finish(&b) == DOCDB_OK);

    docdb_bson_iter_t it;
    assert(docdb_bson_iter_init(&it, b.data, b.size) == DOCDB_OK);

    bool found = false;
    assert(docdb_bson_iter_find(&it, "events", &found) == DOCDB_OK);
    assert(found);
    int64_t events = 0;
    assert(docdb_bson_iter_as_int64(&it, &events) == DOCDB_OK);
    assert(events == 9000000000LL);

    assert(docdb_bson_iter_init(&it, b.data, b.size) == DOCDB_OK);
    assert(docdb_bson_iter_find(&it, "city", &found) == DOCDB_OK);
    assert(found);
    const char *city = NULL;
    uint32_t city_len = 0;
    assert(docdb_bson_iter_as_string(&it, &city, &city_len) == DOCDB_OK);
    assert(city_len == 9U);
    assert(strcmp(city, "Hyderabad") == 0);

    docdb_bson_builder_destroy(&b);
}

static void test_nested_doc_and_array(void) {
    docdb_bson_builder_t arr;
    assert(docdb_bson_builder_init(&arr, 64) == DOCDB_OK);
    assert(docdb_bson_append_string(&arr, "0", "c99") == DOCDB_OK);
    assert(docdb_bson_append_string(&arr, "1", "mongodb-clone") == DOCDB_OK);
    assert(docdb_bson_builder_finish(&arr) == DOCDB_OK);

    docdb_bson_builder_t addr;
    assert(docdb_bson_builder_init(&addr, 64) == DOCDB_OK);
    assert(docdb_bson_append_string(&addr, "zone", "HITEC City") == DOCDB_OK);
    assert(docdb_bson_builder_finish(&addr) == DOCDB_OK);

    docdb_bson_builder_t root;
    assert(docdb_bson_builder_init(&root, 128) == DOCDB_OK);
    assert(docdb_bson_append_document(&root, "address", addr.data, addr.size) == DOCDB_OK);
    assert(docdb_bson_append_array(&root, "tags", arr.data, arr.size) == DOCDB_OK);
    assert(docdb_bson_builder_finish(&root) == DOCDB_OK);

    docdb_bson_iter_t it;
    assert(docdb_bson_iter_init(&it, root.data, root.size) == DOCDB_OK);
    bool found = false;
    assert(docdb_bson_iter_find(&it, "address", &found) == DOCDB_OK);
    assert(found);

    docdb_bson_iter_t sub;
    assert(docdb_bson_iter_sub_iter(&it, &sub) == DOCDB_OK);
    assert(docdb_bson_iter_find(&sub, "zone", &found) == DOCDB_OK);
    assert(found);
    const char *zone = NULL;
    assert(docdb_bson_iter_as_string(&sub, &zone, NULL) == DOCDB_OK);
    assert(strcmp(zone, "HITEC City") == 0);

    docdb_bson_builder_destroy(&root);
    docdb_bson_builder_destroy(&addr);
    docdb_bson_builder_destroy(&arr);
}

static void test_corrupt_buffer_rejected(void) {
    uint8_t bad[5] = { 10, 0, 0, 0, 0x00 }; /* Declared length 10 > 5 */
    docdb_bson_iter_t it;
    assert(docdb_bson_iter_init(&it, bad, sizeof(bad)) == DOCDB_ERR_CORRUPT);
}

int main(void) {
    test_scalar_and_oid_roundtrip();
    test_nested_doc_and_array();
    test_corrupt_buffer_rejected();
    printf("test_bson passed\n");
    return 0;
}