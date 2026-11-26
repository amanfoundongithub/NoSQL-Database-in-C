#include "docdb/query/engine.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static docdb_status_t extract_oid(const uint8_t *doc_buf, uint32_t doc_len, bool *has_oid, docdb_oid_t *out_oid) {
    docdb_bson_iter_t it;
    docdb_status_t st = docdb_bson_iter_init(&it, doc_buf, doc_len);
    if (st != DOCDB_OK) return st;

    bool found = false;
    st = docdb_bson_iter_find(&it, "_id", &found);
    if (st != DOCDB_OK) return st;

    *has_oid = found;
    if (!found) return DOCDB_OK;

    return docdb_bson_iter_as_oid(&it, out_oid);
}

static docdb_status_t extract_int_field(
    const uint8_t *doc_buf,
    uint32_t doc_len,
    const char *field_name,
    bool *has_key,
    int64_t *out_key
) {
    *has_key = false;
    docdb_bson_iter_t it;
    docdb_status_t st = docdb_bson_iter_init(&it, doc_buf, doc_len);
    if (st != DOCDB_OK) return st;

    bool found = false;
    st = docdb_bson_iter_find(&it, field_name, &found);
    if (st != DOCDB_OK || !found) return st;

    if (it.type == DOCDB_BSON_INT32) {
        int32_t v32 = 0;
        st = docdb_bson_iter_as_int32(&it, &v32);
        if (st != DOCDB_OK) return st;
        *out_key = (int64_t)v32;
        *has_key = true;
    } else if (it.type == DOCDB_BSON_INT64) {
        st = docdb_bson_iter_as_int64(&it, out_key);
        if (st != DOCDB_OK) return st;
        *has_key = true;
    }
    return DOCDB_OK;
}

static docdb_status_t prepend_oid_to_doc(
    const uint8_t *src_buf,
    uint32_t src_len,
    const docdb_oid_t *oid,
    uint8_t **out_buf,
    uint32_t *out_len
) {
    docdb_bson_builder_t b;
    docdb_status_t st = docdb_bson_builder_init(&b, src_len + 32U);
    if (st != DOCDB_OK) return st;

    st = docdb_bson_append_oid(&b, "_id", oid);
    if (st != DOCDB_OK) {
        docdb_bson_builder_destroy(&b);
        return st;
    }

    docdb_bson_iter_t it;
    st = docdb_bson_iter_init(&it, src_buf, src_len);
    if (st != DOCDB_OK) {
        docdb_bson_builder_destroy(&b);
        return st;
    }

    while (true) {
        bool has_next = false;
        st = docdb_bson_iter_next(&it, &has_next);
        if (st != DOCDB_OK) {
            docdb_bson_builder_destroy(&b);
            return st;
        }
        if (!has_next) break;

        switch (it.type) {
            case DOCDB_BSON_NULL:
                st = docdb_bson_append_null(&b, it.key);
                break;
            case DOCDB_BSON_BOOL: {
                bool v = false;
                st = docdb_bson_iter_as_bool(&it, &v);
                if (st == DOCDB_OK) st = docdb_bson_append_bool(&b, it.key, v);
                break;
            }
            case DOCDB_BSON_INT32: {
                int32_t v = 0;
                st = docdb_bson_iter_as_int32(&it, &v);
                if (st == DOCDB_OK) st = docdb_bson_append_int32(&b, it.key, v);
                break;
            }
            case DOCDB_BSON_INT64: {
                int64_t v = 0;
                st = docdb_bson_iter_as_int64(&it, &v);
                if (st == DOCDB_OK) st = docdb_bson_append_int64(&b, it.key, v);
                break;
            }
            case DOCDB_BSON_DOUBLE: {
                double v = 0.0;
                st = docdb_bson_iter_as_double(&it, &v);
                if (st == DOCDB_OK) st = docdb_bson_append_double(&b, it.key, v);
                break;
            }
            case DOCDB_BSON_STRING: {
                const char *s = NULL;
                st = docdb_bson_iter_as_string(&it, &s, NULL);
                if (st == DOCDB_OK) st = docdb_bson_append_string(&b, it.key, s);
                break;
            }
            case DOCDB_BSON_OBJECT_ID: {
                docdb_oid_t sub_oid;
                st = docdb_bson_iter_as_oid(&it, &sub_oid);
                if (st == DOCDB_OK) st = docdb_bson_append_oid(&b, it.key, &sub_oid);
                break;
            }
            case DOCDB_BSON_DOCUMENT:
                st = docdb_bson_append_document(&b, it.key, it.val_ptr, it.val_len);
                break;
            case DOCDB_BSON_ARRAY:
                st = docdb_bson_append_array(&b, it.key, it.val_ptr, it.val_len);
                break;
            default:
                st = DOCDB_ERR_UNSUPPORTED;
                break;
        }
        if (st != DOCDB_OK) {
            docdb_bson_builder_destroy(&b);
            return st;
        }
    }

    st = docdb_bson_builder_finish(&b);
    if (st != DOCDB_OK) {
        docdb_bson_builder_destroy(&b);
        return st;
    }

    *out_buf = b.data;
    *out_len = b.size;
    return DOCDB_OK;
}

