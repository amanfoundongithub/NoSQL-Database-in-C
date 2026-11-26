#include "docdb/bson.h"
#include "docdb/query/engine.h"
#include "docdb/storage/wal.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static void test_wal_crash_recovery(void) {
    const char *db_path = "build/test_recovery.db";
    const char *wal_path = "build/test_recovery.db.wal";
    unlink(db_path);
    unlink(wal_path);

    /* Create empty database file and checkpointed state */
    docdb_collection_t col;
    assert(docdb_collection_open(db_path, 16, &col) == DOCDB_OK);
    assert(docdb_collection_close(&col) == DOCDB_OK);

    /* Simulate uncheckpointed WAL entries written before a crash */
    docdb_wal_t *wal = NULL;
    assert(docdb_wal_open(wal_path, &wal) == DOCDB_OK);

    docdb_oid_t oid;
    assert(docdb_oid_generate(&oid) == DOCDB_OK);

    docdb_bson_builder_t b;
    assert(docdb_bson_builder_init(&b, 128) == DOCDB_OK);
    assert(docdb_bson_append_oid(&b, "_id", &oid) == DOCDB_OK);
    assert(docdb_bson_append_string(&b, "service", "wal-recovered") == DOCDB_OK);
    assert(docdb_bson_builder_finish(&b) == DOCDB_OK);

    assert(docdb_wal_append_insert(wal, &oid, b.data, b.size) == DOCDB_OK);
    docdb_bson_builder_destroy(&b);
    assert(docdb_wal_close(wal) == DOCDB_OK);

    /* Reopen collection; WAL replay must recover oid into heap and id_index */
    assert(docdb_collection_open(db_path, 16, &col) == DOCDB_OK);

    uint8_t *buf = NULL;
    uint16_t len = 0;
    assert(docdb_collection_find_by_id(&col, &oid, &buf, &len) == DOCDB_OK);
    free(buf);

    assert(docdb_collection_close(&col) == DOCDB_OK);
    unlink(db_path);
    unlink(wal_path);
}

int main(void) {
    test_wal_crash_recovery();
    printf("test_recovery passed\n");
    return 0;
}