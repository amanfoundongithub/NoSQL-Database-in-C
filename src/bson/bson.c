#include "docdb/bson.h"
#include <stdlib.h>
#include <string.h>

#define DOCDB_BSON_DEFAULT_CAP 256U

static uint32_t read_u32_le(const uint8_t *p) {
    uint32_t v = 0;
    memcpy(&v, p, sizeof(v));
    return v;
}

static void write_u32_le(uint8_t *p, uint32_t v) {
    memcpy(p, &v, sizeof(v));
}

static docdb_status_t ensure_cap(docdb_bson_builder_t *b, uint32_t extra) {
    if (!b || b->finished) return DOCDB_ERR_INVALID_ARG;
    if (extra > DOCDB_BSON_MAX_DOC_SIZE - b->size) return DOCDB_ERR_BOUNDS;

    uint32_t needed = b->size + extra;
    if (needed <= b->capacity) return DOCDB_OK;

    uint32_t new_cap = b->capacity ? b->capacity : DOCDB_BSON_DEFAULT_CAP;
    while (new_cap < needed) {
        if (new_cap > DOCDB_BSON_MAX_DOC_SIZE / 2U) {
            new_cap = DOCDB_BSON_MAX_DOC_SIZE;
            break;
        }
        new_cap *= 2U;
    }

    if (new_cap < needed) return DOCDB_ERR_BOUNDS;

    uint8_t *grown = (uint8_t *)realloc(b->data, new_cap);
    if (!grown) return DOCDB_ERR_NOMEM;

    b->data = grown;
    b->capacity = new_cap;
    return DOCDB_OK;
}

static docdb_status_t append_element_hdr(docdb_bson_builder_t *b, docdb_bson_type_t type, const char *key, uint32_t payload_len) {
    if (!b || !key || b->finished) return DOCDB_ERR_INVALID_ARG;
    if (key[0] == '\0') return DOCDB_ERR_INVALID_ARG;

    size_t klen_with_nul = strlen(key) + 1U;
    if (klen_with_nul > UINT32_MAX - 1U - payload_len) return DOCDB_ERR_BOUNDS;

    uint32_t total_extra = 1U + (uint32_t)klen_with_nul + payload_len;
    docdb_status_t st = ensure_cap(b, total_extra);
    if (st != DOCDB_OK) return st;

    b->data[b->size++] = (uint8_t)type;
    memcpy(b->data + b->size, key, klen_with_nul);
    b->size += (uint32_t)klen_with_nul;
    return DOCDB_OK;
}

docdb_status_t docdb_bson_builder_init(docdb_bson_builder_t *b, uint32_t initial_cap) {
    if (!b) return DOCDB_ERR_INVALID_ARG;

    uint32_t cap = initial_cap >= DOCDB_BSON_DEFAULT_CAP ? initial_cap : DOCDB_BSON_DEFAULT_CAP;
    if (cap > DOCDB_BSON_MAX_DOC_SIZE) return DOCDB_ERR_BOUNDS;

    uint8_t *buf = (uint8_t *)malloc(cap);
    if (!buf) return DOCDB_ERR_NOMEM;

    memset(buf, 0, 4);
    b->data = buf;
    b->size = 4;
    b->capacity = cap;
    b->finished = false;
    return DOCDB_OK;
}

void docdb_bson_builder_destroy(docdb_bson_builder_t *b) {
    if (!b) return;
    free(b->data);
    b->data = NULL;
    b->size = 0;
    b->capacity = 0;
    b->finished = false;
}

docdb_status_t docdb_bson_builder_finish(docdb_bson_builder_t *b) {
    if (!b || !b->data) return DOCDB_ERR_INVALID_ARG;
    if (b->finished) return DOCDB_OK;

    docdb_status_t st = ensure_cap(b, 1U);
    if (st != DOCDB_OK) return st;

    b->data[b->size++] = 0x00U;
    write_u32_le(b->data, b->size);
    b->finished = true;
    return DOCDB_OK;
}

docdb_status_t docdb_bson_append_null(docdb_bson_builder_t *b, const char *key) {
    return append_element_hdr(b, DOCDB_BSON_NULL, key, 0U);
}