static docdb_status_t insert_storage_only(
    docdb_collection_t *col,
    const docdb_oid_t *oid,
    const uint8_t *doc_buf,
    uint32_t doc_len
) {
    if (doc_len > UINT16_MAX) return DOCDB_ERR_BOUNDS;

    docdb_rid_t existing_rid;
    docdb_status_t st = docdb_hash_idx_get(col->id_index, oid, &existing_rid);
    if (st == DOCDB_OK) return DOCDB_ERR_DUPLICATE_KEY;
    if (st != DOCDB_ERR_NOT_FOUND) return st;

    bool has_sec_key = false;
    int64_t sec_key = 0;
    if (col->sec_index && col->sec_field) {
        st = extract_int_field(doc_buf, doc_len, col->sec_field, &has_sec_key, &sec_key);
        if (st != DOCDB_OK) return st;
    }

    docdb_rid_t inserted_rid;
    st = docdb_heap_insert(&col->heap, doc_buf, (uint16_t)doc_len, &inserted_rid);
    if (st != DOCDB_OK) return st;

    st = docdb_hash_idx_insert(col->id_index, oid, inserted_rid);
    if (st != DOCDB_OK) {
        docdb_heap_delete(&col->heap, inserted_rid);
        return st;
    }

    if (has_sec_key) {
        st = docdb_btree_insert(col->sec_index, sec_key, inserted_rid);
        if (st != DOCDB_OK) {
            docdb_hash_idx_delete(col->id_index, oid);
            docdb_heap_delete(&col->heap, inserted_rid);
            return st;
        }
    }

    return DOCDB_OK;
}

static docdb_status_t delete_storage_only(
    docdb_collection_t *col,
    const docdb_oid_t *oid
) {
    docdb_rid_t rid;
    docdb_status_t st = docdb_hash_idx_get(col->id_index, oid, &rid);
    if (st != DOCDB_OK) return st;

    bool has_sec_key = false;
    int64_t sec_key = 0;
    if (col->sec_index && col->sec_field) {
        uint8_t *rec_buf = NULL;
        uint16_t rec_len = 0;
        st = docdb_heap_get(&col->heap, rid, &rec_buf, &rec_len);
        if (st == DOCDB_OK) {
            st = extract_int_field(rec_buf, rec_len, col->sec_field, &has_sec_key, &sec_key);
            free(rec_buf);
            if (st != DOCDB_OK) return st;
        }
    }

    st = docdb_heap_delete(&col->heap, rid);
    if (st != DOCDB_OK) return st;

    st = docdb_hash_idx_delete(col->id_index, oid);
    if (st != DOCDB_OK) return st;

    if (has_sec_key) {
        st = docdb_btree_delete(col->sec_index, sec_key, rid);
        if (st != DOCDB_OK && st != DOCDB_ERR_NOT_FOUND) return st;
    }

    return DOCDB_OK;
}

