CC ?= gcc
STD := -std=c99
WARN := -Wall -Wextra -Werror -pedantic
POSIX := -D_POSIX_C_SOURCE=200809L
INC := -Iinclude

BASE_CFLAGS := $(STD) $(WARN) $(POSIX) $(INC)
DBG_CFLAGS  := $(BASE_CFLAGS) -g -O1 -fsanitize=address,undefined
REL_CFLAGS  := $(BASE_CFLAGS) -O3 -DNDEBUG
LDFLAGS_DBG := -fsanitize=address,undefined
LDFLAGS_REL :=

LIB_SRCS := \
	src/common/status.c \
	src/bson/oid.c \
	src/bson/bson.c

TEST_SRCS := \
	tests/unit/test_bson.c

LIB_DBG_OBJS  := $(patsubst src/%.c,build/dbg/%.o,$(LIB_SRCS))
LIB_REL_OBJS  := $(patsubst src/%.c,build/rel/%.o,$(LIB_SRCS))
TEST_DBG_OBJS := $(patsubst tests/%.c,build/dbg/tests/%.o,$(TEST_SRCS))

TEST_BIN := build/dbg/test_bson

.PHONY: all release test clean

all: test

release: $(LIB_REL_OBJS)

build/dbg/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(DBG_CFLAGS) -c $< -o $@

build/dbg/tests/%.o: tests/%.c
	@mkdir -p $(dir $@)
	$(CC) $(DBG_CFLAGS) -c $< -o $@

build/rel/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(REL_CFLAGS) -c $< -o $@

$(TEST_BIN): $(LIB_DBG_OBJS) $(TEST_DBG_OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(LIB_DBG_OBJS) $(TEST_DBG_OBJS) $(LDFLAGS_DBG) -o $@

test: $(TEST_BIN)
	./$(TEST_BIN)

clean:
	rm -rf build