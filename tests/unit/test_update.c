#include "docdb/bson.h"
#include "docdb/query/engine.h"
#include "docdb/query/update.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void test_update_by_id_and_persist(void) {
    const char *path = "build/test_update.db";
    unlink(path);

    docdb_collection_t col;
    assert(docdb_collection_open(path, 16, &col) == DOCDB_OK);

    docdb_bson_builder_t b;
    assert(docdb_bson_builder_init(&b, 128) == DOCDB_OK);
    assert(docdb_bson_append_string(&b, "role", "member") == DOCDB_OK);
    assert(docdb_bson_append_int32(&b, "visits", 10) == DOCDB_OK);
    assert(docdb_bson_append_string(&b, "temp_tag", "beta") == DOCDB_OK);
    assert(docdb_bson_builder_finish(&b) == DOCDB_OK);

    docdb_oid_t oid;
    assert(docdb_collection_insert(&col, b.data, b.size, &oid) == DOCDB_OK);
    docdb_bson_builder_destroy(&b);

    docdb_update_spec_t specs[4] = {
        {
            .field = "role",
            .op = DOCDB_UPD_SET,
            .val = { .kind = DOCDB_VAL_STRING, .as = { .str = { .ptr = "admin", .len = 5U } } }
        },
        {
            .field = "visits",
            .op = DOCDB_UPD_INC,
            .val = { .kind = DOCDB_VAL_INT32, .as = { .i32 = 5 } }
        },
        {
            .field = "temp_tag",
            .op = DOCDB_UPD_UNSET,
            .val = { .kind = DOCDB_VAL_NONE }
        },
        {
            .field = "streak",
            .op = DOCDB_UPD_INC,
            .val = { .kind = DOCDB_VAL_INT32, .as = { .i32 = 3 } }
        }
    };

    assert(docdb_collection_update_by_id(&col, &oid, specs, 4U) == DOCDB_OK);
    assert(docdb_collection_close(&col) == DOCDB_OK);

    assert(docdb_collection_open(path, 16, &col) == DOCDB_OK);
    uint8_t *buf = NULL;
    uint16_t len = 0;
    assert(docdb_collection_find_by_id(&col, &oid, &buf, &len) == DOCDB_OK);

    docdb_bson_iter_t it;
    assert(docdb_bson_iter_init(&it, buf, len) == DOCDB_OK);
    bool found = false;
    assert(docdb_bson_iter_find(&it, "role", &found) == DOCDB_OK && found);
    const char *role = NULL;
    assert(docdb_bson_iter_as_string(&it, &role, NULL) == DOCDB_OK);
    assert(strcmp(role, "admin") == 0);

    assert(docdb_bson_iter_init(&it, buf, len) == DOCDB_OK);
    assert(docdb_bson_iter_find(&it, "visits", &found) == DOCDB_OK && found);
    int32_t visits = 0;
    assert(docdb_bson_iter_as_int32(&it, &visits) == DOCDB_OK);
    assert(visits == 15);

    assert(docdb_bson_iter_init(&it, buf, len) == DOCDB_OK);
    assert(docdb_bson_iter_find(&it, "streak", &found) == DOCDB_OK && found);
    int32_t streak = 0;
    assert(docdb_bson_iter_as_int32(&it, &streak) == DOCDB_OK);
    assert(streak == 3);

    assert(docdb_bson_iter_init(&it, buf, len) == DOCDB_OK);
    assert(docdb_bson_iter_find(&it, "temp_tag", &found) == DOCDB_OK && !found);

    free(buf);
    assert(docdb_collection_close(&col) == DOCDB_OK);
    unlink(path);
}

int main(void) {
    test_update_by_id_and_persist();
    printf("test_update passed\n");
    return 0;
}