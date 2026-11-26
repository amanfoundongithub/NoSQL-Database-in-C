#ifndef DOCDB_NET_SERVER_H
#define DOCDB_NET_SERVER_H

#include "docdb/query/engine.h"
#include "docdb/status.h"
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    docdb_collection_t *col;
    uint16_t            port;       
    atomic_bool        *stop_flag;  
} docdb_server_cfg_t;

docdb_status_t docdb_server_run(const docdb_server_cfg_t *cfg, uint16_t *out_bound_port);

#endif