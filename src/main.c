#include "docdb/bson.h"
#include "docdb/net/server.h"
#include "docdb/query/engine.h"
#include "docdb/query/filter.h"
#include "docdb/query/update.h"
#include "docdb/status.h"
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LINE_BUF_CAP 2048U
#define MAX_TOKENS   32U

static atomic_bool g_server_stop = false;

static void handle_sigint(int sig) {
    (void)sig;
    atomic_store_explicit(&g_server_stop, true, memory_order_release);
}

static void print_help(void) {
    printf("Commands:\n");
    printf("  insert key1=val1 [key2=val2 ...]   Insert document (auto _id)\n");
    printf("  find [field op val]                List all or filter (op: eq, ne, gt, gte, lt, lte)\n");
    printf("  get <24-hex-oid>                   Fetch document by _id\n");
    printf("  set <24-hex-oid> <field> <val>     Set/update a field by _id\n");
    printf("  del <24-hex-oid>                   Delete document by _id\n");
    printf("  index <field>                      Create/rebuild secondary index on numeric field\n");
    printf("  checkpoint                         Flush pages and reset WAL\n");
    printf("  help                               Show this help\n");
    printf("  quit                               Checkpoint and exit\n");
}

static bool parse_int32_strict(const char *s, int32_t *out) {
    if (!s || s[0] == '\0') return false;
    errno = 0;
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0') return false;
    if (v < (long)INT32_MIN || v > (long)INT32_MAX) return false;
    *out = (int32_t)v;
    return true;
}

static void print_bson_doc(const uint8_t *buf, uint16_t len) {
    docdb_bson_iter_t it;
    if (docdb_bson_iter_init(&it, buf, len) != DOCDB_OK) {
        printf("{ <corrupt document> }\n");
        return;
    }

    printf("{ ");
    bool first = true;
    while (true) {
        bool has_next = false;
        if (docdb_bson_iter_next(&it, &has_next) != DOCDB_OK || !has_next) break;

        if (!first) printf(", ");
        first = false;
        printf("\"%s\": ", it.key);

        switch (it.type) {
            case DOCDB_BSON_OBJECT_ID: {
                docdb_oid_t oid;
                char hex[25];
                if (docdb_bson_iter_as_oid(&it, &oid) == DOCDB_OK) {
                    docdb_oid_to_hex(&oid, hex);
                    printf("ObjectId(\"%s\")", hex);
                }
                break;
            }
            case DOCDB_BSON_STRING: {
                const char *s = NULL;
                if (docdb_bson_iter_as_string(&it, &s, NULL) == DOCDB_OK) {
                    printf("\"%s\"", s);
                }
                break;
            }
            case DOCDB_BSON_INT32: {
                int32_t v = 0;
                if (docdb_bson_iter_as_int32(&it, &v) == DOCDB_OK) {
                    printf("%d", v);
                }
                break;
            }
            case DOCDB_BSON_INT64: {
                int64_t v = 0;
                if (docdb_bson_iter_as_int64(&it, &v) == DOCDB_OK) {
                    printf("%lld", (long long)v);
                }
                break;
            }
            case DOCDB_BSON_DOUBLE: {
                double v = 0.0;
                if (docdb_bson_iter_as_double(&it, &v) == DOCDB_OK) {
                    printf("%g", v);
                }
                break;
            }
            case DOCDB_BSON_BOOL: {
                bool b = false;
                if (docdb_bson_iter_as_bool(&it, &b) == DOCDB_OK) {
                    printf("%s", b ? "true" : "false");
                }
                break;
            }
            case DOCDB_BSON_NULL:
                printf("null");
                break;
            default:
                printf("<type 0x%02x>", (unsigned)it.type);
                break;
        }
    }
    printf(" }\n");
}

static docdb_status_t on_find_print(const uint8_t *doc_buf, uint16_t doc_len, void *ctx) {
    size_t *count = (size_t *)ctx;
    print_bson_doc(doc_buf, doc_len);
    (*count)++;
    return DOCDB_OK;
}

static docdb_val_t infer_scalar_val(const char *raw) {
    int32_t iv = 0;
    if (parse_int32_strict(raw, &iv)) {
        docdb_val_t v = { .kind = DOCDB_VAL_INT32, .as = { .i32 = iv } };
        return v;
    }
    if (strcmp(raw, "true") == 0) {
        docdb_val_t v = { .kind = DOCDB_VAL_BOOL, .as = { .b = true } };
        return v;
    }
    if (strcmp(raw, "false") == 0) {
        docdb_val_t v = { .kind = DOCDB_VAL_BOOL, .as = { .b = false } };
        return v;
    }
    docdb_val_t v = {
        .kind = DOCDB_VAL_STRING,
        .as = { .str = { .ptr = raw, .len = (uint32_t)strlen(raw) } }
    };
    return v;
}