static docdb_status_t replay_record_cb(const docdb_wal_record_t *rec, void *user_ctx) {
    docdb_collection_t *col = (docdb_collection_t *)user_ctx;
    if (rec->op == DOCDB_WAL_OP_INSERT) {
        docdb_status_t st = insert_storage_only(col, &rec->oid, rec->doc_buf, rec->doc_len);
        if (st == DOCDB_ERR_DUPLICATE_KEY) return DOCDB_OK;
        return st;
    }
    if (rec->op == DOCDB_WAL_OP_DELETE) {
        docdb_status_t st = delete_storage_only(col, &rec->oid);
        if (st == DOCDB_ERR_NOT_FOUND) return DOCDB_OK;
        return st;
    }
    return DOCDB_ERR_CORRUPT;
}

static docdb_status_t make_wal_path(const char *db_path, char **out_wal_path) {
    size_t n = strlen(db_path);
    char *buf = (char *)malloc(n + 5U);
    if (!buf) return DOCDB_ERR_NOMEM;
    memcpy(buf, db_path, n);
    memcpy(buf + n, ".wal", 5U);
    *out_wal_path = buf;
    return DOCDB_OK;
}

docdb_status_t docdb_collection_open(
    const char *db_path,
    size_t max_frames,
    docdb_collection_t *out_col
) {
    if (!db_path || max_frames == 0U || !out_col) return DOCDB_ERR_INVALID_ARG;

    memset(out_col, 0, sizeof(*out_col));

    char *wal_path = NULL;
    docdb_status_t st = make_wal_path(db_path, &wal_path);
    if (st != DOCDB_OK) return st;

    st = docdb_pager_open(db_path, max_frames, &out_col->pager);
    if (st != DOCDB_OK) {
        free(wal_path);
        return st;
    }

    st = docdb_heap_init(&out_col->heap, out_col->pager);
    if (st != DOCDB_OK) {
        docdb_pager_close(out_col->pager);
        free(wal_path);
        memset(out_col, 0, sizeof(*out_col));
        return st;
    }

    st = docdb_hash_idx_create(128U, &out_col->id_index);
    if (st != DOCDB_OK) {
        docdb_pager_close(out_col->pager);
        free(wal_path);
        memset(out_col, 0, sizeof(*out_col));
        return st;
    }

    st = docdb_hash_idx_rebuild_from_heap(out_col->id_index, &out_col->heap);
    if (st != DOCDB_OK) {
        docdb_hash_idx_destroy(out_col->id_index);
        docdb_pager_close(out_col->pager);
        free(wal_path);
        memset(out_col, 0, sizeof(*out_col));
        return st;
    }

    st = docdb_wal_open(wal_path, &out_col->wal);
    free(wal_path);
    if (st != DOCDB_OK) {
        docdb_hash_idx_destroy(out_col->id_index);
        docdb_pager_close(out_col->pager);
        memset(out_col, 0, sizeof(*out_col));
        return st;
    }

    size_t replayed = 0U;
    st = docdb_wal_replay(out_col->wal, replay_record_cb, out_col, &replayed);
    if (st != DOCDB_OK) {
        docdb_wal_close(out_col->wal);
        docdb_hash_idx_destroy(out_col->id_index);
        docdb_pager_close(out_col->pager);
        memset(out_col, 0, sizeof(*out_col));
        return st;
    }

    if (replayed > 0U) {
        st = docdb_collection_checkpoint(out_col);
        if (st != DOCDB_OK) {
            docdb_wal_close(out_col->wal);
            docdb_hash_idx_destroy(out_col->id_index);
            docdb_pager_close(out_col->pager);
            memset(out_col, 0, sizeof(*out_col));
            return st;
        }
    }

    return DOCDB_OK;
}

