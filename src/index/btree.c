#include "docdb/index/btree.h"
#include "docdb/bson.h"
#include <stdlib.h>
#include <string.h>

#define BTREE_T 4U
#define BTREE_MAX_KEYS ((2U * BTREE_T) - 1U) /* 7 */
#define BTREE_MAX_CHILDREN (2U * BTREE_T)      /* 8 */
#define BTREE_MIN_KEYS (BTREE_T - 1U)         /* 3 */

typedef struct {
    int64_t     key;
    docdb_rid_t rid;
} btree_entry_t;

typedef struct btree_node {
    bool               is_leaf;
    size_t             num_keys;
    btree_entry_t      entries[BTREE_MAX_KEYS];
    struct btree_node *children[BTREE_MAX_CHILDREN];
} btree_node_t;

struct docdb_btree {
    btree_node_t *root;
    size_t        size;
};

static int cmp_entry(btree_entry_t a, btree_entry_t b) {
    if (a.key < b.key) return -1;
    if (a.key > b.key) return 1;
    if (a.rid.page_id < b.rid.page_id) return -1;
    if (a.rid.page_id > b.rid.page_id) return 1;
    if (a.rid.slot_idx < b.rid.slot_idx) return -1;
    if (a.rid.slot_idx > b.rid.slot_idx) return 1;
    return 0;
}

static btree_node_t *node_new(bool is_leaf) {
    btree_node_t *n = (btree_node_t *)calloc(1, sizeof(*n));
    if (!n) return NULL;
    n->is_leaf = is_leaf;
    return n;
}

static void node_free_recursive(btree_node_t *n) {
    if (!n) return;
    if (!n->is_leaf) {
        for (size_t i = 0; i <= n->num_keys; ++i) {
            node_free_recursive(n->children[i]);
        }
    }
    free(n);
}

docdb_status_t docdb_btree_create(docdb_btree_t **out_tree) {
    if (!out_tree) return DOCDB_ERR_INVALID_ARG;
    docdb_btree_t *t = (docdb_btree_t *)calloc(1, sizeof(*t));
    if (!t) return DOCDB_ERR_NOMEM;
    t->root = node_new(true);
    if (!t->root) {
        free(t);
        return DOCDB_ERR_NOMEM;
    }
    *out_tree = t;
    return DOCDB_OK;
}

void docdb_btree_destroy(docdb_btree_t *tree) {
    if (!tree) return;
    node_free_recursive(tree->root);
    free(tree);
}

size_t docdb_btree_size(const docdb_btree_t *tree) {
    return tree ? tree->size : 0U;
}

/* Splits full child parent->children[idx] (has BTREE_MAX_KEYS == 7 keys) */
static docdb_status_t split_child(btree_node_t *parent, size_t idx) {
    btree_node_t *full = parent->children[idx];
    btree_node_t *right = node_new(full->is_leaf);
    if (!right) return DOCDB_ERR_NOMEM;

    size_t mid = BTREE_T - 1U; /* index 3 */
    btree_entry_t promoted = full->entries[mid];

    right->num_keys = BTREE_T - 1U; /* 3 keys: indices 4, 5, 6 */
    for (size_t j = 0; j < BTREE_T - 1U; ++j) {
        right->entries[j] = full->entries[mid + 1U + j];
    }

    if (!full->is_leaf) {
        for (size_t j = 0; j < BTREE_T; ++j) {
            right->children[j] = full->children[mid + 1U + j];
            full->children[mid + 1U + j] = NULL;
        }
    }

    full->num_keys = BTREE_T - 1U; /* 3 keys: indices 0, 1, 2 */

    for (size_t j = parent->num_keys; j > idx; --j) {
        parent->entries[j] = parent->entries[j - 1U];
    }
    parent->entries[idx] = promoted;

    for (size_t j = parent->num_keys + 1U; j > idx + 1U; --j) {
        parent->children[j] = parent->children[j - 1U];
    }
    parent->children[idx + 1U] = right;
    parent->num_keys++;

    return DOCDB_OK;
}

static docdb_status_t insert_non_full(btree_node_t *node, btree_entry_t entry) {
    size_t i = node->num_keys;

    if (node->is_leaf) {
        while (i > 0U && cmp_entry(entry, node->entries[i - 1U]) < 0) {
            node->entries[i] = node->entries[i - 1U];
            i--;
        }
        node->entries[i] = entry;
        node->num_keys++;
        return DOCDB_OK;
    }

    while (i > 0U && cmp_entry(entry, node->entries[i - 1U]) < 0) {
        i--;
    }

    if (node->children[i]->num_keys == BTREE_MAX_KEYS) {
        docdb_status_t st = split_child(node, i);
        if (st != DOCDB_OK) return st;
        if (cmp_entry(entry, node->entries[i]) > 0) {
            i++;
        }
    }

    return insert_non_full(node->children[i], entry);
}

