#include "docdb/storage/heap.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint16_t num_slots;
    uint16_t live_records;
    uint16_t free_end; 
    uint16_t reserved;
} slotted_hdr_t;

typedef struct {
    uint16_t offset;
    uint16_t length;
} slotted_slot_t;

static uint16_t slots_region_end(uint16_t num_slots) {
    return (uint16_t)(sizeof(slotted_hdr_t) + ((size_t)num_slots * sizeof(slotted_slot_t)));
}

static void read_hdr(const uint8_t *page, slotted_hdr_t *out) {
    memcpy(out, page, sizeof(*out));
}

static void write_hdr(uint8_t *page, const slotted_hdr_t *hdr) {
    memcpy(page, hdr, sizeof(*hdr));
}

static void read_slot(const uint8_t *page, uint16_t idx, slotted_slot_t *out) {
    size_t off = sizeof(slotted_hdr_t) + ((size_t)idx * sizeof(slotted_slot_t));
    memcpy(out, page + off, sizeof(*out));
}

static void write_slot(uint8_t *page, uint16_t idx, const slotted_slot_t *slot) {
    size_t off = sizeof(slotted_hdr_t) + ((size_t)idx * sizeof(slotted_slot_t));
    memcpy(page + off, slot, sizeof(*slot));
}

static void init_empty_page(uint8_t *page) {
    memset(page, 0, DOCDB_PAGE_SIZE);
    slotted_hdr_t hdr = {
        .num_slots = 0,
        .live_records = 0,
        .free_end = (uint16_t)DOCDB_PAGE_SIZE,
        .reserved = 0
    };
    write_hdr(page, &hdr);
}

static uint16_t page_dead_bytes(const uint8_t *page, const slotted_hdr_t *hdr) {
    uint16_t live_bytes = 0;
    for (uint16_t i = 0; i < hdr->num_slots; ++i) {
        slotted_slot_t s;
        read_slot(page, i, &s);
        if (s.length > 0) {
            live_bytes = (uint16_t)(live_bytes + s.length);
        }
    }
    uint16_t used_payload_span = (uint16_t)(DOCDB_PAGE_SIZE - hdr->free_end);
    return (uint16_t)(used_payload_span - live_bytes);
}

static void compact_page(uint8_t *page, slotted_hdr_t *hdr) {
    uint8_t temp[DOCDB_PAGE_SIZE];
    memset(temp, 0, sizeof(temp));

    uint16_t cursor = (uint16_t)DOCDB_PAGE_SIZE;
    for (uint16_t i = 0; i < hdr->num_slots; ++i) {
        slotted_slot_t s;
        read_slot(page, i, &s);
        if (s.length > 0) {
            cursor = (uint16_t)(cursor - s.length);
            memcpy(temp + cursor, page + s.offset, s.length);
            s.offset = cursor;
            write_slot(page, i, &s);
        }
    }

    uint16_t slots_end = slots_region_end(hdr->num_slots);
    memset(page + slots_end, 0, (size_t)(DOCDB_PAGE_SIZE - slots_end));
    memcpy(page + cursor, temp + cursor, (size_t)(DOCDB_PAGE_SIZE - cursor));
    hdr->free_end = cursor;
}

