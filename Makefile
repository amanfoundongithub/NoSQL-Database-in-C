CC ?= gcc
STD := -std=c99
WARN := -Wall -Wextra -Werror -pedantic
POSIX := -D_POSIX_C_SOURCE=200809L
INC := -Iinclude

BASE_CFLAGS := $(STD) $(WARN) $(POSIX) $(INC) -MMD -MP
DBG_CFLAGS  := $(BASE_CFLAGS) -g -O1 -fsanitize=address,undefined
REL_CFLAGS  := $(BASE_CFLAGS) -O3 -DNDEBUG
LDFLAGS_DBG := -fsanitize=address,undefined
LDFLAGS_REL :=

LIB_SRCS := \
	src/common/status.c \
	src/bson/oid.c \
	src/bson/bson.c \
	src/storage/pager.c \
	src/storage/heap.c \
	src/storage/wal.c \
	src/index/hash_idx.c \
	src/index/btree.c \
	src/query/filter.c \
	src/query/update.c \
	src/query/engine.c \
	src/net/server.c

TEST_SRCS := \
	tests/unit/test_bson.c \
	tests/unit/test_pager.c \
	tests/unit/test_heap.c \
	tests/unit/test_wal.c \
	tests/unit/test_hash_idx.c \
	tests/unit/test_btree.c \
	tests/unit/test_query.c \
	tests/unit/test_update.c \
	tests/unit/test_recovery.c \
	tests/unit/test_sec_idx.c \
	tests/unit/test_net.c

LIB_DBG_OBJS  := $(patsubst src/%.c,build/dbg/%.o,$(LIB_SRCS))
LIB_REL_OBJS  := $(patsubst src/%.c,build/rel/%.o,$(LIB_SRCS))
TEST_DBG_OBJS := $(patsubst tests/%.c,build/dbg/tests/%.o,$(TEST_SRCS))
ALL_DBG_DEPS  := $(LIB_DBG_OBJS:.o=.d) $(TEST_DBG_OBJS:.o=.d) build/dbg/main.d

CLI_DBG_BIN := build/dbg/docdb
CLI_REL_BIN := build/rel/docdb

TEST_BSON_BIN     := build/dbg/test_bson
TEST_PAGER_BIN    := build/dbg/test_pager
TEST_HEAP_BIN     := build/dbg/test_heap
TEST_WAL_BIN      := build/dbg/test_wal
TEST_HASH_IDX_BIN := build/dbg/test_hash_idx
TEST_BTREE_BIN    := build/dbg/test_btree
TEST_QUERY_BIN    := build/dbg/test_query
TEST_UPDATE_BIN   := build/dbg/test_update
TEST_RECOVERY_BIN := build/dbg/test_recovery
TEST_SEC_IDX_BIN  := build/dbg/test_sec_idx
TEST_NET_BIN      := build/dbg/test_net

.PHONY: all cli release test clean

all: cli test

cli: $(CLI_DBG_BIN)

release: $(CLI_REL_BIN)

build/dbg/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(DBG_CFLAGS) -c $< -o $@

build/dbg/tests/%.o: tests/%.c
	@mkdir -p $(dir $@)
	$(CC) $(DBG_CFLAGS) -c $< -o $@

build/rel/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(REL_CFLAGS) -c $< -o $@

$(CLI_DBG_BIN): $(LIB_DBG_OBJS) build/dbg/main.o
	@mkdir -p $(dir $@)
	$(CC) $(LIB_DBG_OBJS) build/dbg/main.o $(LDFLAGS_DBG) -o $@

$(CLI_REL_BIN): $(LIB_REL_OBJS) build/rel/main.o
	@mkdir -p $(dir $@)
	$(CC) $(LIB_REL_OBJS) build/rel/main.o $(LDFLAGS_REL) -o $@

$(TEST_BSON_BIN): $(LIB_DBG_OBJS) build/dbg/tests/unit/test_bson.o
	@mkdir -p $(dir $@)
	$(CC) $(LIB_DBG_OBJS) build/dbg/tests/unit/test_bson.o $(LDFLAGS_DBG) -o $@

