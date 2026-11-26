#include "docdb/storage/wal.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define WAL_HDR_BYTES 9U 

struct docdb_wal {
    int      fd;
    uint64_t write_offset;
};

static uint32_t crc32_update(uint32_t crc, const uint8_t *buf, size_t len) {
    uint32_t c = crc ^ 0xFFFFFFFFU;
    for (size_t i = 0; i < len; ++i) {
        c ^= (uint32_t)buf[i];
        for (int bit = 0; bit < 8; ++bit) {
            uint32_t mask = (uint32_t)-(int32_t)(c & 1U);
            c = (c >> 1) ^ (0xEDB88320U & mask);
        }
    }
    return c ^ 0xFFFFFFFFU;
}

static uint32_t compute_record_crc(uint8_t op, const docdb_oid_t *oid, const uint8_t *doc_buf, uint32_t doc_len) {
    uint32_t crc = 0U;
    crc = crc32_update(crc, &op, 1U);
    crc = crc32_update(crc, oid->bytes, 12U);
    if (doc_len > 0U && doc_buf) {
        crc = crc32_update(crc, doc_buf, doc_len);
    }
    return crc;
}

static uint32_t read_u32(const uint8_t *p) {
    uint32_t v = 0U;
    memcpy(&v, p, sizeof(v));
    return v;
}

static void write_u32(uint8_t *p, uint32_t v) {
    memcpy(p, &v, sizeof(v));
}

static docdb_status_t write_full_at(int fd, const uint8_t *buf, size_t len, off_t off) {
    size_t done = 0U;
    while (done < len) {
        ssize_t n = pwrite(fd, buf + done, len - done, off + (off_t)done);
        if (n < 0) {
            if (errno == EINTR) continue;
            return DOCDB_ERR_IO;
        }
        if (n == 0) return DOCDB_ERR_IO;
        done += (size_t)n;
    }
    return DOCDB_OK;
}

static docdb_status_t read_exact_or_eof(int fd, uint8_t *buf, size_t len, off_t off, bool *out_eof) {
    *out_eof = false;
    size_t done = 0U;
    while (done < len) {
        ssize_t n = pread(fd, buf + done, len - done, off + (off_t)done);
        if (n < 0) {
            if (errno == EINTR) continue;
            return DOCDB_ERR_IO;
        }
        if (n == 0) {
            if (done == 0U) {
                *out_eof = true;
                return DOCDB_OK;
            }
            *out_eof = true;
            return DOCDB_OK;
        }
        done += (size_t)n;
    }
    return DOCDB_OK;
}

static docdb_status_t sync_fd(int fd) {
    while (fsync(fd) != 0) {
        if (errno != EINTR) return DOCDB_ERR_IO;
    }
    return DOCDB_OK;
}

docdb_status_t docdb_wal_open(const char *wal_path, docdb_wal_t **out_wal) {
    if (!wal_path || !out_wal) return DOCDB_ERR_INVALID_ARG;

    int fd = open(wal_path, O_RDWR | O_CREAT, 0644);
    if (fd < 0) return DOCDB_ERR_IO;

    off_t end_off = lseek(fd, 0, SEEK_END);
    if (end_off < 0) {
        close(fd);
        return DOCDB_ERR_IO;
    }

    docdb_wal_t *wal = (docdb_wal_t *)calloc(1, sizeof(*wal));
    if (!wal) {
        close(fd);
        return DOCDB_ERR_NOMEM;
    }

    wal->fd = fd;
    wal->write_offset = (uint64_t)end_off;
    *out_wal = wal;
    return DOCDB_OK;
}

docdb_status_t docdb_wal_close(docdb_wal_t *wal) {
    if (!wal) return DOCDB_OK;
    docdb_status_t st = sync_fd(wal->fd);
    while (close(wal->fd) != 0) {
        if (errno != EINTR) {
            if (st == DOCDB_OK) st = DOCDB_ERR_IO;
            break;
        }
    }
    free(wal);
    return st;
}

