# Zox v2.0.0

Zox is a small expression-based language written in C. It runs on an
interpreter and can also be compiled ahead of time to native binaries.

It exists as an educational interpreter: lexer, parser, AST, evaluator,
scopes, native modules, dynamic modules, and manual memory management are kept
visible and hackable.

`v1.0.0` was the arena-based interpreter baseline; `v2.0.0` adopts value
semantics, a NaN-boxed `ZoxVal` runtime, the `zoxc` ahead-of-time compiler, and
the POSIX `process` module.

## Build

```bash
make          # release build: zox, zoxc and libzoxrt.a
make compiler # zoxc and its runtime only
make compiler-test # compare zox vs zoxc on examples and unit tests
make process-test # process concurrency and lifecycle checks on both runtimes
make dev      # AddressSanitizer build
make libs     # build lib/*.so dynamic modules
make full     # core + dynamic modules
make test     # legacy regression tests
make testlibs # legacy library tests
make perf     # perf regression tests
make perf-update # refresh perf baselines
make clean
```

See [`docs/testing.md`](docs/testing.md) for the full testing guide.

CMake 3.20 or newer is also supported:

```bash
cmake -S . -B build/cmake-release -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_RUNTIME_OUTPUT_DIRECTORY="$PWD"
cmake --build build/cmake-release --parallel 2
```

Add `-DZOX_BUILD_LTO_RUNTIME=ON` to the configure command to also build the
runtime used by `zoxc --lto`. Dynamic modules are built with `make libs`.

Manual build:

```bash
gcc -O2 -o zox \
  src/main.c src/ast/ast_nodes.c src/ast/ast_free.c src/ast/ast_serial.c \
  src/lexer.c src/parser/parser_core.c src/parser/parser_exprs.c src/parser/parser_stmts.c \
  src/values.c src/eval/eval_core.c src/eval/eval_ops.c src/eval/eval_control.c \
  src/eval/eval_collections.c src/eval/eval_funcs.c src/eval/eval_import.c \
  src/malloc_safe.c src/zox_alloc.c src/env.c src/debug.c src/hash.c src/builtins.c src/global.c src/native_modules.c \
  -lm -ldl -Wl,--export-dynamic
```

## Run

```bash
./zox              # REPL
./zox file.zo      # run file
```

REPL:

```text
Zox REPL
>>> $ square(n) { n * n }
<function>
>>> square(4)
16
>>> let xs = {1, 2, 3};
{1, 2, 3}
>>> xs[1]
2
```

## Compiler

`zoxc` compiles a Zox program to C and calls the system C compiler to produce a
native binary, linked against the Zox runtime (`libzoxrt.a`):

```text
script.zo -> zoxc -> script.c -> cc -> binary
                                  ^
                            libzoxrt.a
```

```bash
./zoxc script.zo -o script       # native binary
./zoxc script.zo --emit-c out.c  # only the generated C
./zoxc script.zo -o script -O3 -g --strip
make runtime-lto                # optional runtime built with -flto
./zoxc script.zo -o script --lto # optimize generated C together with the runtime
```

Runtime errors include the original `.zo` filename, line and column, including
errors inside compiled imports. The interpreter preserves the same positions in
its AST cache. LTO requires the same C toolchain used to build `libzoxrt_lto.a`;
it is optional because compilation takes longer and gains depend on the workload.

The generated C is the evaluator unrolled, so a compiled program behaves like
`./zox script.zo` (same output and exit status), including value semantics and
closures. Every language feature is supported. Imported `.zo` modules are
compiled into the binary, which therefore does not need them at run time. Native
`lib/*.so` modules are still loaded with `dlopen`, from the same paths as the
interpreter.

Earlier measurements showed compiled programs running roughly 2x to 14x faster
than the interpreter on the benchmarks in [`COMPILER_PLAN.md`](COMPILER_PLAN.md) (locals live in C
variables, operators are inline, calls to top-level functions are direct), with
the same memory use. The plan also lists what is still open. Requires Linux and a C compiler
(`CC`, default `cc`). `zoxc` finds `libzoxrt.a` next to itself, in `../lib/zox`,
or in `$ZOX_RUNTIME_DIR`. Runtime headers are read from `src/` in a checkout,
or from the runtime directory in an installed copy.

## Language

Zox is dynamically typed. Blocks return their last evaluated value.

| Type | Literal |
|---|---|
| `nil` | `nil` |
| `boolean` | `true`, `false` |
| `number` | `42`, `3.14`, `-7` |
| `string` | `"hello"`, `'world'` |
| `list` | `{1, "two", true}` |
| `dict` | `["x" -> 1; "y" -> 2]` |
| `function` | `$ f(x) { x * 2 }` |

## Performance

Zox includes several optimizations for speed and memory:
- **Open Addressing:** Dictionaries use linear probing for cache-friendly lookups.
- **Copy-on-Write Values:** Lists, dicts and structs have value semantics; copies are shared until one side writes.
- **In-place Mutation:** Writes and `+` on a value with a single owner happen in place.
- **Deterministic Scopes:** Frames and blocks free their variables when they end; closures capture by copy.
- **ASan Clean:** Zero memory leaks in core operations.

