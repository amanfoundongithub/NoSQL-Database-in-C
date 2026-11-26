#include "docdb/bson.h"
#include "docdb/storage/wal.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    size_t inserts;
    size_t deletes;
} replay_stats_t;

static docdb_status_t on_replay(const docdb_wal_record_t *rec, void *ctx) {
    replay_stats_t *st = (replay_stats_t *)ctx;
    if (rec->op == DOCDB_WAL_OP_INSERT) {
        docdb_bson_iter_t it;
        docdb_status_t s = docdb_bson_iter_init(&it, rec->doc_buf, rec->doc_len);
        if (s != DOCDB_OK) return s;
        st->inserts++;
    } else if (rec->op == DOCDB_WAL_OP_DELETE) {
        st->deletes++;
    } else {
        return DOCDB_ERR_CORRUPT;
    }
    return DOCDB_OK;
}

static void test_wal_append_replay_and_torn_tail(void) {
    const char *path = "build/test_wal.log";
    unlink(path);

    docdb_wal_t *wal = NULL;
    assert(docdb_wal_open(path, &wal) == DOCDB_OK);

    docdb_oid_t oid1, oid2;
    assert(docdb_oid_generate(&oid1) == DOCDB_OK);
    assert(docdb_oid_generate(&oid2) == DOCDB_OK);

    docdb_bson_builder_t b;
    assert(docdb_bson_builder_init(&b, 64) == DOCDB_OK);
    assert(docdb_bson_append_oid(&b, "_id", &oid1) == DOCDB_OK);
    assert(docdb_bson_append_string(&b, "item", "book") == DOCDB_OK);
    assert(docdb_bson_builder_finish(&b) == DOCDB_OK);

    assert(docdb_wal_append_insert(wal, &oid1, b.data, b.size) == DOCDB_OK);
    assert(docdb_wal_append_delete(wal, &oid2) == DOCDB_OK);
    docdb_bson_builder_destroy(&b);
    assert(docdb_wal_close(wal) == DOCDB_OK);

    /* Simulate a torn/corrupt 3-byte write appended at EOF during crash */
    int fd = open(path, O_WRONLY | O_APPEND);
    assert(fd >= 0);
    uint8_t garbage[3] = { 0xFF, 0x00, 0x7F };
    assert(write(fd, garbage, sizeof(garbage)) == 3);
    close(fd);

    assert(docdb_wal_open(path, &wal) == DOCDB_OK);
    replay_stats_t stats = { 0 };
    size_t replayed = 0;
    assert(docdb_wal_replay(wal, on_replay, &stats, &replayed) == DOCDB_OK);
    assert(replayed == 2U);
    assert(stats.inserts == 1U);
    assert(stats.deletes == 1U);

    assert(docdb_wal_reset(wal) == DOCDB_OK);
    replayed = 99U;
    memset(&stats, 0, sizeof(stats));
    assert(docdb_wal_replay(wal, on_replay, &stats, &replayed) == DOCDB_OK);
    assert(replayed == 0U);

    assert(docdb_wal_close(wal) == DOCDB_OK);
    unlink(path);
}

int main(void) {
    test_wal_append_replay_and_torn_tail();
    printf("test_wal passed\n");
    return 0;
}