docdb_status_t docdb_btree_insert(docdb_btree_t *tree, int64_t key, docdb_rid_t rid) {
    if (!tree || !tree->root) return DOCDB_ERR_INVALID_ARG;

    btree_entry_t entry = { .key = key, .rid = rid };

    if (tree->root->num_keys == BTREE_MAX_KEYS) {
        btree_node_t *new_root = node_new(false);
        if (!new_root) return DOCDB_ERR_NOMEM;
        new_root->children[0] = tree->root;
        docdb_status_t st = split_child(new_root, 0U);
        if (st != DOCDB_OK) {
            free(new_root);
            return st;
        }
        tree->root = new_root;
    }

    docdb_status_t st = insert_non_full(tree->root, entry);
    if (st == DOCDB_OK) {
        tree->size++;
    }
    return st;
}

static btree_entry_t get_predecessor(btree_node_t *node, size_t idx) {
    btree_node_t *cur = node->children[idx];
    while (!cur->is_leaf) {
        cur = cur->children[cur->num_keys];
    }
    return cur->entries[cur->num_keys - 1U];
}

static btree_entry_t get_successor(btree_node_t *node, size_t idx) {
    btree_node_t *cur = node->children[idx + 1U];
    while (!cur->is_leaf) {
        cur = cur->children[0];
    }
    return cur->entries[0];
}

static void merge_children(btree_node_t *parent, size_t idx) {
    btree_node_t *left = parent->children[idx];
    btree_node_t *right = parent->children[idx + 1U];

    left->entries[BTREE_T - 1U] = parent->entries[idx];

    for (size_t i = 0U; i < right->num_keys; ++i) {
        left->entries[BTREE_T + i] = right->entries[i];
    }

    if (!left->is_leaf) {
        for (size_t i = 0U; i <= right->num_keys; ++i) {
            left->children[BTREE_T + i] = right->children[i];
        }
    }

    for (size_t i = idx + 1U; i < parent->num_keys; ++i) {
        parent->entries[i - 1U] = parent->entries[i];
    }
    for (size_t i = idx + 2U; i <= parent->num_keys; ++i) {
        parent->children[i - 1U] = parent->children[i];
    }

    left->num_keys = left->num_keys + 1U + right->num_keys;
    parent->num_keys--;
    free(right);
}

static void borrow_from_prev(btree_node_t *parent, size_t idx) {
    btree_node_t *child = parent->children[idx];
    btree_node_t *left = parent->children[idx - 1U];

    for (size_t i = child->num_keys; i > 0U; --i) {
        child->entries[i] = child->entries[i - 1U];
    }
    if (!child->is_leaf) {
        for (size_t i = child->num_keys + 1U; i > 0U; --i) {
            child->children[i] = child->children[i - 1U];
        }
        child->children[0] = left->children[left->num_keys];
    }

    child->entries[0] = parent->entries[idx - 1U];
    parent->entries[idx - 1U] = left->entries[left->num_keys - 1U];

    child->num_keys++;
    left->num_keys--;
}

static void borrow_from_next(btree_node_t *parent, size_t idx) {
    btree_node_t *child = parent->children[idx];
    btree_node_t *right = parent->children[idx + 1U];

    child->entries[child->num_keys] = parent->entries[idx];
    parent->entries[idx] = right->entries[0];

    if (!child->is_leaf) {
        child->children[child->num_keys + 1U] = right->children[0];
    }

    for (size_t i = 1U; i < right->num_keys; ++i) {
        right->entries[i - 1U] = right->entries[i];
    }
    if (!right->is_leaf) {
        for (size_t i = 1U; i <= right->num_keys; ++i) {
            right->children[i - 1U] = right->children[i];
        }
    }

    child->num_keys++;
    right->num_keys--;
}

static void ensure_child_min_keys(btree_node_t *parent, size_t idx) {
    if (parent->children[idx]->num_keys >= BTREE_T) return;

    if (idx > 0U && parent->children[idx - 1U]->num_keys >= BTREE_T) {
        borrow_from_prev(parent, idx);
    } else if (idx < parent->num_keys && parent->children[idx + 1U]->num_keys >= BTREE_T) {
        borrow_from_next(parent, idx);
    } else if (idx < parent->num_keys) {
        merge_children(parent, idx);
    } else {
        merge_children(parent, idx - 1U);
    }
}

static bool delete_from_node(btree_node_t *node, btree_entry_t target) {
    size_t idx = 0U;
    while (idx < node->num_keys && cmp_entry(node->entries[idx], target) < 0) {
        idx++;
    }

    if (idx < node->num_keys && cmp_entry(node->entries[idx], target) == 0) {
        if (node->is_leaf) {
            for (size_t i = idx + 1U; i < node->num_keys; ++i) {
                node->entries[i - 1U] = node->entries[i];
            }
            node->num_keys--;
            return true;
        }

        if (node->children[idx]->num_keys >= BTREE_T) {
            btree_entry_t pred = get_predecessor(node, idx);
            node->entries[idx] = pred;
            return delete_from_node(node->children[idx], pred);
        }
        if (node->children[idx + 1U]->num_keys >= BTREE_T) {
            btree_entry_t succ = get_successor(node, idx);
            node->entries[idx] = succ;
            return delete_from_node(node->children[idx + 1U], succ);
        }

        merge_children(node, idx);
        return delete_from_node(node->children[idx], target);
    }

    if (node->is_leaf) {
        return false;
    }

    bool child_was_last = (idx == node->num_keys);
    ensure_child_min_keys(node, idx);

    size_t next_idx = (child_was_last && idx > node->num_keys) ? node->num_keys : idx;
    return delete_from_node(node->children[next_idx], target);
}

