#include "docdb/query/update.h"
#include <stdlib.h>
#include <string.h>

static docdb_status_t append_val(docdb_bson_builder_t *b, const char *key, docdb_val_t v) {
    switch (v.kind) {
        case DOCDB_VAL_NULL:
            return docdb_bson_append_null(b, key);
        case DOCDB_VAL_BOOL:
            return docdb_bson_append_bool(b, key, v.as.b);
        case DOCDB_VAL_INT32:
            return docdb_bson_append_int32(b, key, v.as.i32);
        case DOCDB_VAL_INT64:
            return docdb_bson_append_int64(b, key, v.as.i64);
        case DOCDB_VAL_DOUBLE:
            return docdb_bson_append_double(b, key, v.as.f64);
        case DOCDB_VAL_STRING: {
            if (!v.as.str.ptr) return DOCDB_ERR_INVALID_ARG;
            char *tmp = (char *)malloc((size_t)v.as.str.len + 1U);
            if (!tmp) return DOCDB_ERR_NOMEM;
            memcpy(tmp, v.as.str.ptr, v.as.str.len);
            tmp[v.as.str.len] = '\0';
            docdb_status_t st = docdb_bson_append_string(b, key, tmp);
            free(tmp);
            return st;
        }
        case DOCDB_VAL_OID:
            return docdb_bson_append_oid(b, key, &v.as.oid);
        default:
            return DOCDB_ERR_UNSUPPORTED;
    }
}

static docdb_status_t copy_iter_element(docdb_bson_builder_t *b, const docdb_bson_iter_t *it) {
    switch (it->type) {
        case DOCDB_BSON_NULL:
            return docdb_bson_append_null(b, it->key);
        case DOCDB_BSON_BOOL: {
            bool v = false;
            docdb_status_t st = docdb_bson_iter_as_bool(it, &v);
            return (st == DOCDB_OK) ? docdb_bson_append_bool(b, it->key, v) : st;
        }
        case DOCDB_BSON_INT32: {
            int32_t v = 0;
            docdb_status_t st = docdb_bson_iter_as_int32(it, &v);
            return (st == DOCDB_OK) ? docdb_bson_append_int32(b, it->key, v) : st;
        }
        case DOCDB_BSON_INT64: {
            int64_t v = 0;
            docdb_status_t st = docdb_bson_iter_as_int64(it, &v);
            return (st == DOCDB_OK) ? docdb_bson_append_int64(b, it->key, v) : st;
        }
        case DOCDB_BSON_DOUBLE: {
            double v = 0.0;
            docdb_status_t st = docdb_bson_iter_as_double(it, &v);
            return (st == DOCDB_OK) ? docdb_bson_append_double(b, it->key, v) : st;
        }
        case DOCDB_BSON_STRING: {
            const char *s = NULL;
            docdb_status_t st = docdb_bson_iter_as_string(it, &s, NULL);
            return (st == DOCDB_OK) ? docdb_bson_append_string(b, it->key, s) : st;
        }
        case DOCDB_BSON_OBJECT_ID: {
            docdb_oid_t oid;
            docdb_status_t st = docdb_bson_iter_as_oid(it, &oid);
            return (st == DOCDB_OK) ? docdb_bson_append_oid(b, it->key, &oid) : st;
        }
        case DOCDB_BSON_DOCUMENT:
            return docdb_bson_append_document(b, it->key, it->val_ptr, it->val_len);
        case DOCDB_BSON_ARRAY:
            return docdb_bson_append_array(b, it->key, it->val_ptr, it->val_len);
        default:
            return DOCDB_ERR_UNSUPPORTED;
    }
}

static bool is_numeric_val(docdb_val_kind_t k) {
    return k == DOCDB_VAL_INT32 || k == DOCDB_VAL_INT64 || k == DOCDB_VAL_DOUBLE;
}