docdb_status_t docdb_bson_append_bool(docdb_bson_builder_t *b, const char *key, bool val) {
    docdb_status_t st = append_element_hdr(b, DOCDB_BSON_BOOL, key, 1U);
    if (st != DOCDB_OK) return st;
    b->data[b->size++] = val ? 0x01U : 0x00U;
    return DOCDB_OK;
}

docdb_status_t docdb_bson_append_int32(docdb_bson_builder_t *b, const char *key, int32_t val) {
    docdb_status_t st = append_element_hdr(b, DOCDB_BSON_INT32, key, 4U);
    if (st != DOCDB_OK) return st;
    memcpy(b->data + b->size, &val, sizeof(val));
    b->size += 4U;
    return DOCDB_OK;
}

docdb_status_t docdb_bson_append_int64(docdb_bson_builder_t *b, const char *key, int64_t val) {
    docdb_status_t st = append_element_hdr(b, DOCDB_BSON_INT64, key, 8U);
    if (st != DOCDB_OK) return st;
    memcpy(b->data + b->size, &val, sizeof(val));
    b->size += 8U;
    return DOCDB_OK;
}

docdb_status_t docdb_bson_append_double(docdb_bson_builder_t *b, const char *key, double val) {
    docdb_status_t st = append_element_hdr(b, DOCDB_BSON_DOUBLE, key, 8U);
    if (st != DOCDB_OK) return st;
    memcpy(b->data + b->size, &val, sizeof(val));
    b->size += 8U;
    return DOCDB_OK;
}

docdb_status_t docdb_bson_append_string(docdb_bson_builder_t *b, const char *key, const char *str) {
    if (!str) return DOCDB_ERR_INVALID_ARG;
    size_t slen = strlen(str);
    if (slen > UINT32_MAX - 1U) return DOCDB_ERR_BOUNDS;

    uint32_t wire_str_len = (uint32_t)slen + 1U;
    docdb_status_t st = append_element_hdr(b, DOCDB_BSON_STRING, key, 4U + wire_str_len);
    if (st != DOCDB_OK) return st;

    write_u32_le(b->data + b->size, wire_str_len);
    b->size += 4U;
    memcpy(b->data + b->size, str, wire_str_len);
    b->size += wire_str_len;
    return DOCDB_OK;
}

docdb_status_t docdb_bson_append_oid(docdb_bson_builder_t *b, const char *key, const docdb_oid_t *oid) {
    if (!oid) return DOCDB_ERR_INVALID_ARG;
    docdb_status_t st = append_element_hdr(b, DOCDB_BSON_OBJECT_ID, key, 12U);
    if (st != DOCDB_OK) return st;

    memcpy(b->data + b->size, oid->bytes, 12U);
    b->size += 12U;
    return DOCDB_OK;
}

static docdb_status_t append_embedded(docdb_bson_builder_t *b, docdb_bson_type_t type, const char *key, const uint8_t *doc_bytes, uint32_t doc_len) {
    if (!doc_bytes || doc_len < 5U || doc_len > DOCDB_BSON_MAX_DOC_SIZE) return DOCDB_ERR_INVALID_ARG;
    uint32_t declared = read_u32_le(doc_bytes);
    if (declared != doc_len || doc_bytes[doc_len - 1U] != 0x00U) return DOCDB_ERR_CORRUPT;

    docdb_status_t st = append_element_hdr(b, type, key, doc_len);
    if (st != DOCDB_OK) return st;

    memcpy(b->data + b->size, doc_bytes, doc_len);
    b->size += doc_len;
    return DOCDB_OK;
}

docdb_status_t docdb_bson_append_document(docdb_bson_builder_t *b, const char *key, const uint8_t *doc_bytes, uint32_t doc_len) {
    return append_embedded(b, DOCDB_BSON_DOCUMENT, key, doc_bytes, doc_len);
}

docdb_status_t docdb_bson_append_array(docdb_bson_builder_t *b, const char *key, const uint8_t *arr_bytes, uint32_t arr_len) {
    return append_embedded(b, DOCDB_BSON_ARRAY, key, arr_bytes, arr_len);
}