static bool parse_op(const char *op_str, docdb_cmp_op_t *out_op) {
    if (strcmp(op_str, "eq") == 0)  { *out_op = DOCDB_OP_EQ;  return true; }
    if (strcmp(op_str, "ne") == 0)  { *out_op = DOCDB_OP_NE;  return true; }
    if (strcmp(op_str, "gt") == 0)  { *out_op = DOCDB_OP_GT;  return true; }
    if (strcmp(op_str, "gte") == 0) { *out_op = DOCDB_OP_GTE; return true; }
    if (strcmp(op_str, "lt") == 0)  { *out_op = DOCDB_OP_LT;  return true; }
    if (strcmp(op_str, "lte") == 0) { *out_op = DOCDB_OP_LTE; return true; }
    return false;
}

static size_t tokenize_in_place(char *line, char *argv[MAX_TOKENS]) {
    size_t argc = 0U;
    char *p = line;
    while (*p != '\0' && argc < MAX_TOKENS) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
            p++;
        }
        if (*p == '\0') break;
        argv[argc++] = p;
        while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
            p++;
        }
        if (*p != '\0') {
            *p++ = '\0';
        }
    }
    return argc;
}

static void handle_insert(docdb_collection_t *col, size_t argc, char *argv[]) {
    if (argc < 2U) {
        printf("Usage: insert key1=val1 [key2=val2 ...]\n");
        return;
    }

    docdb_bson_builder_t b;
    if (docdb_bson_builder_init(&b, 128U) != DOCDB_OK) {
        printf("Error: failed to initialize BSON builder\n");
        return;
    }

    for (size_t i = 1U; i < argc; ++i) {
        char *eq = strchr(argv[i], '=');
        if (!eq || eq == argv[i] || eq[1] == '\0') {
            printf("Error: invalid field '%s' (expected key=value)\n", argv[i]);
            docdb_bson_builder_destroy(&b);
            return;
        }
        *eq = '\0';
        const char *key = argv[i];
        const char *val = eq + 1;

        docdb_val_t v = infer_scalar_val(val);
        docdb_status_t st = DOCDB_OK;
        if (v.kind == DOCDB_VAL_INT32) {
            st = docdb_bson_append_int32(&b, key, v.as.i32);
        } else if (v.kind == DOCDB_VAL_BOOL) {
            st = docdb_bson_append_bool(&b, key, v.as.b);
        } else {
            st = docdb_bson_append_string(&b, key, val);
        }

        if (st != DOCDB_OK) {
            printf("Error appending '%s': %s\n", key, docdb_status_str(st));
            docdb_bson_builder_destroy(&b);
            return;
        }
    }

    if (docdb_bson_builder_finish(&b) != DOCDB_OK) {
        printf("Error finishing document\n");
        docdb_bson_builder_destroy(&b);
        return;
    }

    docdb_oid_t inserted_oid;
    docdb_status_t st = docdb_collection_insert(col, b.data, b.size, &inserted_oid);
    docdb_bson_builder_destroy(&b);

    if (st != DOCDB_OK) {
        printf("Insert failed: %s\n", docdb_status_str(st));
        return;
    }

    char hex[25];
    docdb_oid_to_hex(&inserted_oid, hex);
    printf("Inserted _id: %s\n", hex);
}