static docdb_status_t append_record(
    docdb_wal_t *wal,
    uint8_t op,
    const docdb_oid_t *oid,
    const uint8_t *doc_buf,
    uint32_t doc_len
) {
    if (!wal || !oid) return DOCDB_ERR_INVALID_ARG;
    if (doc_len > UINT32_MAX - 12U) return DOCDB_ERR_BOUNDS;

    uint32_t payload_len = 12U + doc_len;
    size_t frame_len = (size_t)WAL_HDR_BYTES + (size_t)payload_len;
    uint8_t *frame = (uint8_t *)malloc(frame_len);
    if (!frame) return DOCDB_ERR_NOMEM;

    uint32_t crc = compute_record_crc(op, oid, doc_buf, doc_len);
    write_u32(frame + 0U, payload_len);
    frame[4U] = op;
    write_u32(frame + 5U, crc);
    memcpy(frame + WAL_HDR_BYTES, oid->bytes, 12U);
    if (doc_len > 0U && doc_buf) {
        memcpy(frame + WAL_HDR_BYTES + 12U, doc_buf, doc_len);
    }

    docdb_status_t st = write_full_at(wal->fd, frame, frame_len, (off_t)wal->write_offset);
    free(frame);
    if (st != DOCDB_OK) return st;

    wal->write_offset += (uint64_t)frame_len;
    return sync_fd(wal->fd);
}

docdb_status_t docdb_wal_append_insert(
    docdb_wal_t *wal,
    const docdb_oid_t *oid,
    const uint8_t *doc_buf,
    uint32_t doc_len
) {
    if (!doc_buf || doc_len < 5U) return DOCDB_ERR_INVALID_ARG;
    return append_record(wal, (uint8_t)DOCDB_WAL_OP_INSERT, oid, doc_buf, doc_len);
}

docdb_status_t docdb_wal_append_delete(
    docdb_wal_t *wal,
    const docdb_oid_t *oid
) {
    return append_record(wal, (uint8_t)DOCDB_WAL_OP_DELETE, oid, NULL, 0U);
}

docdb_status_t docdb_wal_replay(
    docdb_wal_t *wal,
    docdb_wal_replay_cb cb,
    void *user_ctx,
    size_t *out_replayed_count
) {
    if (!wal || !cb) return DOCDB_ERR_INVALID_ARG;

    off_t file_end = lseek(wal->fd, 0, SEEK_END);
    if (file_end < 0) return DOCDB_ERR_IO;

    off_t off = 0;
    size_t count = 0U;

    while (off < file_end) {
        size_t avail = (size_t)(file_end - off);
        if (avail < WAL_HDR_BYTES) {
            break; /* Torn header at tail */
        }

        uint8_t hdr[WAL_HDR_BYTES];
        bool eof = false;
        docdb_status_t st = read_exact_or_eof(wal->fd, hdr, WAL_HDR_BYTES, off, &eof);
        if (st != DOCDB_OK) return st;
        if (eof) break;

        uint32_t payload_len = read_u32(hdr + 0U);
        uint8_t op = hdr[4U];
        uint32_t stored_crc = read_u32(hdr + 5U);

        if (payload_len < 12U || (size_t)payload_len > avail - WAL_HDR_BYTES) {
            break; /* Torn or out-of-range payload at tail */
        }

        uint8_t *payload = (uint8_t *)malloc(payload_len);
        if (!payload) return DOCDB_ERR_NOMEM;

        st = read_exact_or_eof(wal->fd, payload, payload_len, off + (off_t)WAL_HDR_BYTES, &eof);
        if (st != DOCDB_OK || eof) {
            free(payload);
            break;
        }

        docdb_oid_t oid;
        memcpy(oid.bytes, payload, 12U);
        uint32_t doc_len = payload_len - 12U;
        const uint8_t *doc_buf = (doc_len > 0U) ? (payload + 12U) : NULL;

        uint32_t calc_crc = compute_record_crc(op, &oid, doc_buf, doc_len);
        if (calc_crc != stored_crc) {
            free(payload);
            break; /* Corrupted/torn record */
        }

        docdb_wal_record_t rec = {
            .op = (docdb_wal_op_t)op,
            .oid = oid,
            .doc_buf = doc_buf,
            .doc_len = doc_len
        };

        st = cb(&rec, user_ctx);
        free(payload);
        if (st != DOCDB_OK) return st;

        off += (off_t)(WAL_HDR_BYTES + payload_len);
        count++;
    }

    if (out_replayed_count) *out_replayed_count = count;
    return DOCDB_OK;
}

docdb_status_t docdb_wal_reset(docdb_wal_t *wal) {
    if (!wal) return DOCDB_ERR_INVALID_ARG;
    while (ftruncate(wal->fd, 0) != 0) {
        if (errno != EINTR) return DOCDB_ERR_IO;
    }
    wal->write_offset = 0U;
    return sync_fd(wal->fd);
}