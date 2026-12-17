# Zox Makefile

CC      = gcc
PREFIX  ?= /usr/local
DESTDIR ?=
ZOX_ALLOC_STATS ?= 0

# Interpreter sources (no codegen)
AST_SRCS = src/ast/ast_nodes.c src/ast/ast_free.c
AST_SERIAL_SRCS = src/ast/ast_serial.c
PARSER_SRCS = src/lexer.c \
              src/parser/parser_core.c src/parser/parser_exprs.c src/parser/parser_stmts.c

SRCS    = src/main.c \
          $(AST_SRCS) \
          $(AST_SERIAL_SRCS) \
          $(PARSER_SRCS) \
          src/values.c \
          src/eval/eval_core.c src/eval/eval_ops.c src/eval/eval_control.c \
          src/eval/eval_collections.c src/eval/eval_funcs.c src/eval/eval_import.c \
          src/malloc_safe.c src/zox_alloc.c src/env.c src/debug.c src/hash.c src/builtins.c src/global.c src/native_modules.c

# Compiler sources (parser + codegen only, no eval/runtime)
ZOXC_SRCS = src/zoxc.c src/codegen/core.c src/codegen/analysis.c src/codegen/stmt.c src/codegen/expr.c \
            $(AST_SRCS) \
            $(PARSER_SRCS) \
            src/values.c src/env.c \
            src/malloc_safe.c src/zox_alloc.c src/hash.c src/global.c src/debug.c

LIBS     = -lm -ldl -Wl,--export-dynamic
BIN      = zox
CPPFLAGS = -Isrc -DZOX_ALLOC_STATS=$(ZOX_ALLOC_STATS)

# Runtime linked into every binary zoxc produces: the interpreter without its
# main(), plus the helpers the generated C calls.
RT_LIB   = libzoxrt.a
RT_DIR   = build/rt
RT_SRCS  = src/zox_rt.c $(filter-out src/main.c,$(SRCS))
RT_OBJS  = $(patsubst src/%.c,$(RT_DIR)/%.o,$(RT_SRCS))
SRC_HEADERS = $(wildcard src/*.h src/*/*.h)

CFLAGS_RELEASE = -O2 $(CPPFLAGS)
CFLAGS_DEV     = -g -fsanitize=address -fno-omit-frame-pointer $(CPPFLAGS)
CFLAGS_LIB     = -shared -fPIC -O2 $(CPPFLAGS)
RT_CFLAGS      ?= $(CFLAGS_RELEASE)

# Dynamic module sources live in src; loadable libraries stay in lib.
LIB_SRCS := $(wildcard src/lib/*.c)
LIB_SOS  := $(patsubst src/lib/%.c,lib/%.so,$(LIB_SRCS))

.PHONY: all dev alloc-stats compiler runtime runtime-lto compiler-test compiler-test-lto process-test test libs buildlib full fulldev testlib testlibs perf perf-update bench-leak clean install listlibs help

## Build interpreter and compiler (default).
all: $(BIN) zoxc

$(BIN): $(SRCS) $(SRC_HEADERS) $(wildcard src/native_modules/*.c) Makefile
	$(CC) $(CFLAGS_RELEASE) -o $(BIN) $(SRCS) $(LIBS)

## Build AOT compiler binary and the runtime it links against.
compiler: zoxc

zoxc: $(ZOXC_SRCS) $(SRC_HEADERS) $(RT_LIB) Makefile
	$(CC) $(CFLAGS_RELEASE) -o zoxc $(ZOXC_SRCS) -lm

## Build the runtime library for compiled programs.
runtime: $(RT_LIB)

## Build a separate runtime with link-time optimization; normal builds stay intact.
runtime-lto:
	$(MAKE) RT_LIB=libzoxrt_lto.a RT_DIR=build/rt-lto RT_CFLAGS='$(CFLAGS_RELEASE) -flto' runtime

$(RT_LIB): $(RT_OBJS)
	rm -f $@
	ar rcs $@ $(RT_OBJS)

$(RT_DIR)/%.o: src/%.c Makefile
	@mkdir -p $(dir $@)
	$(CC) $(RT_CFLAGS) -MMD -MP -c -o $@ $<

-include $(RT_OBJS:.o=.d)

## Compare zox vs zoxc output on the examples and the unit tests.
compiler-test: all
	@bash scripts/test_compiler.sh
	@python3 scripts/test_compiler_diagnostics.py
	@python3 scripts/test_process.py

compiler-test-lto: all runtime-lto
	@ZOX_TEST_LTO=1 bash scripts/test_compiler.sh
	@ZOX_TEST_LTO=1 python3 scripts/test_compiler_diagnostics.py
	@ZOX_TEST_LTO=1 python3 scripts/test_process.py

## Check process concurrency, diagnostics and resource cleanup on both runtimes.
process-test: all
	./$(BIN) tests/unit/process_module.zo
	@bash scripts/test_compiler.sh tests/unit/process_module.zo examples/process.zo
	@python3 scripts/test_process.py

## Build interpreter with AddressSanitizer.
dev:
	$(CC) $(CFLAGS_DEV) -o $(BIN) $(SRCS) $(LIBS)

## Build core with allocator stats enabled.
alloc-stats:
	$(MAKE) ZOX_ALLOC_STATS=1 all

## Build all src/lib/*.c files into lib/*.so.
libs: $(LIB_SOS)

lib/%.so: src/lib/%.c $(SRC_HEADERS) Makefile
	$(CC) $(CFLAGS_LIB) -o $@ $< -Isrc

## Build specific lib: make buildlib LIB=json.
buildlib:
	$(CC) $(CFLAGS_LIB) -o lib/$(LIB).so src/lib/$(LIB).c -Isrc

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
	rm -f $(BIN) zoxc $(RT_LIB) libzoxrt_lto.a $(LIB_SOS)
	rm -rf $(RT_DIR) build/rt-lto

## Install binaries and runtime; DESTDIR supports a staged installation.
install: all
	mkdir -p "$(DESTDIR)$(PREFIX)/bin" "$(DESTDIR)$(PREFIX)/lib/zox/eval"
	cp $(BIN) zoxc "$(DESTDIR)$(PREFIX)/bin/"
	cp $(RT_LIB) src/*.h "$(DESTDIR)$(PREFIX)/lib/zox/"
	@if [ -f libzoxrt_lto.a ]; then cp libzoxrt_lto.a "$(DESTDIR)$(PREFIX)/lib/zox/"; fi
	cp src/eval/*.h "$(DESTDIR)$(PREFIX)/lib/zox/eval/"

## List available libs.
listlibs:
	@echo "Available module sources in src/lib/:"
	@for f in $(LIB_SRCS); do echo "  $$(basename $$f .c)"; done

## Help.
help:
	@echo "Available targets:"
	@echo "  make          - build zox and zoxc (release)"
	@echo "  make dev      - build core with AddressSanitizer"
	@echo "  make alloc-stats - build core with allocator stats enabled"
	@echo "  make compiler - build zoxc and its runtime (libzoxrt.a)"
	@echo "  make compiler-test - compare zox vs zoxc on the examples and unit tests"
	@echo "  make process-test - check process concurrency and resource cleanup"
	@echo "  make runtime-lto - build the optional runtime for zoxc --lto"
	@echo "  make compiler-test-lto - check equivalence and diagnostics with LTO"
	@echo "  make libs     - build src/lib/*.c into lib/*.so"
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