## Syntax

Variables:

```zox
let name = "Zox";
let count = 3;
count = count + 1;
```

Functions:

```zox
$ add(a, b) {
    a + b
}

println(add(2, 3)) -# 5
```

Closures:

```zox
$ make_adder(n) {
    $ adder(x) { x + n }
}

let add5 = make_adder(5);
println(add5(10)) -# 15
```

Local functions capture outer locals by copy; module-level variables are shared.
Two local functions cannot call each other (define them at module level or pass
one to the other as an argument; see the "Known limitation" note in
`docs/language-spec.md`).
Collections are values: `let b = a` and function arguments never alias. See
`docs/language-spec.md` (Functions, Value Semantics).

Conditionals:

```zox
?(count > 10) {
    "large"
} :? (count > 0) {
    "positive"
} : {
    "zero"
}
```

Loops:

```zox
let i = 0;
#(i < 5) {
    println(i);
    i = i + 1
}

@(let j = 0; j < 5; j = j + 1) {
    println(j)
}
```

Control flow:

```zox
~!!  -# break
__>  -# continue
_>>  -# return
```

Comments:

```zox
let x = 5; -# line comment
-# full-line comment
```

## Collections

Lists use `{}`:

```zox
let xs = {1, 2, 3};
println(xs[0]);   -# 1
println(xs[-1]);  -# 3
println(xs[1:]);  -# {2, 3}

xs << 4;
println(xs);      -# {1, 2, 3, 4}
```

Dicts use `[]` and key access uses `{}`:

```zox
let user = ["name" -> "Ana"; "age" -> 28];
println(user{"name"}); -# Ana
user{"age"} = 29;
```

Collection operators:

| Operator | Meaning |
|---|---|
| `list + list` | concat (in-place if ref=1) |
| `list - list` | difference |
| `list * list` | Cartesian product |
| `list * n` | repeat |
| `list & list` | intersection |
| `list \| list` | union |
| `list ^ list` | symmetric difference |
| `list << x`   | append (in-place) |
| `dict + dict` | merge (in-place if ref=1) |
| `list &+ n` | element-wise add |
| `list &- n` | element-wise subtract |
| `list &* n` | element-wise multiply |
| `list &/ n` | element-wise divide |
| `list &% n` | element-wise modulo |

## Imports

```zox
~> math {abs, sqrt as root};
println(abs(-16));  -# 16
println(root(16));  -# 4
```

Import sources:

| Source | Examples |
|---|---|
| Native modules | `math`, `file`, `string`, `os`, `process` |
| Zox modules | `./`, `./lib/`, `./packages/` |
| Dynamic modules | `.so`, `.dll` path imports |

Dynamic module example:

```zox
~> "./lib/json.so" {parse, stringify};
let data = parse("{\"ok\":true}");
println(data{"ok"});
```

## Builtins

| Function | Summary |
|---|---|
| `print(value)` | print without newline |
| `println(value)` | print with newline |
| `len(value)` | string/list/dict length |
| `keys(dict)` | dict keys |
| `has_key(dict, k)`| true if key exists |
| `get(dict, k)`   | value or nil if missing |
| `setdefault(d,k,v)`| get value, or set and return v |
| `values(dict)` | dict values |
| `sum(list)` | numeric list sum |
| `find(target, value)` | index/key lookup, `-1` if missing |
| `copy(value)` | deep-copy lists/dicts |
| `typeof(value)` | runtime type name |
| `random()` | float in `[0, 1)` |
| `random_int(min, max)` | integer in `[min, max]` |

## Modules

Native modules:

| Module | Functions |
|---|---|
| `math` | `abs`, `sqrt`, `sin`, `cos`, `tan`, `log`, `pow`, `floor`, `ceil`, `round`, `min`, `max`, `lmin`, `lmax`, `average`, `median` |
| `file` | `open`, `fRead`, `fReadLine`, `fWrite`, `fSeek`, `fClose`, `fExists`, `fDelete`, `fCopy`, `fMove` |
| `string` | `upper`, `lower`, `trim`, `startsWith`, `endsWith`, `replace`, `split`, `join`, `toNumber`, `toString` |
| `os` | `exit`, `env`, `args`, `exec` |
| `process` | `spawn`, `poll`, `wait`, `terminate` (POSIX) |

Start independent processes before waiting for their results:

```zox
~> process {spawn, wait};
let a = spawn({"printf", "%s\n", "first job"});
let b = spawn({"printf", "%s\n", "second job"});
let ra = wait(a);
let rb = wait(b);
print(ra{"stdout"});
print(rb{"stdout"});
```

