#include "docdb/storage/pager.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void test_alloc_evict_and_reopen(void) {
    const char *path = "build/test_pager.db";
    unlink(path);

    docdb_pager_t *pager = NULL;
    assert(docdb_pager_open(path, 2, &pager) == DOCDB_OK);
    assert(docdb_pager_num_pages(pager) == 0U);

    for (uint32_t p = 0; p < 4U; ++p) {
        docdb_page_id_t pid = DOCDB_INVALID_PAGE_ID;
        uint8_t *buf = NULL;
        assert(docdb_pager_alloc_page(pager, &pid, &buf) == DOCDB_OK);
        assert(pid == p);
        memset(buf, (int)('A' + p), 16);
        assert(docdb_pager_unpin_page(pager, buf, true) == DOCDB_OK);
    }

    assert(docdb_pager_num_pages(pager) == 4U);
    assert(docdb_pager_close(pager) == DOCDB_OK);

    /* Reopen and verify every page survived eviction and close */
    assert(docdb_pager_open(path, 2, &pager) == DOCDB_OK);
    assert(docdb_pager_num_pages(pager) == 4U);

    for (uint32_t p = 0; p < 4U; ++p) {
        uint8_t *buf = NULL;
        assert(docdb_pager_get_page(pager, p, &buf) == DOCDB_OK);
        assert(buf[0] == (uint8_t)('A' + p));
        assert(buf[15] == (uint8_t)('A' + p));
        assert(docdb_pager_unpin_page(pager, buf, false) == DOCDB_OK);
    }

    assert(docdb_pager_close(pager) == DOCDB_OK);
    unlink(path);
}

int main(void) {
    test_alloc_evict_and_reopen();
    printf("test_pager passed\n");
    return 0;
}