docdb_status_t docdb_btree_delete(docdb_btree_t *tree, int64_t key, docdb_rid_t rid) {
    if (!tree || !tree->root || tree->size == 0U) return DOCDB_ERR_NOT_FOUND;

    btree_entry_t target = { .key = key, .rid = rid };
    bool removed = delete_from_node(tree->root, target);
    if (!removed) return DOCDB_ERR_NOT_FOUND;

    tree->size--;
    if (tree->root->num_keys == 0U && !tree->root->is_leaf) {
        btree_node_t *old_root = tree->root;
        tree->root = old_root->children[0];
        free(old_root);
    }
    return DOCDB_OK;
}

static docdb_status_t range_scan_node(
    const btree_node_t *node,
    bool has_min,
    int64_t min_key,
    bool has_max,
    int64_t max_key,
    docdb_btree_scan_cb cb,
    void *user_ctx
) {
    if (!node) return DOCDB_OK;

    size_t i = 0U;
    while (i < node->num_keys) {
        if (!node->is_leaf) {
            if (!has_min || node->entries[i].key >= min_key) {
                docdb_status_t st = range_scan_node(
                    node->children[i], has_min, min_key, has_max, max_key, cb, user_ctx
                );
                if (st != DOCDB_OK) return st;
            }
        }

        int64_t k = node->entries[i].key;
        bool above_min = !has_min || (k >= min_key);
        bool below_max = !has_max || (k <= max_key);

        if (above_min && below_max) {
            docdb_status_t st = cb(k, node->entries[i].rid, user_ctx);
            if (st != DOCDB_OK) return st;
        }

        if (has_max && k > max_key) {
            return DOCDB_OK;
        }

        i++;
    }

    if (!node->is_leaf) {
        if (!has_max || node->entries[node->num_keys - 1U].key <= max_key) {
            docdb_status_t st = range_scan_node(
                node->children[node->num_keys], has_min, min_key, has_max, max_key, cb, user_ctx
            );
            if (st != DOCDB_OK) return st;
        }
    }

    return DOCDB_OK;
}

docdb_status_t docdb_btree_range_scan(
    const docdb_btree_t *tree,
    bool has_min,
    int64_t min_key,
    bool has_max,
    int64_t max_key,
    docdb_btree_scan_cb cb,
    void *user_ctx
) {
    if (!tree || !cb) return DOCDB_ERR_INVALID_ARG;
    if (has_min && has_max && min_key > max_key) return DOCDB_OK;
    return range_scan_node(tree->root, has_min, min_key, has_max, max_key, cb, user_ctx);
}

typedef struct {
    docdb_btree_t *tree;
    const char    *field_name;
} btree_rebuild_ctx_t;

static docdb_status_t btree_rebuild_cb(
    docdb_rid_t rid,
    const uint8_t *rec_data,
    uint16_t rec_len,
    void *user_ctx
) {
    btree_rebuild_ctx_t *rctx = (btree_rebuild_ctx_t *)user_ctx;
    docdb_bson_iter_t it;
    docdb_status_t st = docdb_bson_iter_init(&it, rec_data, rec_len);
    if (st != DOCDB_OK) return st;

    bool found = false;
    st = docdb_bson_iter_find(&it, rctx->field_name, &found);
    if (st != DOCDB_OK || !found) return st;

    int64_t key = 0;
    if (it.type == DOCDB_BSON_INT32) {
        int32_t v32 = 0;
        st = docdb_bson_iter_as_int32(&it, &v32);
        if (st != DOCDB_OK) return st;
        key = (int64_t)v32;
    } else if (it.type == DOCDB_BSON_INT64) {
        st = docdb_bson_iter_as_int64(&it, &key);
        if (st != DOCDB_OK) return st;
    } else {
        return DOCDB_OK;
    }

    return docdb_btree_insert(rctx->tree, key, rid);
}

docdb_status_t docdb_btree_rebuild_from_heap(
    docdb_btree_t *tree,
    docdb_heap_t *heap,
    const char *field_name
) {
    if (!tree || !heap || !field_name || field_name[0] == '\0') {
        return DOCDB_ERR_INVALID_ARG;
    }
    btree_rebuild_ctx_t rctx = { .tree = tree, .field_name = field_name };
    return docdb_heap_scan(heap, btree_rebuild_cb, &rctx);
}