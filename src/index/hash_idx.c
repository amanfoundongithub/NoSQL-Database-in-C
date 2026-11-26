#include "docdb/index/hash_idx.h"
#include <stdlib.h>
#include <string.h>

typedef enum {
    SLOT_EMPTY = 0,
    SLOT_OCCUPIED = 1,
    SLOT_TOMBSTONE = 2
} slot_state_t;

typedef struct {
    docdb_oid_t  oid;
    docdb_rid_t  rid;
    slot_state_t state;
} hash_entry_t;

struct docdb_hash_idx {
    hash_entry_t *entries;
    size_t        capacity;
    size_t        size;
    size_t        tombstones;
};

static uint64_t hash_oid(const docdb_oid_t *oid) {
    uint64_t h = 0x9E3779B97F4A7C15ULL;
    for (size_t i = 0; i < 12U; ++i) {
        h ^= (uint64_t)oid->bytes[i] + 0x9E3779B97F4A7C15ULL + (h << 6) + (h >> 2);
    }
    h ^= (h >> 30);
    h *= 0xBF58476D1CE4E5B9ULL;
    h ^= (h >> 27);
    h *= 0x94D049BB133111EBULL;
    h ^= (h >> 31);
    return h;
}

static bool oid_eq(const docdb_oid_t *a, const docdb_oid_t *b) {
    return memcmp(a->bytes, b->bytes, 12U) == 0;
}

static size_t next_pow2(size_t n) {
    size_t cap = 64U;
    while (cap < n) {
        if (cap > (SIZE_MAX / 2U)) return SIZE_MAX;
        cap *= 2U;
    }
    return cap;
}

static docdb_status_t rehash(docdb_hash_idx_t *idx, size_t new_cap) {
    hash_entry_t *new_entries = (hash_entry_t *)calloc(new_cap, sizeof(hash_entry_t));
    if (!new_entries) return DOCDB_ERR_NOMEM;

    size_t mask = new_cap - 1U;
    for (size_t i = 0; i < idx->capacity; ++i) {
        if (idx->entries[i].state == SLOT_OCCUPIED) {
            size_t pos = (size_t)(hash_oid(&idx->entries[i].oid) & mask);
            while (new_entries[pos].state == SLOT_OCCUPIED) {
                pos = (pos + 1U) & mask;
            }
            new_entries[pos] = idx->entries[i];
        }
    }

    free(idx->entries);
    idx->entries = new_entries;
    idx->capacity = new_cap;
    idx->tombstones = 0U;
    return DOCDB_OK;
}

static docdb_status_t ensure_capacity(docdb_hash_idx_t *idx) {
    if ((idx->size + idx->tombstones + 1U) * 10U >= idx->capacity * 7U) {
        size_t target = (idx->size * 4U < 64U) ? 64U : next_pow2(idx->size * 4U);
        return rehash(idx, target);
    }
    return DOCDB_OK;
}

docdb_status_t docdb_hash_idx_create(size_t initial_cap, docdb_hash_idx_t **out_idx) {
    if (!out_idx) return DOCDB_ERR_INVALID_ARG;

    size_t cap = next_pow2(initial_cap < 64U ? 64U : initial_cap);
    docdb_hash_idx_t *idx = (docdb_hash_idx_t *)calloc(1, sizeof(*idx));
    if (!idx) return DOCDB_ERR_NOMEM;

    idx->entries = (hash_entry_t *)calloc(cap, sizeof(hash_entry_t));
    if (!idx->entries) {
        free(idx);
        return DOCDB_ERR_NOMEM;
    }

    idx->capacity = cap;
    idx->size = 0U;
    idx->tombstones = 0U;
    *out_idx = idx;
    return DOCDB_OK;
}

void docdb_hash_idx_destroy(docdb_hash_idx_t *idx) {
    if (!idx) return;
    free(idx->entries);
    free(idx);
}

size_t docdb_hash_idx_size(const docdb_hash_idx_t *idx) {
    return idx ? idx->size : 0U;
}