docdb_status_t docdb_bson_iter_init(docdb_bson_iter_t *iter, const uint8_t *buf, uint32_t buf_len) {
    if (!iter || !buf || buf_len < 5U) return DOCDB_ERR_INVALID_ARG;

    uint32_t doc_size = read_u32_le(buf);
    if (doc_size < 5U || doc_size > buf_len || doc_size > DOCDB_BSON_MAX_DOC_SIZE) {
        return DOCDB_ERR_CORRUPT;
    }
    if (buf[doc_size - 1U] != 0x00U) {
        return DOCDB_ERR_CORRUPT;
    }

    iter->buf = buf;
    iter->buf_len = buf_len;
    iter->doc_size = doc_size;
    iter->pos = 4U;
    iter->type = DOCDB_BSON_NULL;
    iter->key = NULL;
    iter->val_ptr = NULL;
    iter->val_len = 0U;
    return DOCDB_OK;
}

docdb_status_t docdb_bson_iter_next(docdb_bson_iter_t *iter, bool *has_next) {
    if (!iter || !has_next || !iter->buf) return DOCDB_ERR_INVALID_ARG;
    *has_next = false;

    if (iter->pos >= iter->doc_size) return DOCDB_ERR_CORRUPT;
    if (iter->pos == iter->doc_size - 1U) {
        if (iter->buf[iter->pos] != 0x00U) return DOCDB_ERR_CORRUPT;
        return DOCDB_OK;
    }

    uint8_t raw_type = iter->buf[iter->pos++];
    if (raw_type == 0x00U) {
        if (iter->pos != iter->doc_size) return DOCDB_ERR_CORRUPT;
        return DOCDB_OK;
    }

    const char *key_start = (const char *)(iter->buf + iter->pos);
    uint32_t key_end = iter->pos;
    while (key_end < iter->doc_size - 1U && iter->buf[key_end] != 0x00U) {
        key_end++;
    }
    if (key_end >= iter->doc_size - 1U || iter->buf[key_end] != 0x00U) {
        return DOCDB_ERR_CORRUPT;
    }

    uint32_t val_start = key_end + 1U;
    uint32_t rem = (iter->doc_size - 1U) - val_start;
    uint32_t val_len = 0U;
    const uint8_t *val_ptr = iter->buf + val_start;
    uint32_t next_pos = 0U;

    switch ((docdb_bson_type_t)raw_type) {
        case DOCDB_BSON_NULL:
            val_len = 0U;
            next_pos = val_start;
            break;
        case DOCDB_BSON_BOOL:
            if (rem < 1U || (val_ptr[0] != 0x00U && val_ptr[0] != 0x01U)) return DOCDB_ERR_CORRUPT;
            val_len = 1U;
            next_pos = val_start + 1U;
            break;
        case DOCDB_BSON_INT32:
            if (rem < 4U) return DOCDB_ERR_CORRUPT;
            val_len = 4U;
            next_pos = val_start + 4U;
            break;
        case DOCDB_BSON_INT64:
        case DOCDB_BSON_DOUBLE:
            if (rem < 8U) return DOCDB_ERR_CORRUPT;
            val_len = 8U;
            next_pos = val_start + 8U;
            break;
        case DOCDB_BSON_OBJECT_ID:
            if (rem < 12U) return DOCDB_ERR_CORRUPT;
            val_len = 12U;
            next_pos = val_start + 12U;
            break;
        case DOCDB_BSON_STRING: {
            if (rem < 5U) return DOCDB_ERR_CORRUPT;
            uint32_t slen = read_u32_le(val_ptr);
            if (slen < 1U || slen > rem - 4U) return DOCDB_ERR_CORRUPT;
            if (val_ptr[4U + slen - 1U] != 0x00U) return DOCDB_ERR_CORRUPT;
            val_ptr = val_ptr + 4U;
            val_len = slen - 1U; /* Length excluding NUL terminator */
            next_pos = val_start + 4U + slen;
            break;
        }
        case DOCDB_BSON_DOCUMENT:
        case DOCDB_BSON_ARRAY: {
            if (rem < 5U) return DOCDB_ERR_CORRUPT;
            uint32_t sub_len = read_u32_le(val_ptr);
            if (sub_len < 5U || sub_len > rem) return DOCDB_ERR_CORRUPT;
            if (val_ptr[sub_len - 1U] != 0x00U) return DOCDB_ERR_CORRUPT;
            val_len = sub_len;
            next_pos = val_start + sub_len;
            break;
        }
        default:
            return DOCDB_ERR_UNSUPPORTED;
    }

    iter->type = (docdb_bson_type_t)raw_type;
    iter->key = key_start;
    iter->val_ptr = val_ptr;
    iter->val_len = val_len;
    iter->pos = next_pos;
    *has_next = true;
    return DOCDB_OK;
}

