#include "docdb/storage/pager.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    bool            valid;
    docdb_page_id_t page_id;
    uint32_t        pin_count;
    bool            dirty;
    uint64_t        last_used;
    uint8_t        *data;
} docdb_frame_t;

struct docdb_pager {
    int            fd;
    uint32_t       num_pages;
    size_t         num_frames;
    uint64_t       clock_tick;
    docdb_frame_t *frames;
};

static docdb_status_t write_all_at(int fd, const uint8_t *buf, size_t len, off_t offset) {
    size_t total = 0;
    while (total < len) {
        ssize_t n = pwrite(fd, buf + total, len - total, offset + (off_t)total);
        if (n < 0) {
            if (errno == EINTR) continue;
            return DOCDB_ERR_IO;
        }
        if (n == 0) return DOCDB_ERR_IO;
        total += (size_t)n;
    }
    return DOCDB_OK;
}

static docdb_status_t read_all_at(int fd, uint8_t *buf, size_t len, off_t offset) {
    size_t total = 0;
    while (total < len) {
        ssize_t n = pread(fd, buf + total, len - total, offset + (off_t)total);
        if (n < 0) {
            if (errno == EINTR) continue;
            return DOCDB_ERR_IO;
        }
        if (n == 0) return DOCDB_ERR_CORRUPT;
        total += (size_t)n;
    }
    return DOCDB_OK;
}

static docdb_status_t flush_frame(int fd, docdb_frame_t *frame) {
    if (!frame->valid || !frame->dirty) return DOCDB_OK;
    off_t offset = (off_t)frame->page_id * (off_t)DOCDB_PAGE_SIZE;
    docdb_status_t st = write_all_at(fd, frame->data, DOCDB_PAGE_SIZE, offset);
    if (st != DOCDB_OK) return st;
    frame->dirty = false;
    return DOCDB_OK;
}

static int find_frame_by_page(const docdb_pager_t *pager, docdb_page_id_t page_id) {
    for (size_t i = 0; i < pager->num_frames; ++i) {
        if (pager->frames[i].valid && pager->frames[i].page_id == page_id) {
            return (int)i;
        }
    }
    return -1;
}

static int find_frame_by_ptr(const docdb_pager_t *pager, const uint8_t *page_data) {
    if (!page_data) return -1;
    for (size_t i = 0; i < pager->num_frames; ++i) {
        if (pager->frames[i].valid && pager->frames[i].data == page_data) {
            return (int)i;
        }
    }
    return -1;
}

static docdb_status_t select_victim_frame(docdb_pager_t *pager, size_t *out_idx) {
    /* First prefer any unused frame slot */
    for (size_t i = 0; i < pager->num_frames; ++i) {
        if (!pager->frames[i].valid) {
            *out_idx = i;
            return DOCDB_OK;
        }
    }

    /* Otherwise find the least-recently-used unpinned frame */
    bool found = false;
    size_t best_idx = 0;
    uint64_t oldest_tick = UINT64_MAX;

    for (size_t i = 0; i < pager->num_frames; ++i) {
        if (pager->frames[i].pin_count == 0) {
            if (!found || pager->frames[i].last_used < oldest_tick) {
                found = true;
                best_idx = i;
                oldest_tick = pager->frames[i].last_used;
            }
        }
    }

    if (!found) return DOCDB_ERR_NOMEM; /* All frames pinned */

    docdb_status_t st = flush_frame(pager->fd, &pager->frames[best_idx]);
    if (st != DOCDB_OK) return st;

    *out_idx = best_idx;
    return DOCDB_OK;
}

docdb_status_t docdb_pager_open(const char *path, size_t max_frames, docdb_pager_t **out_pager) {
    if (!path || max_frames == 0 || !out_pager) return DOCDB_ERR_INVALID_ARG;

    int fd = open(path, O_RDWR | O_CREAT, 0644);
    if (fd < 0) return DOCDB_ERR_IO;

    struct stat st_buf;
    if (fstat(fd, &st_buf) != 0) {
        close(fd);
        return DOCDB_ERR_IO;
    }

    if ((uint64_t)st_buf.st_size % DOCDB_PAGE_SIZE != 0U) {
        close(fd);
        return DOCDB_ERR_CORRUPT;
    }

    docdb_pager_t *pager = (docdb_pager_t *)calloc(1, sizeof(*pager));
    if (!pager) {
        close(fd);
        return DOCDB_ERR_NOMEM;
    }

    pager->frames = (docdb_frame_t *)calloc(max_frames, sizeof(docdb_frame_t));
    if (!pager->frames) {
        free(pager);
        close(fd);
        return DOCDB_ERR_NOMEM;
    }

    for (size_t i = 0; i < max_frames; ++i) {
        pager->frames[i].data = (uint8_t *)calloc(1, DOCDB_PAGE_SIZE);
        if (!pager->frames[i].data) {
            for (size_t j = 0; j < i; ++j) free(pager->frames[j].data);
            free(pager->frames);
            free(pager);
            close(fd);
            return DOCDB_ERR_NOMEM;
        }
    }

    pager->fd = fd;
    pager->num_pages = (uint32_t)((uint64_t)st_buf.st_size / DOCDB_PAGE_SIZE);
    pager->num_frames = max_frames;
    pager->clock_tick = 1;

    *out_pager = pager;
    return DOCDB_OK;
}