void docdb_collection_drop_index(docdb_collection_t *col) {
    if (!col) return;
    if (col->sec_index) {
        docdb_btree_destroy(col->sec_index);
        col->sec_index = NULL;
    }
    free(col->sec_field);
    col->sec_field = NULL;
}

docdb_status_t docdb_collection_create_index(docdb_collection_t *col, const char *field_name) {
    if (!col || !field_name || field_name[0] == '\0') return DOCDB_ERR_INVALID_ARG;

    docdb_collection_drop_index(col);

    size_t len = strlen(field_name);
    char *copy = (char *)malloc(len + 1U);
    if (!copy) return DOCDB_ERR_NOMEM;
    memcpy(copy, field_name, len + 1U);

    docdb_btree_t *tree = NULL;
    docdb_status_t st = docdb_btree_create(&tree);
    if (st != DOCDB_OK) {
        free(copy);
        return st;
    }

    st = docdb_btree_rebuild_from_heap(tree, &col->heap, copy);
    if (st != DOCDB_OK) {
        docdb_btree_destroy(tree);
        free(copy);
        return st;
    }

    col->sec_index = tree;
    col->sec_field = copy;
    return DOCDB_OK;
}

docdb_status_t docdb_collection_checkpoint(docdb_collection_t *col) {
    if (!col || !col->pager || !col->wal) return DOCDB_ERR_INVALID_ARG;
    docdb_status_t st = docdb_pager_flush_all(col->pager);
    if (st != DOCDB_OK) return st;
    return docdb_wal_reset(col->wal);
}

docdb_status_t docdb_collection_close(docdb_collection_t *col) {
    if (!col) return DOCDB_OK;

    docdb_collection_drop_index(col);

    docdb_status_t st = DOCDB_OK;
    if (col->pager && col->wal) {
        st = docdb_collection_checkpoint(col);
    }

    docdb_status_t wal_st = docdb_wal_close(col->wal);
    col->wal = NULL;
    if (st == DOCDB_OK && wal_st != DOCDB_OK) st = wal_st;

    docdb_hash_idx_destroy(col->id_index);
    col->id_index = NULL;

    docdb_status_t pager_st = docdb_pager_close(col->pager);
    col->pager = NULL;
    if (st == DOCDB_OK && pager_st != DOCDB_OK) st = pager_st;

    return st;
}

docdb_status_t docdb_collection_insert(
    docdb_collection_t *col,
    const uint8_t *doc_buf,
    uint32_t doc_len,
    docdb_oid_t *out_oid
) {
    if (!col || !col->id_index || !col->wal || !doc_buf || doc_len < 5U) {
        return DOCDB_ERR_INVALID_ARG;
    }

    bool has_oid = false;
    docdb_oid_t oid;
    docdb_status_t st = extract_oid(doc_buf, doc_len, &has_oid, &oid);
    if (st != DOCDB_OK) return st;

    uint8_t *final_buf = NULL;
    uint32_t final_len = 0U;
    bool allocated_final = false;

    if (!has_oid) {
        st = docdb_oid_generate(&oid);
        if (st != DOCDB_OK) return st;

        st = prepend_oid_to_doc(doc_buf, doc_len, &oid, &final_buf, &final_len);
        if (st != DOCDB_OK) return st;
        allocated_final = true;
    } else {
        final_buf = (uint8_t *)doc_buf;
        final_len = doc_len;
    }

    if (final_len > UINT16_MAX) {
        if (allocated_final) free(final_buf);
        return DOCDB_ERR_BOUNDS;
    }

    docdb_rid_t dummy_rid;
    st = docdb_hash_idx_get(col->id_index, &oid, &dummy_rid);
    if (st == DOCDB_OK) {
        if (allocated_final) free(final_buf);
        return DOCDB_ERR_DUPLICATE_KEY;
    }
    if (st != DOCDB_ERR_NOT_FOUND) {
        if (allocated_final) free(final_buf);
        return st;
    }

    st = docdb_wal_append_insert(col->wal, &oid, final_buf, final_len);
    if (st != DOCDB_OK) {
        if (allocated_final) free(final_buf);
        return st;
    }

    st = insert_storage_only(col, &oid, final_buf, final_len);
    if (allocated_final) free(final_buf);
    if (st != DOCDB_OK) return st;

    if (out_oid) *out_oid = oid;
    return DOCDB_OK;
}

