# Zox Makefile

CC      = gcc
ZOX_ALLOC_STATS ?= 0

# Interpreter sources (no codegen)
AST_SRCS = ast/ast_nodes.c ast/ast_free.c
AST_SERIAL_SRCS = ast/ast_serial.c
PARSER_SRCS = lexer.c \
              parser/parser_core.c parser/parser_exprs.c parser/parser_stmts.c

SRCS    = main.c \
          $(AST_SRCS) \
          $(AST_SERIAL_SRCS) \
          $(PARSER_SRCS) \
          values.c \
          eval/eval_core.c eval/eval_ops.c eval/eval_control.c \
          eval/eval_collections.c eval/eval_funcs.c eval/eval_import.c \
          malloc_safe.c zox_alloc.c env.c debug.c hash.c builtins.c global.c native_modules.c

# Compiler sources (parser + codegen only, no eval/runtime)
ZOXC_SRCS = zoxc.c codegen/core.c codegen/analysis.c codegen/stmt.c codegen/expr.c \
            $(AST_SRCS) \
            $(PARSER_SRCS) \
            values.c env.c \
            malloc_safe.c zox_alloc.c hash.c global.c debug.c

LIBS     = -lm -ldl -Wl,--export-dynamic
BIN      = zox
CPPFLAGS = -DZOX_ALLOC_STATS=$(ZOX_ALLOC_STATS)

# Runtime linked into every binary zoxc produces: the interpreter without its
# main(), plus the helpers the generated C calls.
RT_LIB   = libzoxrt.a
RT_DIR   = build/rt
RT_SRCS  = zox_rt.c $(filter-out main.c,$(SRCS))
RT_OBJS  = $(RT_SRCS:%.c=$(RT_DIR)/%.o)

CFLAGS_RELEASE = -O2 $(CPPFLAGS)
CFLAGS_DEV     = -g -fsanitize=address -fno-omit-frame-pointer $(CPPFLAGS)
CFLAGS_LIB     = -shared -fPIC -O2 $(CPPFLAGS)

# Auto-discover lib/*.c files.
LIB_SRCS := $(wildcard lib/*.c)
LIB_SOS  := $(LIB_SRCS:.c=.so)

.PHONY: all dev alloc-stats compiler runtime compiler-test test libs buildlib full fulldev testlib testlibs perf perf-update bench-leak clean install listlibs help

## Build interpreter and compiler (default).
all: $(BIN) zoxc

$(BIN): $(SRCS)
	$(CC) $(CFLAGS_RELEASE) -o $(BIN) $(SRCS) $(LIBS)

## Build AOT compiler binary and the runtime it links against.
compiler: zoxc

zoxc: $(ZOXC_SRCS) codegen.h codegen/internal.h $(RT_LIB)
	$(CC) $(CFLAGS_RELEASE) -o zoxc $(ZOXC_SRCS) -lm

## Build the runtime library for compiled programs.
runtime: $(RT_LIB)

$(RT_LIB): $(RT_OBJS)
	rm -f $@
	ar rcs $@ $(RT_OBJS)

$(RT_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS_RELEASE) -MMD -MP -c -o $@ $<

-include $(RT_OBJS:.o=.d)

## Compare zox vs zoxc output on the examples and the unit tests.
compiler-test: all
	@bash scripts/test_compiler.sh

## Build interpreter with AddressSanitizer.
dev:
	$(CC) $(CFLAGS_DEV) -o $(BIN) $(SRCS) $(LIBS)

## Build core with allocator stats enabled.
alloc-stats:
	$(MAKE) ZOX_ALLOC_STATS=1 all

## Build all lib/*.c files into lib/*.so.
libs: $(LIB_SOS)

lib/%.so: lib/%.c
	$(CC) $(CFLAGS_LIB) -o $@ $< -I.

## Build specific lib: make buildlib LIB=json.
buildlib:
	$(CC) $(CFLAGS_LIB) -o lib/$(LIB).so lib/$(LIB).c -I.

## Build core and all libs.
full: all libs

## Build dev core and all libs.
fulldev: dev libs

## Build release and run test suite.
test: all
	./$(BIN) tests/run_unit_tests.zo


## Test specific lib: make testlib LIB=json.
testlib: all libs
	@./$(BIN) tests/libs/unit/$(LIB).zo

## Test all libs in tests/libs/unit/.
testlibs: all libs
	./$(BIN) tests/run_libs_unit_tests.zo

## Performance regression tests for bench.zo and bench_memory.zo.
perf: all
	@bash scripts/perf_test.sh

## Save current performance baselines for bench.zo and bench_memory.zo.
perf-update: all
	@bash scripts/perf_test.sh --update

## Run benchmarks in dev mode to detect memory leaks.
bench-leak: fulldev
	@echo "Checking leaks in bench.zo..."
	@ASAN_OPTIONS=detect_leaks=1 ./$(BIN) tests/benchmarks/bench.zo > /dev/null
	@echo "Checking leaks in bench_memory.zo..."
	@ASAN_OPTIONS=detect_leaks=1 ./$(BIN) tests/benchmarks/bench_memory.zo > /dev/null
	@echo "No leaks detected."

## Remove binaries and compiled libs.
clean:
	rm -f $(BIN) zoxc $(RT_LIB) $(LIB_SOS)
	rm -rf $(RT_DIR)

## Install into /usr/local/bin.
install: all
	cp $(BIN) /usr/local/bin/$(BIN)
	cp zoxc /usr/local/bin/zoxc
	mkdir -p /usr/local/lib/zox/eval
	cp $(RT_LIB) *.h /usr/local/lib/zox/
	cp eval/*.h /usr/local/lib/zox/eval/

## List available libs.
listlibs:
	@echo "Available libs in lib/:"
	@for f in $(LIB_SRCS); do echo "  $$(basename $$f .c)"; done

## Help.
help:
	@echo "Available targets:"
	@echo "  make          - build zox and zoxc (release)"
	@echo "  make dev      - build core with AddressSanitizer"
	@echo "  make alloc-stats - build core with allocator stats enabled"
	@echo "  make compiler - build zoxc and its runtime (libzoxrt.a)"
	@echo "  make compiler-test - compare zox vs zoxc on the examples and unit tests"
	@echo "  make libs     - build all libs in lib/*.c"
	@echo "  make buildlib LIB=json  - build lib/json.so"
	@echo "  make full     - core + all libs"
	@echo "  make fulldev  - dev core + all libs"
	@echo "  make test     - build and run test suite"
	@echo "  make testlibs - run all library unit tests"
	@echo "  make perf     - run performance regression tests"
	@echo "  make perf-update - update performance baselines"
	@echo "  make bench-leak - run benchmarks with leak detection"
	@echo "  make listlibs - list available libs"
	@echo "  make clean    - remove binary and compiled .so files"
	@echo "  make install  - install into /usr/local/bin"
