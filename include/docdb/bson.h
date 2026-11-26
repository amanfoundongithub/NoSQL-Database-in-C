#ifndef DOCSDB_BSON_H_
#define DOCSDB_BSON_H_

#include "docdb/status.h"
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

/**
 * Defines maximum document size. (16 MB)
 */
#define DOCDB_BSON_MAX_DOC_SIZE (16U * 1024U * 1024U)

/**
 * Enum for definition of field types for each.
 */
typedef enum {
    DOCDB_BSON_DOUBLE    = 0x01,
    DOCDB_BSON_STRING    = 0x02,
    DOCDB_BSON_DOCUMENT  = 0x03,
    DOCDB_BSON_ARRAY     = 0x04,
    DOCDB_BSON_OBJECT_ID = 0x07,
    DOCDB_BSON_BOOL      = 0x08,
    DOCDB_BSON_INT32     = 0x09,
    DOCDB_BSON_INT64     = 0x10,
    DOCDB_BSON_NULL      = 0x0A
} docdb_bson_type_t;

/**
 * Defines the unique Object ID for the BSON object.
 */
typedef struct {
    uint8_t bytes[12];
} docdb_oid_t;

/**
 * BSON builder
 */
typedef struct {
    uint8_t *data;
    uint32_t size;
    uint32_t capacity;
    bool finished;
} docdb_bson_builder_t;

typedef struct {
    const uint8_t    *buf;
    uint32_t          buf_len;
    uint32_t          doc_size;
    uint32_t          pos;
    docdb_bson_type_t type;
    const char       *key;
    const uint8_t    *val_ptr;
    uint32_t          val_len;
} docdb_bson_iter_t;

/* ObjectId helpers */
docdb_status_t docdb_oid_generate(docdb_oid_t *out);
docdb_status_t docdb_oid_from_hex(const char *hex, docdb_oid_t *out);
docdb_status_t docdb_bson_builder_init(docdb_bson_builder_t *b, uint32_t initial_cap);
docdb_status_t docdb_bson_builder_finish(docdb_bson_builder_t *b);
docdb_status_t docdb_bson_append_null(docdb_bson_builder_t *b, const char *key);
docdb_status_t docdb_bson_append_bool(docdb_bson_builder_t *b, const char *key, bool val);
docdb_status_t docdb_bson_append_int32(docdb_bson_builder_t *b, const char *key, int32_t val);
docdb_status_t docdb_bson_append_int64(docdb_bson_builder_t *b, const char *key, int64_t val);
docdb_status_t docdb_bson_append_double(docdb_bson_builder_t *b, const char *key, double val);
docdb_status_t docdb_bson_append_string(docdb_bson_builder_t *b, const char *key, const char *str);
docdb_status_t docdb_bson_append_oid(docdb_bson_builder_t *b, const char *key, const docdb_oid_t *oid);
docdb_status_t docdb_bson_append_document(docdb_bson_builder_t *b, const char *key, const uint8_t *doc_bytes, uint32_t doc_len);
docdb_status_t docdb_bson_append_array(docdb_bson_builder_t *b, const char *key, const uint8_t *arr_bytes, uint32_t arr_len);
docdb_status_t docdb_bson_iter_init(docdb_bson_iter_t *iter, const uint8_t *buf, uint32_t buf_len);
docdb_status_t docdb_bson_iter_next(docdb_bson_iter_t *iter, bool *has_next);
docdb_status_t docdb_bson_iter_find(docdb_bson_iter_t *iter, const char *target_key, bool *found);
docdb_status_t docdb_bson_iter_as_bool(const docdb_bson_iter_t *iter, bool *out);
docdb_status_t docdb_bson_iter_as_int32(const docdb_bson_iter_t *iter, int32_t *out);
docdb_status_t docdb_bson_iter_as_int64(const docdb_bson_iter_t *iter, int64_t *out);
docdb_status_t docdb_bson_iter_as_double(const docdb_bson_iter_t *iter, double *out);
docdb_status_t docdb_bson_iter_as_string(const docdb_bson_iter_t *iter, const char **out_str, uint32_t *out_len);
docdb_status_t docdb_bson_iter_as_oid(const docdb_bson_iter_t *iter, docdb_oid_t *out);
docdb_status_t docdb_bson_iter_sub_iter(const docdb_bson_iter_t *iter, docdb_bson_iter_t *sub_iter);
void docdb_bson_builder_destroy(docdb_bson_builder_t *b);
void docdb_oid_to_hex(const docdb_oid_t *oid, char out_hex[25]);


#endif