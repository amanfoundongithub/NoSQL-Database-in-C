/* src/net/server.c */
#include "docdb/net/server.h"
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define NET_RECV_BUF 2048U
#define NET_MAX_ARGS 24U

static docdb_status_t send_all(int fd, const char *buf, size_t len) {
    size_t sent = 0U;
    while (sent < len) {
        ssize_t n = send(fd, buf + sent, len - sent, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return DOCDB_ERR_IO;
        }
        if (n == 0) return DOCDB_ERR_IO;
        sent += (size_t)n;
    }
    return DOCDB_OK;
}

static docdb_status_t send_line(int fd, const char *line) {
    size_t len = strlen(line);
    docdb_status_t st = send_all(fd, line, len);
    if (st != DOCDB_OK) return st;
    return send_all(fd, "\n", 1U);
}

static size_t split_ws(char *s, char *argv[NET_MAX_ARGS]) {
    size_t argc = 0U;
    char *p = s;
    while (*p != '\0' && argc < NET_MAX_ARGS) {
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

static docdb_status_t count_cb(const uint8_t *doc_buf, uint16_t doc_len, void *ctx) {
    (void)doc_buf;
    (void)doc_len;
    size_t *cnt = (size_t *)ctx;
    (*cnt)++;
    return DOCDB_OK;
}

/* Returns true if client requested session close */
static bool handle_command_line(docdb_collection_t *col, int client_fd, char *line) {
    char *argv[NET_MAX_ARGS];
    size_t argc = split_ws(line, argv);
    if (argc == 0U) return false;

    if (strcmp(argv[0], "QUIT") == 0) {
        (void)send_line(client_fd, "+BYE");
        return true;
    }

    if (strcmp(argv[0], "PING") == 0) {
        (void)send_line(client_fd, "+PONG");
        return false;
    }

    if (strcmp(argv[0], "COUNT") == 0) {
        size_t total = 0U;
        docdb_status_t st = docdb_collection_find(col, NULL, count_cb, &total);
        if (st != DOCDB_OK) {
            (void)send_line(client_fd, "-ERR scan failed");
            return false;
        }
        char resp[64];
        snprintf(resp, sizeof(resp), "+%zu", total);
        (void)send_line(client_fd, resp);
        return false;
    }

    if (strcmp(argv[0], "INSERT") == 0) {
        if (argc < 2U) {
            (void)send_line(client_fd, "-ERR usage: INSERT key=val ...");
            return false;
        }

        docdb_bson_builder_t b;
        if (docdb_bson_builder_init(&b, 128U) != DOCDB_OK) {
            (void)send_line(client_fd, "-ERR nomem");
            return false;
        }

        for (size_t i = 1U; i < argc; ++i) {
            char *eq = strchr(argv[i], '=');
            if (!eq || eq == argv[i] || eq[1] == '\0') {
                docdb_bson_builder_destroy(&b);
                (void)send_line(client_fd, "-ERR expected key=val");
                return false;
            }
            *eq = '\0';
            docdb_status_t st = docdb_bson_append_string(&b, argv[i], eq + 1);
            if (st != DOCDB_OK) {
                docdb_bson_builder_destroy(&b);
                (void)send_line(client_fd, "-ERR append failed");
                return false;
            }
        }

        if (docdb_bson_builder_finish(&b) != DOCDB_OK) {
            docdb_bson_builder_destroy(&b);
            (void)send_line(client_fd, "-ERR finish failed");
            return false;
        }

        docdb_oid_t oid;
        docdb_status_t st = docdb_collection_insert(col, b.data, b.size, &oid);
        docdb_bson_builder_destroy(&b);
        if (st != DOCDB_OK) {
            char err_msg[96];
            snprintf(err_msg, sizeof(err_msg), "-ERR %s", docdb_status_str(st));
            (void)send_line(client_fd, err_msg);
            return false;
        }

        char hex[25];
        docdb_oid_to_hex(&oid, hex);
        char ok_msg[64];
        snprintf(ok_msg, sizeof(ok_msg), "+%s", hex);
        (void)send_line(client_fd, ok_msg);
        return false;
    }

    if (strcmp(argv[0], "GET") == 0) {
        if (argc != 2U) {
            (void)send_line(client_fd, "-ERR usage: GET <oid>");
            return false;
        }
        docdb_oid_t oid;
        if (docdb_oid_from_hex(argv[1], &oid) != DOCDB_OK) {
            (void)send_line(client_fd, "-ERR invalid oid");
            return false;
        }
        uint8_t *buf = NULL;
        uint16_t len = 0U;
        docdb_status_t st = docdb_collection_find_by_id(col, &oid, &buf, &len);
        if (st != DOCDB_OK) {
            (void)send_line(client_fd, "-ERR NOT_FOUND");
            return false;
        }
        free(buf);
        (void)send_line(client_fd, "+FOUND");
        return false;
    }

    if (strcmp(argv[0], "DEL") == 0) {
        if (argc != 2U) {
            (void)send_line(client_fd, "-ERR usage: DEL <oid>");
            return false;
        }
        docdb_oid_t oid;
        if (docdb_oid_from_hex(argv[1], &oid) != DOCDB_OK) {
            (void)send_line(client_fd, "-ERR invalid oid");
            return false;
        }
        docdb_status_t st = docdb_collection_delete_by_id(col, &oid);
        if (st != DOCDB_OK) {
            (void)send_line(client_fd, "-ERR delete failed");
            return false;
        }
        (void)send_line(client_fd, "+DELETED");
        return false;
    }

    (void)send_line(client_fd, "-ERR unknown command");
    return false;
}

static void serve_client(docdb_collection_t *col, int client_fd) {
    char line[NET_RECV_BUF];
    size_t line_len = 0U;

    while (true) {
        char chunk[512];
        ssize_t n = recv(client_fd, chunk, sizeof(chunk), 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;

        for (ssize_t i = 0; i < n; ++i) {
            char c = chunk[i];
            if (c == '\n') {
                line[line_len] = '\0';
                bool done = handle_command_line(col, client_fd, line);
                line_len = 0U;
                if (done) return;
            } else if (line_len + 1U < sizeof(line)) {
                line[line_len++] = c;
            }
        }
    }
}

static bool should_stop(const docdb_server_cfg_t *cfg) {
    if (!cfg || !cfg->stop_flag) return false;
    return atomic_load_explicit(cfg->stop_flag, memory_order_acquire);
}

docdb_status_t docdb_server_run(const docdb_server_cfg_t *cfg, uint16_t *out_bound_port) {
    if (!cfg || !cfg->col) return DOCDB_ERR_INVALID_ARG;

    int srv_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (srv_fd < 0) return DOCDB_ERR_IO;

    int opt = 1;
    (void)setsockopt(srv_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct timeval tv = { .tv_sec = 0, .tv_usec = 100000 }; /* 100 ms poll interval */
    (void)setsockopt(srv_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(0x7F000001U); /* 127.0.0.1 */
    addr.sin_port = htons(cfg->port);

    if (bind(srv_fd, (const struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(srv_fd);
        return DOCDB_ERR_IO;
    }

    if (out_bound_port) {
        struct sockaddr_in bound;
        socklen_t blen = sizeof(bound);
        if (getsockname(srv_fd, (struct sockaddr *)&bound, &blen) == 0) {
            *out_bound_port = ntohs(bound.sin_port);
        }
    }

    if (listen(srv_fd, 16) != 0) {
        close(srv_fd);
        return DOCDB_ERR_IO;
    }

    while (!should_stop(cfg)) {
        int client_fd = accept(srv_fd, NULL, NULL);
        if (client_fd < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                continue;
            }
            close(srv_fd);
            return DOCDB_ERR_IO;
        }

        serve_client(cfg->col, client_fd);
        close(client_fd);
    }

    close(srv_fd);
    return DOCDB_OK;
}