docdb_status_t docdb_bson_iter_find(docdb_bson_iter_t *iter, const char *target_key, bool *found) {
    if (!iter || !target_key || !found) return DOCDB_ERR_INVALID_ARG;
    *found = false;

    while (true) {
        bool has_next = false;
        docdb_status_t st = docdb_bson_iter_next(iter, &has_next);
        if (st != DOCDB_OK) return st;
        if (!has_next) return DOCDB_OK;
        if (strcmp(iter->key, target_key) == 0) {
            *found = true;
            return DOCDB_OK;
        }
    }
}

docdb_status_t docdb_bson_iter_as_bool(const docdb_bson_iter_t *iter, bool *out) {
    if (!iter || !out || !iter->val_ptr) return DOCDB_ERR_INVALID_ARG;
    if (iter->type != DOCDB_BSON_BOOL || iter->val_len != 1U) return DOCDB_ERR_CORRUPT;
    *out = (iter->val_ptr[0] != 0x00U);
    return DOCDB_OK;
}

docdb_status_t docdb_bson_iter_as_int32(const docdb_bson_iter_t *iter, int32_t *out) {
    if (!iter || !out || !iter->val_ptr) return DOCDB_ERR_INVALID_ARG;
    if (iter->type != DOCDB_BSON_INT32 || iter->val_len != 4U) return DOCDB_ERR_CORRUPT;
    memcpy(out, iter->val_ptr, sizeof(*out));
    return DOCDB_OK;
}

docdb_status_t docdb_bson_iter_as_int64(const docdb_bson_iter_t *iter, int64_t *out) {
    if (!iter || !out || !iter->val_ptr) return DOCDB_ERR_INVALID_ARG;
    if (iter->type != DOCDB_BSON_INT64 || iter->val_len != 8U) return DOCDB_ERR_CORRUPT;
    memcpy(out, iter->val_ptr, sizeof(*out));
    return DOCDB_OK;
}

docdb_status_t docdb_bson_iter_as_double(const docdb_bson_iter_t *iter, double *out) {
    if (!iter || !out || !iter->val_ptr) return DOCDB_ERR_INVALID_ARG;
    if (iter->type != DOCDB_BSON_DOUBLE || iter->val_len != 8U) return DOCDB_ERR_CORRUPT;
    memcpy(out, iter->val_ptr, sizeof(*out));
    return DOCDB_OK;
}

docdb_status_t docdb_bson_iter_as_string(const docdb_bson_iter_t *iter, const char **out_str, uint32_t *out_len) {
    if (!iter || !out_str || !iter->val_ptr) return DOCDB_ERR_INVALID_ARG;
    if (iter->type != DOCDB_BSON_STRING) return DOCDB_ERR_CORRUPT;
    *out_str = (const char *)iter->val_ptr;
    if (out_len) *out_len = iter->val_len;
    return DOCDB_OK;
}

docdb_status_t docdb_bson_iter_as_oid(const docdb_bson_iter_t *iter, docdb_oid_t *out) {
    if (!iter || !out || !iter->val_ptr) return DOCDB_ERR_INVALID_ARG;
    if (iter->type != DOCDB_BSON_OBJECT_ID || iter->val_len != 12U) return DOCDB_ERR_CORRUPT;
    memcpy(out->bytes, iter->val_ptr, 12U);
    return DOCDB_OK;
}

docdb_status_t docdb_bson_iter_sub_iter(const docdb_bson_iter_t *iter, docdb_bson_iter_t *sub_iter) {
    if (!iter || !sub_iter || !iter->val_ptr) return DOCDB_ERR_INVALID_ARG;
    if (iter->type != DOCDB_BSON_DOCUMENT && iter->type != DOCDB_BSON_ARRAY) return DOCDB_ERR_CORRUPT;
    return docdb_bson_iter_init(sub_iter, iter->val_ptr, iter->val_len);
}