$(TEST_PAGER_BIN): $(LIB_DBG_OBJS) build/dbg/tests/unit/test_pager.o
	@mkdir -p $(dir $@)
	$(CC) $(LIB_DBG_OBJS) build/dbg/tests/unit/test_pager.o $(LDFLAGS_DBG) -o $@

$(TEST_HEAP_BIN): $(LIB_DBG_OBJS) build/dbg/tests/unit/test_heap.o
	@mkdir -p $(dir $@)
	$(CC) $(LIB_DBG_OBJS) build/dbg/tests/unit/test_heap.o $(LDFLAGS_DBG) -o $@

$(TEST_WAL_BIN): $(LIB_DBG_OBJS) build/dbg/tests/unit/test_wal.o
	@mkdir -p $(dir $@)
	$(CC) $(LIB_DBG_OBJS) build/dbg/tests/unit/test_wal.o $(LDFLAGS_DBG) -o $@

$(TEST_HASH_IDX_BIN): $(LIB_DBG_OBJS) build/dbg/tests/unit/test_hash_idx.o
	@mkdir -p $(dir $@)
	$(CC) $(LIB_DBG_OBJS) build/dbg/tests/unit/test_hash_idx.o $(LDFLAGS_DBG) -o $@

$(TEST_BTREE_BIN): $(LIB_DBG_OBJS) build/dbg/tests/unit/test_btree.o
	@mkdir -p $(dir $@)
	$(CC) $(LIB_DBG_OBJS) build/dbg/tests/unit/test_btree.o $(LDFLAGS_DBG) -o $@

$(TEST_QUERY_BIN): $(LIB_DBG_OBJS) build/dbg/tests/unit/test_query.o
	@mkdir -p $(dir $@)
	$(CC) $(LIB_DBG_OBJS) build/dbg/tests/unit/test_query.o $(LDFLAGS_DBG) -o $@

$(TEST_UPDATE_BIN): $(LIB_DBG_OBJS) build/dbg/tests/unit/test_update.o
	@mkdir -p $(dir $@)
	$(CC) $(LIB_DBG_OBJS) build/dbg/tests/unit/test_update.o $(LDFLAGS_DBG) -o $@

$(TEST_RECOVERY_BIN): $(LIB_DBG_OBJS) build/dbg/tests/unit/test_recovery.o
	@mkdir -p $(dir $@)
	$(CC) $(LIB_DBG_OBJS) build/dbg/tests/unit/test_recovery.o $(LDFLAGS_DBG) -o $@

$(TEST_SEC_IDX_BIN): $(LIB_DBG_OBJS) build/dbg/tests/unit/test_sec_idx.o
	@mkdir -p $(dir $@)
	$(CC) $(LIB_DBG_OBJS) build/dbg/tests/unit/test_sec_idx.o $(LDFLAGS_DBG) -o $@

$(TEST_NET_BIN): $(LIB_DBG_OBJS) build/dbg/tests/unit/test_net.o
	@mkdir -p $(dir $@)
	$(CC) $(LIB_DBG_OBJS) build/dbg/tests/unit/test_net.o $(LDFLAGS_DBG) -o $@

test: $(TEST_BSON_BIN) $(TEST_PAGER_BIN) $(TEST_HEAP_BIN) $(TEST_WAL_BIN) $(TEST_HASH_IDX_BIN) $(TEST_BTREE_BIN) $(TEST_QUERY_BIN) $(TEST_UPDATE_BIN) $(TEST_RECOVERY_BIN) $(TEST_SEC_IDX_BIN) $(TEST_NET_BIN)
	./$(TEST_BSON_BIN)
	./$(TEST_PAGER_BIN)
	./$(TEST_HEAP_BIN)
	./$(TEST_WAL_BIN)
	./$(TEST_HASH_IDX_BIN)
	./$(TEST_BTREE_BIN)
	./$(TEST_QUERY_BIN)
	./$(TEST_UPDATE_BIN)
	./$(TEST_RECOVERY_BIN)
	./$(TEST_SEC_IDX_BIN)
	./$(TEST_NET_BIN)

-include $(ALL_DBG_DEPS)

clean:
	rm -rf build