static bool try_insert_into_page(
    uint8_t *page,
    const uint8_t *rec_data,
    uint16_t rec_len,
    uint16_t *out_slot_idx
) {
    slotted_hdr_t hdr;
    read_hdr(page, &hdr);
    if (hdr.free_end == 0) {
        init_empty_page(page);
        read_hdr(page, &hdr);
    }

    int reuse_slot = -1;
    for (uint16_t i = 0; i < hdr.num_slots; ++i) {
        slotted_slot_t s;
        read_slot(page, i, &s);
        if (s.length == 0) {
            reuse_slot = (int)i;
            break;
        }
    }

    uint16_t new_num_slots = (reuse_slot >= 0) ? hdr.num_slots : (uint16_t)(hdr.num_slots + 1U);
    uint16_t needed_slots_end = slots_region_end(new_num_slots);
    if (needed_slots_end > hdr.free_end) {
        return false;
    }

    uint16_t contiguous_free = (uint16_t)(hdr.free_end - needed_slots_end);
    if (contiguous_free < rec_len) {
        uint16_t dead = page_dead_bytes(page, &hdr);
        if ((uint32_t)contiguous_free + (uint32_t)dead < (uint32_t)rec_len) {
            return false;
        }
        compact_page(page, &hdr);
        if (needed_slots_end > hdr.free_end || (uint16_t)(hdr.free_end - needed_slots_end) < rec_len) {
            return false;
        }
    }

    uint16_t new_offset = (uint16_t)(hdr.free_end - rec_len);
    memcpy(page + new_offset, rec_data, rec_len);

    uint16_t chosen_slot = (reuse_slot >= 0) ? (uint16_t)reuse_slot : hdr.num_slots;
    slotted_slot_t slot = {
        .offset = new_offset,
        .length = rec_len
    };
    write_slot(page, chosen_slot, &slot);

    hdr.num_slots = new_num_slots;
    hdr.live_records = (uint16_t)(hdr.live_records + 1U);
    hdr.free_end = new_offset;
    write_hdr(page, &hdr);

    *out_slot_idx = chosen_slot;
    return true;
}

docdb_status_t docdb_heap_init(docdb_heap_t *heap, docdb_pager_t *pager) {
    if (!heap || !pager) return DOCDB_ERR_INVALID_ARG;
    heap->pager = pager;
    return DOCDB_OK;
}

docdb_status_t docdb_heap_insert(
    docdb_heap_t *heap,
    const uint8_t *rec_data,
    uint16_t rec_len,
    docdb_rid_t *out_rid
) {
    if (!heap || !heap->pager || !rec_data || rec_len == 0 || !out_rid) {
        return DOCDB_ERR_INVALID_ARG;
    }
    if ((size_t)rec_len + sizeof(slotted_hdr_t) + sizeof(slotted_slot_t) > DOCDB_PAGE_SIZE) {
        return DOCDB_ERR_BOUNDS;
    }

    uint32_t n_pages = docdb_pager_num_pages(heap->pager);
    for (uint32_t pid = 0; pid < n_pages; ++pid) {
        uint8_t *page = NULL;
        docdb_status_t st = docdb_pager_get_page(heap->pager, pid, &page);
        if (st != DOCDB_OK) return st;

        uint16_t slot_idx = 0;
        if (try_insert_into_page(page, rec_data, rec_len, &slot_idx)) {
            st = docdb_pager_unpin_page(heap->pager, page, true);
            if (st != DOCDB_OK) return st;
            out_rid->page_id = pid;
            out_rid->slot_idx = slot_idx;
            return DOCDB_OK;
        }

        st = docdb_pager_unpin_page(heap->pager, page, false);
        if (st != DOCDB_OK) return st;
    }

    docdb_page_id_t new_pid = DOCDB_INVALID_PAGE_ID;
    uint8_t *new_page = NULL;
    docdb_status_t st = docdb_pager_alloc_page(heap->pager, &new_pid, &new_page);
    if (st != DOCDB_OK) return st;

    init_empty_page(new_page);
    uint16_t slot_idx = 0;
    if (!try_insert_into_page(new_page, rec_data, rec_len, &slot_idx)) {
        docdb_pager_unpin_page(heap->pager, new_page, true);
        return DOCDB_ERR_BOUNDS;
    }

    st = docdb_pager_unpin_page(heap->pager, new_page, true);
    if (st != DOCDB_OK) return st;

    out_rid->page_id = new_pid;
    out_rid->slot_idx = slot_idx;
    return DOCDB_OK;
}

