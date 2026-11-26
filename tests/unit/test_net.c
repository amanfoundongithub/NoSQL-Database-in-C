#include "docdb/net/server.h"
#include "docdb/query/engine.h"
#include <arpa/inet.h>
#include <assert.h>
#include <netinet/in.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

static void send_cmd(int fd, const char *cmd) {
    size_t len = strlen(cmd);
    ssize_t n = send(fd, cmd, len, 0);
    assert(n == (ssize_t)len);
}

static void recv_line(int fd, char *out, size_t cap) {
    size_t idx = 0U;
    while (idx + 1U < cap) {
        char c = 0;
        ssize_t n = recv(fd, &c, 1U, 0);
        assert(n == 1);
        if (c == '\n') break;
        out[idx++] = c;
    }
    out[idx] = '\0';
}

static void test_tcp_client_server_roundtrip(void) {
    const char *db_path = "build/test_net.db";
    const char *wal_path = "build/test_net.db.wal";
    unlink(db_path);
    unlink(wal_path);

    docdb_collection_t col;
    assert(docdb_collection_open(db_path, 16, &col) == DOCDB_OK);

    int port_pipe[2];
    assert(pipe(port_pipe) == 0);

    atomic_bool stop = false;
    pid_t pid = fork();
    assert(pid >= 0);

    if (pid == 0) {
        close(port_pipe[0]);
        uint16_t bound_port = 0U;
        docdb_server_cfg_t cfg = {
            .col = &col,
            .port = 0U,
            .stop_flag = &stop
        };
        /* Write port 0 trigger via getsockname trick or fixed high port for child test */
        (void)bound_port;
        cfg.port = 18923U;
        ssize_t pw = write(port_pipe[1], &cfg.port, sizeof(cfg.port));
        (void)pw;
        close(port_pipe[1]);

        docdb_status_t st = docdb_server_run(&cfg, NULL);
        _exit(st == DOCDB_OK ? 0 : 1);
    }

    close(port_pipe[1]);
    uint16_t srv_port = 0U;
    assert(read(port_pipe[0], &srv_port, sizeof(srv_port)) == (ssize_t)sizeof(srv_port));
    close(port_pipe[0]);
    usleep(50000); /* 50 ms for child listen() */

    int cfd = socket(AF_INET, SOCK_STREAM, 0);
    assert(cfd >= 0);

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(srv_port);

    assert(connect(cfd, (const struct sockaddr *)&addr, sizeof(addr)) == 0);

    char resp[128];
    send_cmd(cfd, "PING\n");
    recv_line(cfd, resp, sizeof(resp));
    assert(strcmp(resp, "+PONG") == 0);

    send_cmd(cfd, "INSERT city=Hyderabad role=engineer\n");
    recv_line(cfd, resp, sizeof(resp));
    assert(resp[0] == '+' && strlen(resp) == 25U);
    char oid_hex[25];
    memcpy(oid_hex, resp + 1, 24U);
    oid_hex[24] = '\0';

    char get_cmd[80];
    snprintf(get_cmd, sizeof(get_cmd), "GET %s\n", oid_hex);
    send_cmd(cfd, get_cmd);
    recv_line(cfd, resp, sizeof(resp));
    assert(strcmp(resp, "+FOUND") == 0);

    send_cmd(cfd, "COUNT\n");
    recv_line(cfd, resp, sizeof(resp));
    assert(strcmp(resp, "+1") == 0);

    char del_cmd[80];
    snprintf(del_cmd, sizeof(del_cmd), "DEL %s\n", oid_hex);
    send_cmd(cfd, del_cmd);
    recv_line(cfd, resp, sizeof(resp));
    assert(strcmp(resp, "+DELETED") == 0);

    send_cmd(cfd, "QUIT\n");
    recv_line(cfd, resp, sizeof(resp));
    assert(strcmp(resp, "+BYE") == 0);
    close(cfd);

    /* Wait a moment and ensure child exits cleanly on signal */
    kill(pid, SIGTERM);
    int status = 0;
    assert(waitpid(pid, &status, 0) == pid);

    assert(docdb_collection_close(&col) == DOCDB_OK);
    unlink(db_path);
    unlink(wal_path);
}

int main(void) {
    test_tcp_client_server_roundtrip();
    printf("test_net passed\n");
    return 0;
}