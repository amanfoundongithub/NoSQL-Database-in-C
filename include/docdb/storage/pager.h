#ifndef DOCDB_STORAGE_PAGER_H
#define DOCDB_STORAGE_PAGER_H

#include "docdb/status.h"
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#define DOCDB_PAGE_SIZE 4096U
#define DOCDB_INVALID_PAGE_ID UINT32_MAX

typedef uint32_t docdb_page_id_t;
typedef struct docdb_pager docdb_pager_t;

docdb_status_t docdb_pager_open(const char *path, size_t max_frames, docdb_pager_t **out_pager);
docdb_status_t docdb_pager_close(docdb_pager_t *pager);
docdb_status_t docdb_pager_alloc_page(docdb_pager_t *pager, docdb_page_id_t *out_page_id, uint8_t **out_data);
docdb_status_t docdb_pager_get_page(docdb_pager_t *pager, docdb_page_id_t page_id, uint8_t **out_data);
docdb_status_t docdb_pager_mark_dirty(docdb_pager_t *pager, uint8_t *page_data);
docdb_status_t docdb_pager_unpin_page(docdb_pager_t *pager, uint8_t *page_data, bool is_dirty);
docdb_status_t docdb_pager_flush_all(docdb_pager_t *pager);
uint32_t docdb_pager_num_pages(const docdb_pager_t *pager);


#endif 