docdb_status_t docdb_heap_get(
    docdb_heap_t *heap,
    docdb_rid_t rid,
    uint8_t **out_buf,
    uint16_t *out_len
) {
    if (!heap || !heap->pager || !out_buf || !out_len) return DOCDB_ERR_INVALID_ARG;
    if (rid.page_id >= docdb_pager_num_pages(heap->pager)) return DOCDB_ERR_NOT_FOUND;

    uint8_t *page = NULL;
    docdb_status_t st = docdb_pager_get_page(heap->pager, rid.page_id, &page);
    if (st != DOCDB_OK) return st;

    slotted_hdr_t hdr;
    read_hdr(page, &hdr);
    if (rid.slot_idx >= hdr.num_slots) {
        docdb_pager_unpin_page(heap->pager, page, false);
        return DOCDB_ERR_NOT_FOUND;
    }

    slotted_slot_t slot;
    read_slot(page, rid.slot_idx, &slot);
    if (slot.length == 0 || (uint32_t)slot.offset + (uint32_t)slot.length > DOCDB_PAGE_SIZE) {
        docdb_pager_unpin_page(heap->pager, page, false);
        return DOCDB_ERR_NOT_FOUND;
    }

    uint8_t *copy = (uint8_t *)malloc(slot.length);
    if (!copy) {
        docdb_pager_unpin_page(heap->pager, page, false);
        return DOCDB_ERR_NOMEM;
    }

    memcpy(copy, page + slot.offset, slot.length);
    *out_buf = copy;
    *out_len = slot.length;

    return docdb_pager_unpin_page(heap->pager, page, false);
}

docdb_status_t docdb_heap_delete(docdb_heap_t *heap, docdb_rid_t rid) {
    if (!heap || !heap->pager) return DOCDB_ERR_INVALID_ARG;
    if (rid.page_id >= docdb_pager_num_pages(heap->pager)) return DOCDB_ERR_NOT_FOUND;

    uint8_t *page = NULL;
    docdb_status_t st = docdb_pager_get_page(heap->pager, rid.page_id, &page);
    if (st != DOCDB_OK) return st;

    slotted_hdr_t hdr;
    read_hdr(page, &hdr);
    if (rid.slot_idx >= hdr.num_slots) {
        docdb_pager_unpin_page(heap->pager, page, false);
        return DOCDB_ERR_NOT_FOUND;
    }

    slotted_slot_t slot;
    read_slot(page, rid.slot_idx, &slot);
    if (slot.length == 0) {
        docdb_pager_unpin_page(heap->pager, page, false);
        return DOCDB_ERR_NOT_FOUND;
    }

    slot.length = 0;
    slot.offset = 0;
    write_slot(page, rid.slot_idx, &slot);

    if (hdr.live_records > 0) {
        hdr.live_records--;
    }
    write_hdr(page, &hdr);

    return docdb_pager_unpin_page(heap->pager, page, true);
}

docdb_status_t docdb_heap_scan(
    docdb_heap_t *heap,
    docdb_heap_scan_cb cb,
    void *user_ctx
) {
    if (!heap || !heap->pager || !cb) return DOCDB_ERR_INVALID_ARG;

    uint32_t n_pages = docdb_pager_num_pages(heap->pager);
    for (uint32_t pid = 0; pid < n_pages; ++pid) {
        uint8_t *page = NULL;
        docdb_status_t st = docdb_pager_get_page(heap->pager, pid, &page);
        if (st != DOCDB_OK) return st;

        slotted_hdr_t hdr;
        read_hdr(page, &hdr);
        for (uint16_t sidx = 0; sidx < hdr.num_slots; ++sidx) {
            slotted_slot_t slot;
            read_slot(page, sidx, &slot);
            if (slot.length > 0) {
                docdb_rid_t rid = { .page_id = pid, .slot_idx = sidx };
                st = cb(rid, page + slot.offset, slot.length, user_ctx);
                if (st != DOCDB_OK) {
                    docdb_pager_unpin_page(heap->pager, page, false);
                    return st;
                }
            }
        }

        st = docdb_pager_unpin_page(heap->pager, page, false);
        if (st != DOCDB_OK) return st;
    }

    return DOCDB_OK;
}