`spawn` passes arguments directly, searches `PATH`, and returns a `process`
handle immediately. `poll(handle)` returns `nil` while running; `wait(handle)`
blocks until completion. Both return a dictionary with `pid`, `exit_code`,
`signal`, `stdout` and `stderr` after completion. `terminate(handle)` sends
SIGTERM; use `wait` to collect the result. Children inherit the working directory
and environment, with stdin connected to `/dev/null`.

Output is captured in anonymous temporary files, so children can write while
Zox runs other code. The result contains text output with newlines preserved;
embedded NUL bytes are rejected. Copying a handle keeps the same process identity.
Dropping its last reference kills and reaps an unfinished child; program exit
also cleans up remaining children. See [the process module specification](docs/language-spec.md#process)
for details and limitations, and [the runnable example](examples/process.zo).

Dynamic modules in `lib/`:

| Module | Functions |
|---|---|
| `collections` | `range`, `zip`, `flatten`, `unique`, `chunk`, `count`, `group_by` |
| `functional` | `map`, `filter`, `reduce`, `any`, `all`, `take`, `drop`, `zip_with`, `pipe` |
| `json` | `parse`, `stringify` |
| `assert` | pure Zox assertion helpers |

## Architecture

Pipeline:

```text
source -> lexer -> parser -> AST -> evaluator -> ZoxVal
                              |   \         |
                              |    \        v
                              |     \   Environment
                              |      \      ^
                              |       +-> codegen -> C -> cc -> binary (libzoxrt.a)
                              v
                    .zoxc AST cache
```

Main areas:

All C sources and headers live in `src/`. Dynamic module sources are in
`src/lib/`; their compiled `.so` files and the pure Zox libraries stay in `lib/`.
Build commands run from the repository root, where `zox` and `zoxc` are produced.

| Area | Files |
|---|---|
| Lexer | `src/lexer.c`, `src/lexer.h` |
| Parser | `src/parser/*.c`, `src/parser/parser_internal.h`, `src/parser.h` |
| AST | `src/ast/*.c`, `src/ast.h` |
| Evaluator | `src/eval/*.c`, `src/eval/eval_internal.h`, `src/eval.h` |
| Compiler | `src/zoxc.c`, `src/codegen/*.c`, `src/codegen.h`, `src/zox_rt.c`, `src/zox_rt.h` |
| Runtime values | `src/values.c`, `src/values.h` |
| Environment | `src/env.c`, `src/env.h` |
| Builtins | `src/builtins.c`, `src/builtins.h` |
| Native modules | `src/native_modules.c`, `src/native_modules/*.c` |
| Dynamic module implementations | `src/lib/*.c` |
| Dynamic module API | `src/zox_module.h` |
| Allocation | `src/malloc_safe.c`, `src/malloc_safe.h`, `src/zox_alloc.c`, `src/zox_alloc.h` |

Runtime ownership:

- Values have value semantics, implemented as reference-counted objects copied on write.
- Frame and block environments are freed when they end; closures hold a frozen copy of the locals they use.
- `nil`, booleans, and numbers are unboxed immediates in `ZoxVal` (8-byte IEEE-754 NaN-boxing on 64-bit, 16-byte tagged struct fallback), with no heap allocation or refcount overhead.
- `evaluate()` returns values with caller ownership.
- `declare_owned()` stores newly-created values without leaking the creator ref.
- `break_env_cycles()` releases the module-scope/function cycles before shutdown.
- Fixed-size runtime structs use per-type free-list pools; variable-size
  buffers still use normal allocation.

## Docs

- [`docs/testing.md`](docs/testing.md) — Unit testing guide and framework
- [`docs/language-spec.md`](docs/language-spec.md) — Language specification
- [`docs/architecture.md`](docs/architecture.md) — Interpreter architecture
- [`COMPILER_PLAN.md`](COMPILER_PLAN.md) — `zoxc` design and roadmap

## Examples

```bash
make full
./zox examples/json_example.zo
./zox examples/log_analyzer.zo
```

## Tests

**Unit tests** (modern assertion-based):
```bash
./zox tests/run_unit_tests.zo        # all unit tests (25 tests)
./zox tests/run_libs_unit_tests.zo   # library tests (3 libs)
./zox tests/unit/recursion.zo        # single test file
```

**Compiler tests** (compiled binary vs interpreter):
```bash
make compiler-test
```

**Legacy regression tests** (output comparison):
```bash
make test    # core regression tests
make testlibs # library regression tests
```

See [`docs/testing.md`](docs/testing.md) for details.

## Performance

Correctness tests catch broken behavior; the perf test catches regressions.

```bash
make perf-update   # save current median as baseline (first time, or after an intentional speedup)
make perf          # compare current median against baseline; fails if >10% slower
```

The baseline is stored in `tests/perf_baseline.txt` (gitignored — machine-local so each
developer compares against their own hardware, not someone else's). The script runs
`tests/bench.zo` 10 times and uses the median to reduce scheduler noise.

Updating the baseline deliberately:

```bash
# after a known improvement:
make perf-update

# or directly:
bash scripts/perf_test.sh --update
```