docdb_status_t docdb_hash_idx_insert(docdb_hash_idx_t *idx, const docdb_oid_t *oid, docdb_rid_t rid) {
    if (!idx || !oid) return DOCDB_ERR_INVALID_ARG;

    docdb_status_t st = ensure_capacity(idx);
    if (st != DOCDB_OK) return st;

    size_t mask = idx->capacity - 1U;
    size_t pos = (size_t)(hash_oid(oid) & mask);
    size_t first_tombstone = SIZE_MAX;

    while (true) {
        hash_entry_t *e = &idx->entries[pos];
        if (e->state == SLOT_EMPTY) {
            size_t insert_pos = (first_tombstone != SIZE_MAX) ? first_tombstone : pos;
            if (first_tombstone != SIZE_MAX) {
                idx->tombstones--;
            }
            idx->entries[insert_pos].oid = *oid;
            idx->entries[insert_pos].rid = rid;
            idx->entries[insert_pos].state = SLOT_OCCUPIED;
            idx->size++;
            return DOCDB_OK;
        }
        if (e->state == SLOT_TOMBSTONE) {
            if (first_tombstone == SIZE_MAX) {
                first_tombstone = pos;
            }
        } else if (e->state == SLOT_OCCUPIED && oid_eq(&e->oid, oid)) {
            return DOCDB_ERR_DUPLICATE_KEY;
        }
        pos = (pos + 1U) & mask;
    }
}

docdb_status_t docdb_hash_idx_get(const docdb_hash_idx_t *idx, const docdb_oid_t *oid, docdb_rid_t *out_rid) {
    if (!idx || !oid || !out_rid) return DOCDB_ERR_INVALID_ARG;

    size_t mask = idx->capacity - 1U;
    size_t pos = (size_t)(hash_oid(oid) & mask);

    for (size_t probed = 0; probed < idx->capacity; ++probed) {
        const hash_entry_t *e = &idx->entries[pos];
        if (e->state == SLOT_EMPTY) {
            return DOCDB_ERR_NOT_FOUND;
        }
        if (e->state == SLOT_OCCUPIED && oid_eq(&e->oid, oid)) {
            *out_rid = e->rid;
            return DOCDB_OK;
        }
        pos = (pos + 1U) & mask;
    }

    return DOCDB_ERR_NOT_FOUND;
}

docdb_status_t docdb_hash_idx_update(docdb_hash_idx_t *idx, const docdb_oid_t *oid, docdb_rid_t new_rid) {
    if (!idx || !oid) return DOCDB_ERR_INVALID_ARG;

    size_t mask = idx->capacity - 1U;
    size_t pos = (size_t)(hash_oid(oid) & mask);

    for (size_t probed = 0; probed < idx->capacity; ++probed) {
        hash_entry_t *e = &idx->entries[pos];
        if (e->state == SLOT_EMPTY) {
            return DOCDB_ERR_NOT_FOUND;
        }
        if (e->state == SLOT_OCCUPIED && oid_eq(&e->oid, oid)) {
            e->rid = new_rid;
            return DOCDB_OK;
        }
        pos = (pos + 1U) & mask;
    }

    return DOCDB_ERR_NOT_FOUND;
}

docdb_status_t docdb_hash_idx_delete(docdb_hash_idx_t *idx, const docdb_oid_t *oid) {
    if (!idx || !oid) return DOCDB_ERR_INVALID_ARG;

    size_t mask = idx->capacity - 1U;
    size_t pos = (size_t)(hash_oid(oid) & mask);

    for (size_t probed = 0; probed < idx->capacity; ++probed) {
        hash_entry_t *e = &idx->entries[pos];
        if (e->state == SLOT_EMPTY) {
            return DOCDB_ERR_NOT_FOUND;
        }
        if (e->state == SLOT_OCCUPIED && oid_eq(&e->oid, oid)) {
            e->state = SLOT_TOMBSTONE;
            idx->size--;
            idx->tombstones++;
            return DOCDB_OK;
        }
        pos = (pos + 1U) & mask;
    }

    return DOCDB_ERR_NOT_FOUND;
}

static docdb_status_t rebuild_scan_cb(
    docdb_rid_t rid,
    const uint8_t *rec_data,
    uint16_t rec_len,
    void *user_ctx
) {
    docdb_hash_idx_t *idx = (docdb_hash_idx_t *)user_ctx;
    docdb_bson_iter_t it;
    docdb_status_t st = docdb_bson_iter_init(&it, rec_data, rec_len);
    if (st != DOCDB_OK) return st;

    bool found = false;
    st = docdb_bson_iter_find(&it, "_id", &found);
    if (st != DOCDB_OK) return st;
    if (!found) return DOCDB_ERR_CORRUPT;

    docdb_oid_t oid;
    st = docdb_bson_iter_as_oid(&it, &oid);
    if (st != DOCDB_OK) return st;

    return docdb_hash_idx_insert(idx, &oid, rid);
}

docdb_status_t docdb_hash_idx_rebuild_from_heap(docdb_hash_idx_t *idx, docdb_heap_t *heap) {
    if (!idx || !heap) return DOCDB_ERR_INVALID_ARG;
    return docdb_heap_scan(heap, rebuild_scan_cb, idx);
}