docdb_status_t docdb_pager_flush_all(docdb_pager_t *pager) {
    if (!pager) return DOCDB_ERR_INVALID_ARG;

    for (size_t i = 0; i < pager->num_frames; ++i) {
        docdb_status_t st = flush_frame(pager->fd, &pager->frames[i]);
        if (st != DOCDB_OK) return st;
    }

    while (fsync(pager->fd) != 0) {
        if (errno != EINTR) return DOCDB_ERR_IO;
    }
    return DOCDB_OK;
}

docdb_status_t docdb_pager_close(docdb_pager_t *pager) {
    if (!pager) return DOCDB_OK;

    docdb_status_t st = docdb_pager_flush_all(pager);
    while (close(pager->fd) != 0) {
        if (errno != EINTR) {
            if (st == DOCDB_OK) st = DOCDB_ERR_IO;
            break;
        }
    }

    for (size_t i = 0; i < pager->num_frames; ++i) {
        free(pager->frames[i].data);
    }
    free(pager->frames);
    free(pager);
    return st;
}

uint32_t docdb_pager_num_pages(const docdb_pager_t *pager) {
    return pager ? pager->num_pages : 0U;
}

docdb_status_t docdb_pager_alloc_page(docdb_pager_t *pager, docdb_page_id_t *out_page_id, uint8_t **out_data) {
    if (!pager || !out_page_id || !out_data) return DOCDB_ERR_INVALID_ARG;
    if (pager->num_pages == DOCDB_INVALID_PAGE_ID) return DOCDB_ERR_BOUNDS;

    size_t idx = 0;
    docdb_status_t st = select_victim_frame(pager, &idx);
    if (st != DOCDB_OK) return st;

    docdb_page_id_t new_id = pager->num_pages;
    off_t offset = (off_t)new_id * (off_t)DOCDB_PAGE_SIZE;

    memset(pager->frames[idx].data, 0, DOCDB_PAGE_SIZE);
    st = write_all_at(pager->fd, pager->frames[idx].data, DOCDB_PAGE_SIZE, offset);
    if (st != DOCDB_OK) return st;

    pager->num_pages++;
    pager->frames[idx].valid = true;
    pager->frames[idx].page_id = new_id;
    pager->frames[idx].pin_count = 1U;
    pager->frames[idx].dirty = false;
    pager->frames[idx].last_used = pager->clock_tick++;

    *out_page_id = new_id;
    *out_data = pager->frames[idx].data;
    return DOCDB_OK;
}

docdb_status_t docdb_pager_get_page(docdb_pager_t *pager, docdb_page_id_t page_id, uint8_t **out_data) {
    if (!pager || !out_data || page_id >= pager->num_pages) return DOCDB_ERR_INVALID_ARG;

    int hit = find_frame_by_page(pager, page_id);
    if (hit >= 0) {
        pager->frames[hit].pin_count++;
        pager->frames[hit].last_used = pager->clock_tick++;
        *out_data = pager->frames[hit].data;
        return DOCDB_OK;
    }

    size_t idx = 0;
    docdb_status_t st = select_victim_frame(pager, &idx);
    if (st != DOCDB_OK) return st;

    off_t offset = (off_t)page_id * (off_t)DOCDB_PAGE_SIZE;
    st = read_all_at(pager->fd, pager->frames[idx].data, DOCDB_PAGE_SIZE, offset);
    if (st != DOCDB_OK) return st;

    pager->frames[idx].valid = true;
    pager->frames[idx].page_id = page_id;
    pager->frames[idx].pin_count = 1U;
    pager->frames[idx].dirty = false;
    pager->frames[idx].last_used = pager->clock_tick++;

    *out_data = pager->frames[idx].data;
    return DOCDB_OK;
}

docdb_status_t docdb_pager_mark_dirty(docdb_pager_t *pager, uint8_t *page_data) {
    if (!pager || !page_data) return DOCDB_ERR_INVALID_ARG;
    int idx = find_frame_by_ptr(pager, page_data);
    if (idx < 0) return DOCDB_ERR_NOT_FOUND;
    pager->frames[idx].dirty = true;
    return DOCDB_OK;
}

docdb_status_t docdb_pager_unpin_page(docdb_pager_t *pager, uint8_t *page_data, bool is_dirty) {
    if (!pager || !page_data) return DOCDB_ERR_INVALID_ARG;
    int idx = find_frame_by_ptr(pager, page_data);
    if (idx < 0) return DOCDB_ERR_NOT_FOUND;
    if (pager->frames[idx].pin_count == 0U) return DOCDB_ERR_INVALID_ARG;

    if (is_dirty) {
        pager->frames[idx].dirty = true;
    }
    pager->frames[idx].pin_count--;
    return DOCDB_OK;
}