docdb_status_t docdb_collection_find_by_id(
    docdb_collection_t *col,
    const docdb_oid_t *oid,
    uint8_t **out_buf,
    uint16_t *out_len
) {
    if (!col || !col->id_index || !oid || !out_buf || !out_len) return DOCDB_ERR_INVALID_ARG;

    docdb_rid_t rid;
    docdb_status_t st = docdb_hash_idx_get(col->id_index, oid, &rid);
    if (st != DOCDB_OK) return st;

    return docdb_heap_get(&col->heap, rid, out_buf, out_len);
}

docdb_status_t docdb_collection_update_by_id(
    docdb_collection_t *col,
    const docdb_oid_t *oid,
    const docdb_update_spec_t *specs,
    size_t num_specs
) {
    if (!col || !col->id_index || !col->wal || !oid || (num_specs > 0U && !specs)) {
        return DOCDB_ERR_INVALID_ARG;
    }

    docdb_rid_t old_rid;
    docdb_status_t st = docdb_hash_idx_get(col->id_index, oid, &old_rid);
    if (st != DOCDB_OK) return st;

    uint8_t *old_buf = NULL;
    uint16_t old_len = 0;
    st = docdb_heap_get(&col->heap, old_rid, &old_buf, &old_len);
    if (st != DOCDB_OK) return st;

    uint8_t *updated_buf = NULL;
    uint32_t updated_len = 0;
    st = docdb_update_apply(old_buf, old_len, specs, num_specs, &updated_buf, &updated_len);
    free(old_buf);
    if (st != DOCDB_OK) return st;

    if (updated_len > UINT16_MAX) {
        free(updated_buf);
        return DOCDB_ERR_BOUNDS;
    }

    st = docdb_wal_append_delete(col->wal, oid);
    if (st != DOCDB_OK) {
        free(updated_buf);
        return st;
    }

    st = docdb_wal_append_insert(col->wal, oid, updated_buf, updated_len);
    if (st != DOCDB_OK) {
        free(updated_buf);
        return st;
    }

    st = delete_storage_only(col, oid);
    if (st != DOCDB_OK) {
        free(updated_buf);
        return st;
    }

    st = insert_storage_only(col, oid, updated_buf, updated_len);
    free(updated_buf);
    return st;
}

docdb_status_t docdb_collection_delete_by_id(
    docdb_collection_t *col,
    const docdb_oid_t *oid
) {
    if (!col || !col->id_index || !col->wal || !oid) return DOCDB_ERR_INVALID_ARG;

    docdb_rid_t dummy_rid;
    docdb_status_t st = docdb_hash_idx_get(col->id_index, oid, &dummy_rid);
    if (st != DOCDB_OK) return st;

    st = docdb_wal_append_delete(col->wal, oid);
    if (st != DOCDB_OK) return st;

    return delete_storage_only(col, oid);
}

typedef struct {
    const docdb_predicate_t *pred;
    docdb_find_cb            cb;
    void                    *user_ctx;
} find_ctx_t;

