#include "docdb/query/filter.h"
#include <string.h>

static bool is_numeric(docdb_val_kind_t k) {
    return k == DOCDB_VAL_INT32 || k == DOCDB_VAL_INT64 || k == DOCDB_VAL_DOUBLE;
}

static double to_double(docdb_val_t v) {
    switch (v.kind) {
        case DOCDB_VAL_INT32:  return (double)v.as.i32;
        case DOCDB_VAL_INT64:  return (double)v.as.i64;
        case DOCDB_VAL_DOUBLE: return v.as.f64;
        default:               return 0.0;
    }
}

static docdb_status_t iter_to_val(const docdb_bson_iter_t *it, docdb_val_t *out) {
    memset(out, 0, sizeof(*out));
    switch (it->type) {
        case DOCDB_BSON_NULL:
            out->kind = DOCDB_VAL_NULL;
            return DOCDB_OK;
        case DOCDB_BSON_BOOL:
            out->kind = DOCDB_VAL_BOOL;
            return docdb_bson_iter_as_bool(it, &out->as.b);
        case DOCDB_BSON_INT32:
            out->kind = DOCDB_VAL_INT32;
            return docdb_bson_iter_as_int32(it, &out->as.i32);
        case DOCDB_BSON_INT64:
            out->kind = DOCDB_VAL_INT64;
            return docdb_bson_iter_as_int64(it, &out->as.i64);
        case DOCDB_BSON_DOUBLE:
            out->kind = DOCDB_VAL_DOUBLE;
            return docdb_bson_iter_as_double(it, &out->as.f64);
        case DOCDB_BSON_STRING:
            out->kind = DOCDB_VAL_STRING;
            return docdb_bson_iter_as_string(it, &out->as.str.ptr, &out->as.str.len);
        case DOCDB_BSON_OBJECT_ID:
            out->kind = DOCDB_VAL_OID;
            return docdb_bson_iter_as_oid(it, &out->as.oid);
        default:
            return DOCDB_ERR_UNSUPPORTED;
    }
}

static int compare_numeric_exact_or_float(docdb_val_t a, docdb_val_t b) {
    if (a.kind != DOCDB_VAL_DOUBLE && b.kind != DOCDB_VAL_DOUBLE) {
        int64_t ia = (a.kind == DOCDB_VAL_INT32) ? (int64_t)a.as.i32 : a.as.i64;
        int64_t ib = (b.kind == DOCDB_VAL_INT32) ? (int64_t)b.as.i32 : b.as.i64;
        if (ia < ib) return -1;
        if (ia > ib) return 1;
        return 0;
    }

    double da = to_double(a);
    double db = to_double(b);
    if (da < db) return -1;
    if (da > db) return 1;
    return 0;
}

static bool eval_equality(docdb_val_t actual, docdb_val_t expected) {
    if (is_numeric(actual.kind) && is_numeric(expected.kind)) {
        return compare_numeric_exact_or_float(actual, expected) == 0;
    }
    if (actual.kind != expected.kind) {
        return false;
    }
    switch (actual.kind) {
        case DOCDB_VAL_NULL:
            return true;
        case DOCDB_VAL_BOOL:
            return actual.as.b == expected.as.b;
        case DOCDB_VAL_STRING:
            if (actual.as.str.len != expected.as.str.len) return false;
            return memcmp(actual.as.str.ptr, expected.as.str.ptr, actual.as.str.len) == 0;
        case DOCDB_VAL_OID:
            return memcmp(actual.as.oid.bytes, expected.as.oid.bytes, 12U) == 0;
        default:
            return false;
    }
}

static bool eval_ordering(docdb_val_t actual, docdb_val_t expected, docdb_cmp_op_t op) {
    if (is_numeric(actual.kind) && is_numeric(expected.kind)) {
        int cmp = compare_numeric_exact_or_float(actual, expected);
        switch (op) {
            case DOCDB_OP_GT:  return cmp > 0;
            case DOCDB_OP_GTE: return cmp >= 0;
            case DOCDB_OP_LT:  return cmp < 0;
            case DOCDB_OP_LTE: return cmp <= 0;
            default:           return false;
        }
    }

    if (actual.kind == DOCDB_VAL_STRING && expected.kind == DOCDB_VAL_STRING) {
        size_t min_len = actual.as.str.len < expected.as.str.len ? actual.as.str.len : expected.as.str.len;
        int cmp = memcmp(actual.as.str.ptr, expected.as.str.ptr, min_len);
        if (cmp == 0 && actual.as.str.len != expected.as.str.len) {
            cmp = (actual.as.str.len < expected.as.str.len) ? -1 : 1;
        }
        switch (op) {
            case DOCDB_OP_GT:  return cmp > 0;
            case DOCDB_OP_GTE: return cmp >= 0;
            case DOCDB_OP_LT:  return cmp < 0;
            case DOCDB_OP_LTE: return cmp <= 0;
            default:           return false;
        }
    }

    return false;
}

docdb_status_t docdb_filter_eval(
    const uint8_t *doc_buf,
    uint32_t doc_len,
    const docdb_predicate_t *pred,
    bool *out_matched
) {
    if (!doc_buf || doc_len < 5U || !pred || !pred->field || !out_matched) {
        return DOCDB_ERR_INVALID_ARG;
    }
    *out_matched = false;

    docdb_bson_iter_t it;
    docdb_status_t st = docdb_bson_iter_init(&it, doc_buf, doc_len);
    if (st != DOCDB_OK) return st;

    bool found = false;
    st = docdb_bson_iter_find(&it, pred->field, &found);
    if (st != DOCDB_OK) return st;

    if (pred->op == DOCDB_OP_EXISTS) {
        *out_matched = (found == pred->expected.as.b);
        return DOCDB_OK;
    }

    if (!found) {
        *out_matched = (pred->op == DOCDB_OP_NE);
        return DOCDB_OK;
    }

    docdb_val_t actual;
    st = iter_to_val(&it, &actual);
    if (st != DOCDB_OK) return st;

    if (pred->op == DOCDB_OP_EQ) {
        *out_matched = eval_equality(actual, pred->expected);
        return DOCDB_OK;
    }
    if (pred->op == DOCDB_OP_NE) {
        *out_matched = !eval_equality(actual, pred->expected);
        return DOCDB_OK;
    }

    *out_matched = eval_ordering(actual, pred->expected, pred->op);
    return DOCDB_OK;
}