static docdb_status_t apply_inc_to_iter(
    docdb_bson_builder_t *b,
    const docdb_bson_iter_t *it,
    docdb_val_t delta
) {
    if (!is_numeric_val(delta.kind)) return DOCDB_ERR_INVALID_ARG;

    if (it->type == DOCDB_BSON_INT32) {
        int32_t cur = 0;
        docdb_status_t st = docdb_bson_iter_as_int32(it, &cur);
        if (st != DOCDB_OK) return st;

        if (delta.kind == DOCDB_VAL_INT32) {
            return docdb_bson_append_int32(b, it->key, cur + delta.as.i32);
        }
        if (delta.kind == DOCDB_VAL_INT64) {
            return docdb_bson_append_int64(b, it->key, (int64_t)cur + delta.as.i64);
        }
        return docdb_bson_append_double(b, it->key, (double)cur + delta.as.f64);
    }

    if (it->type == DOCDB_BSON_INT64) {
        int64_t cur = 0;
        docdb_status_t st = docdb_bson_iter_as_int64(it, &cur);
        if (st != DOCDB_OK) return st;

        if (delta.kind == DOCDB_VAL_INT32) {
            return docdb_bson_append_int64(b, it->key, cur + (int64_t)delta.as.i32);
        }
        if (delta.kind == DOCDB_VAL_INT64) {
            return docdb_bson_append_int64(b, it->key, cur + delta.as.i64);
        }
        return docdb_bson_append_double(b, it->key, (double)cur + delta.as.f64);
    }

    if (it->type == DOCDB_BSON_DOUBLE) {
        double cur = 0.0;
        docdb_status_t st = docdb_bson_iter_as_double(it, &cur);
        if (st != DOCDB_OK) return st;

        double add = (delta.kind == DOCDB_VAL_INT32) ? (double)delta.as.i32 :
                     (delta.kind == DOCDB_VAL_INT64) ? (double)delta.as.i64 : delta.as.f64;
        return docdb_bson_append_double(b, it->key, cur + add);
    }

    return DOCDB_ERR_INVALID_ARG;
}

static int find_spec_index(const docdb_update_spec_t *specs, size_t num_specs, const char *key) {
    for (size_t i = 0; i < num_specs; ++i) {
        if (strcmp(specs[i].field, key) == 0) {
            return (int)i;
        }
    }
    return -1;
}

docdb_status_t docdb_update_apply(
    const uint8_t *doc_buf,
    uint32_t doc_len,
    const docdb_update_spec_t *specs,
    size_t num_specs,
    uint8_t **out_buf,
    uint32_t *out_len
) {
    if (!doc_buf || doc_len < 5U || !out_buf || !out_len) return DOCDB_ERR_INVALID_ARG;
    if (num_specs > 0U && !specs) return DOCDB_ERR_INVALID_ARG;

    for (size_t i = 0; i < num_specs; ++i) {
        if (!specs[i].field || specs[i].field[0] == '\0') return DOCDB_ERR_INVALID_ARG;
        if (specs[i].op == DOCDB_UPD_UNSET && strcmp(specs[i].field, "_id") == 0) {
            return DOCDB_ERR_INVALID_ARG;
        }
        if (specs[i].op == DOCDB_UPD_INC && !is_numeric_val(specs[i].val.kind)) {
            return DOCDB_ERR_INVALID_ARG;
        }
    }

    bool *seen = NULL;
    if (num_specs > 0U) {
        seen = (bool *)calloc(num_specs, sizeof(bool));
        if (!seen) return DOCDB_ERR_NOMEM;
    }

    docdb_bson_builder_t b;
    docdb_status_t st = docdb_bson_builder_init(&b, doc_len + 64U);
    if (st != DOCDB_OK) {
        free(seen);
        return st;
    }

    docdb_bson_iter_t it;
    st = docdb_bson_iter_init(&it, doc_buf, doc_len);
    if (st != DOCDB_OK) {
        docdb_bson_builder_destroy(&b);
        free(seen);
        return st;
    }

    while (true) {
        bool has_next = false;
        st = docdb_bson_iter_next(&it, &has_next);
        if (st != DOCDB_OK) {
            docdb_bson_builder_destroy(&b);
            free(seen);
            return st;
        }
        if (!has_next) break;

        int idx = find_spec_index(specs, num_specs, it.key);
        if (idx < 0) {
            st = copy_iter_element(&b, &it);
        } else {
            seen[idx] = true;
            const docdb_update_spec_t *sp = &specs[idx];
            if (sp->op == DOCDB_UPD_UNSET) {
                st = DOCDB_OK;
            } else if (sp->op == DOCDB_UPD_SET) {
                st = append_val(&b, it.key, sp->val);
            } else {
                st = apply_inc_to_iter(&b, &it, sp->val);
            }
        }

        if (st != DOCDB_OK) {
            docdb_bson_builder_destroy(&b);
            free(seen);
            return st;
        }
    }

    for (size_t i = 0; i < num_specs; ++i) {
        if (!seen[i]) {
            if (specs[i].op == DOCDB_UPD_SET) {
                st = append_val(&b, specs[i].field, specs[i].val);
            } else if (specs[i].op == DOCDB_UPD_INC) {
                st = append_val(&b, specs[i].field, specs[i].val);
            }
            if (st != DOCDB_OK) {
                docdb_bson_builder_destroy(&b);
                free(seen);
                return st;
            }
        }
    }

    free(seen);

    st = docdb_bson_builder_finish(&b);
    if (st != DOCDB_OK) {
        docdb_bson_builder_destroy(&b);
        return st;
    }

    *out_buf = b.data;
    *out_len = b.size;
    return DOCDB_OK;
}