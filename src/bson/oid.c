#include "docdb/bson.h"
#include <stdatomic.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static atomic_uint_fast32_t g_oid_counter = 0;

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

docdb_status_t docdb_oid_generate(docdb_oid_t *out) {
    if (!out) return DOCDB_ERR_INVALID_ARG;

    uint32_t ts = (uint32_t)time(NULL);
    uint32_t pid = (uint32_t)getpid();
    uint32_t seq = atomic_fetch_add_explicit(&g_oid_counter, 1U, memory_order_relaxed) & 0x00FFFFFFU;

    out->bytes[0] = (uint8_t)((ts >> 24) & 0xFFU);
    out->bytes[1] = (uint8_t)((ts >> 16) & 0xFFU);
    out->bytes[2] = (uint8_t)((ts >> 8)  & 0xFFU);
    out->bytes[3] = (uint8_t)(ts         & 0xFFU);

    out->bytes[4] = (uint8_t)((pid >> 8) & 0xFFU);
    out->bytes[5] = (uint8_t)(pid        & 0xFFU);
    out->bytes[6] = 0x5DU;
    out->bytes[7] = 0xA3U;
    out->bytes[8] = 0x19U;

    out->bytes[9]  = (uint8_t)((seq >> 16) & 0xFFU);
    out->bytes[10] = (uint8_t)((seq >> 8)  & 0xFFU);
    out->bytes[11] = (uint8_t)(seq         & 0xFFU);

    return DOCDB_OK;
}

void docdb_oid_to_hex(const docdb_oid_t *oid, char out_hex[25]) {
    static const char hex_chars[] = "0123456789abcdef";
    if (!oid || !out_hex) return;

    for (size_t i = 0; i < 12; ++i) {
        out_hex[i * 2]     = hex_chars[(oid->bytes[i] >> 4) & 0x0FU];
        out_hex[i * 2 + 1] = hex_chars[oid->bytes[i] & 0x0FU];
    }
    out_hex[24] = '\0';
}

docdb_status_t docdb_oid_from_hex(const char *hex, docdb_oid_t *out) {
    if (!hex || !out) return DOCDB_ERR_INVALID_ARG;
    if (strlen(hex) != 24) return DOCDB_ERR_INVALID_ARG;

    for (size_t i = 0; i < 12; ++i) {
        int hi = hex_nibble(hex[i * 2]);
        int lo = hex_nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return DOCDB_ERR_INVALID_ARG;
        out->bytes[i] = (uint8_t)((hi << 4) | lo);
    }
    return DOCDB_OK;
}