static docdb_status_t heap_find_cb(
    docdb_rid_t rid,
    const uint8_t *rec_data,
    uint16_t rec_len,
    void *user_ctx
) {
    (void)rid;
    find_ctx_t *fctx = (find_ctx_t *)user_ctx;
    if (!fctx->pred) {
        return fctx->cb(rec_data, rec_len, fctx->user_ctx);
    }

    bool matched = false;
    docdb_status_t st = docdb_filter_eval(rec_data, rec_len, fctx->pred, &matched);
    if (st != DOCDB_OK) return st;
    if (!matched) return DOCDB_OK;

    return fctx->cb(rec_data, rec_len, fctx->user_ctx);
}

typedef struct {
    docdb_collection_t      *col;
    const docdb_predicate_t *pred;
    docdb_find_cb            cb;
    void                    *user_ctx;
} sec_scan_ctx_t;

static docdb_status_t sec_rid_cb(int64_t key, docdb_rid_t rid, void *user_ctx) {
    (void)key;
    sec_scan_ctx_t *sctx = (sec_scan_ctx_t *)user_ctx;
    uint8_t *rec_buf = NULL;
    uint16_t rec_len = 0;
    docdb_status_t st = docdb_heap_get(&sctx->col->heap, rid, &rec_buf, &rec_len);
    if (st != DOCDB_OK) return st;

    bool matched = true;
    if (sctx->pred) {
        st = docdb_filter_eval(rec_buf, rec_len, sctx->pred, &matched);
    }

    if (st == DOCDB_OK && matched) {
        st = sctx->cb(rec_buf, rec_len, sctx->user_ctx);
    }

    free(rec_buf);
    return st;
}

static bool can_use_sec_index(
    const docdb_collection_t *col,
    const docdb_predicate_t *pred,
    bool *out_has_min,
    int64_t *out_min,
    bool *out_has_max,
    int64_t *out_max
) {
    if (!col || !col->sec_index || !col->sec_field || !pred || !pred->field) {
        return false;
    }
    if (strcmp(pred->field, col->sec_field) != 0) {
        return false;
    }

    int64_t val = 0;
    if (pred->expected.kind == DOCDB_VAL_INT32) {
        val = (int64_t)pred->expected.as.i32;
    } else if (pred->expected.kind == DOCDB_VAL_INT64) {
        val = pred->expected.as.i64;
    } else {
        return false;
    }

    *out_has_min = false;
    *out_has_max = false;
    *out_min = 0;
    *out_max = 0;

    switch (pred->op) {
        case DOCDB_OP_EQ:
            *out_has_min = true;
            *out_min = val;
            *out_has_max = true;
            *out_max = val;
            return true;
        case DOCDB_OP_GTE:
            *out_has_min = true;
            *out_min = val;
            return true;
        case DOCDB_OP_GT:
            if (val == INT64_MAX) return false;
            *out_has_min = true;
            *out_min = val + 1;
            return true;
        case DOCDB_OP_LTE:
            *out_has_max = true;
            *out_max = val;
            return true;
        case DOCDB_OP_LT:
            if (val == INT64_MIN) return false;
            *out_has_max = true;
            *out_max = val - 1;
            return true;
        default:
            return false;
    }
}

docdb_status_t docdb_collection_find(
    docdb_collection_t *col,
    const docdb_predicate_t *pred,
    docdb_find_cb cb,
    void *user_ctx
) {
    if (!col || !cb) return DOCDB_ERR_INVALID_ARG;

    bool has_min = false;
    int64_t min_k = 0;
    bool has_max = false;
    int64_t max_k = 0;
    if (can_use_sec_index(col, pred, &has_min, &min_k, &has_max, &max_k)) {
        sec_scan_ctx_t sctx = {
            .col = col,
            .pred = pred,
            .cb = cb,
            .user_ctx = user_ctx
        };
        return docdb_btree_range_scan(col->sec_index, has_min, min_k, has_max, max_k, sec_rid_cb, &sctx);
    }

    find_ctx_t fctx = {
        .pred = pred,
        .cb = cb,
        .user_ctx = user_ctx
    };
    return docdb_heap_scan(&col->heap, heap_find_cb, &fctx);
}