static void run_repl(docdb_collection_t *col, const char *db_path) {
    printf("docdb opened '%s'. Type 'help' for commands.\n", db_path);

    char line[LINE_BUF_CAP];
    while (true) {
        printf("docdb> ");
        fflush(stdout);

        if (!fgets(line, (int)sizeof(line), stdin)) {
            printf("\n");
            break;
        }

        char *toks[MAX_TOKENS];
        size_t ntok = tokenize_in_place(line, toks);
        if (ntok == 0U) continue;

        if (strcmp(toks[0], "quit") == 0 || strcmp(toks[0], "exit") == 0) {
            break;
        } else if (strcmp(toks[0], "help") == 0) {
            print_help();
        } else if (strcmp(toks[0], "checkpoint") == 0) {
            docdb_status_t st = docdb_collection_checkpoint(col);
            printf("Checkpoint: %s\n", docdb_status_str(st));
        } else if (strcmp(toks[0], "insert") == 0) {
            handle_insert(col, ntok, toks);
        } else if (strcmp(toks[0], "find") == 0) {
            size_t count = 0U;
            docdb_status_t st = DOCDB_OK;
            if (ntok == 1U) {
                st = docdb_collection_find(col, NULL, on_find_print, &count);
            } else if (ntok == 4U) {
                docdb_cmp_op_t op;
                if (!parse_op(toks[2], &op)) {
                    printf("Unknown operator '%s'\n", toks[2]);
                    continue;
                }
                docdb_predicate_t pred = {
                    .field = toks[1],
                    .op = op,
                    .expected = infer_scalar_val(toks[3])
                };
                st = docdb_collection_find(col, &pred, on_find_print, &count);
            } else {
                printf("Usage: find [field op val]\n");
                continue;
            }
            if (st != DOCDB_OK) {
                printf("Find error: %s\n", docdb_status_str(st));
            } else {
                printf("(%zu matched)\n", count);
            }
        } else if (strcmp(toks[0], "get") == 0) {
            if (ntok != 2U) {
                printf("Usage: get <24-hex-oid>\n");
                continue;
            }
            docdb_oid_t oid;
            if (docdb_oid_from_hex(toks[1], &oid) != DOCDB_OK) {
                printf("Invalid ObjectId hex\n");
                continue;
            }
            uint8_t *buf = NULL;
            uint16_t len = 0;
            docdb_status_t st = docdb_collection_find_by_id(col, &oid, &buf, &len);
            if (st != DOCDB_OK) {
                printf("Get error: %s\n", docdb_status_str(st));
            } else {
                print_bson_doc(buf, len);
                free(buf);
            }
        } else if (strcmp(toks[0], "set") == 0) {
            if (ntok != 4U) {
                printf("Usage: set <24-hex-oid> <field> <val>\n");
                continue;
            }
            docdb_oid_t oid;
            if (docdb_oid_from_hex(toks[1], &oid) != DOCDB_OK) {
                printf("Invalid ObjectId hex\n");
                continue;
            }
            docdb_update_spec_t spec = {
                .field = toks[2],
                .op = DOCDB_UPD_SET,
                .val = infer_scalar_val(toks[3])
            };
            docdb_status_t st = docdb_collection_update_by_id(col, &oid, &spec, 1U);
            printf("Update: %s\n", docdb_status_str(st));
        } else if (strcmp(toks[0], "del") == 0) {
            if (ntok != 2U) {
                printf("Usage: del <24-hex-oid>\n");
                continue;
            }
            docdb_oid_t oid;
            if (docdb_oid_from_hex(toks[1], &oid) != DOCDB_OK) {
                printf("Invalid ObjectId hex\n");
                continue;
            }
            docdb_status_t st = docdb_collection_delete_by_id(col, &oid);
            printf("Delete: %s\n", docdb_status_str(st));
        } else if (strcmp(toks[0], "index") == 0) {
            if (ntok != 2U) {
                printf("Usage: index <field>\n");
                continue;
            }
            docdb_status_t st = docdb_collection_create_index(col, toks[1]);
            printf("Secondary index on '%s': %s\n", toks[1], docdb_status_str(st));
        } else {
            printf("Unknown command '%s' (type 'help')\n", toks[0]);
        }
    }
}

int main(int argc, char **argv) {
    bool is_server = false;
    uint16_t port = 27017U;
    const char *db_path = "data/collection.db";

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--server") == 0 || strcmp(argv[i], "-s") == 0) {
            is_server = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                int p = atoi(argv[++i]);
                if (p > 0 && p <= 65535) {
                    port = (uint16_t)p;
                }
            }
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("Usage: %s [db_path] [--server [port]]\n", argv[0]);
            return 0;
        } else {
            db_path = argv[i];
        }
    }

    docdb_collection_t col;
    docdb_status_t st = docdb_collection_open(db_path, 64U, &col);
    if (st != DOCDB_OK) {
        fprintf(stderr, "Failed to open '%s': %s\n", db_path, docdb_status_str(st));
        return 1;
    }

    if (is_server) {
        signal(SIGINT, handle_sigint);
        signal(SIGTERM, handle_sigint);

        docdb_server_cfg_t cfg = {
            .col = &col,
            .port = port,
            .stop_flag = &g_server_stop
        };

        uint16_t bound_port = 0U;
        printf("Starting docdb TCP server on 127.0.0.1:%u (DB: %s)...\n", port, db_path);
        printf("Press Ctrl+C to stop.\n");

        st = docdb_server_run(&cfg, &bound_port);
        if (st != DOCDB_OK) {
            fprintf(stderr, "Server error: %s\n", docdb_status_str(st));
        }
    } else {
        run_repl(&col, db_path);
    }

    st = docdb_collection_close(&col);
    if (st != DOCDB_OK) {
        fprintf(stderr, "Close warning: %s\n", docdb_status_str(st));
        return 1;
    }
    return 0;
}