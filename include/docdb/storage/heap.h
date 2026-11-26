#ifndef DOCDB_STORAGE_HEAP_H
#define DOCDB_STORAGE_HEAP_H

#include "docdb/status.h"
#include "docdb/storage/pager.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    docdb_page_id_t page_id;
    uint16_t        slot_idx;
} docdb_rid_t;

typedef struct {
    docdb_pager_t *pager;
} docdb_heap_t;

typedef docdb_status_t (*docdb_heap_scan_cb)(
    docdb_rid_t rid,
    const uint8_t *rec_data,
    uint16_t rec_len,
    void *user_ctx
);

docdb_status_t docdb_heap_init(docdb_heap_t *heap, docdb_pager_t *pager);
docdb_status_t docdb_heap_insert(docdb_heap_t *heap, const uint8_t *rec_data, uint16_t rec_len, docdb_rid_t *out_rid);
docdb_status_t docdb_heap_get(docdb_heap_t *heap, docdb_rid_t rid, uint8_t **out_buf, uint16_t *out_len);
docdb_status_t docdb_heap_delete(docdb_heap_t *heap, docdb_rid_t rid);
docdb_status_t docdb_heap_scan(docdb_heap_t *heap, docdb_heap_scan_cb cb, void *user_ctx);

#endif 