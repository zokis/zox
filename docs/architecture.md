# Zox Architecture

Zox is a tree-walking interpreter written in C.

```text
source -> lexer -> parser -> AST -> evaluator -> ZoxVal
                              |
                              v
                         Environment
```

## Build Units

| Area | Files |
|---|---|
| Entry point | `src/main.c` |
| Lexer | `src/lexer.c`, `src/lexer.h` |
| Parser | `src/parser/parser_core.c`, `src/parser/parser_exprs.c`, `src/parser/parser_stmts.c`, `src/parser/parser_internal.h`, `src/parser.h` |
| AST | `src/ast/ast_nodes.c`, `src/ast/ast_free.c`, `src/ast/ast_serial.c`, `src/ast.h` |
| Evaluator | `src/eval/eval_core.c`, `src/eval/eval_ops.c`, `src/eval/eval_control.c`, `src/eval/eval_collections.c`, `src/eval/eval_funcs.c`, `src/eval/eval_import.c`, `src/eval/eval_internal.h`, `src/eval.h` |
| Runtime values | `src/values.c`, `src/values.h` |
| Environment | `src/env.c`, `src/env.h` |
| Builtins | `src/builtins.c`, `src/builtins.h` |
| Native modules | `src/native_modules.c`, `src/native_modules/*.c`, `src/native_modules.h` |
| Dynamic module implementations | `src/lib/*.c` (built into `lib/*.so`) |
| Dynamic module API | `src/zox_module.h` |
| Utilities | `src/global.c`, `src/global.h`, `src/hash.c`, `src/hash.h`, `src/malloc_safe.c`, `src/malloc_safe.h`, `src/zox_alloc.c`, `src/zox_alloc.h`, `src/debug.c` |

## Runtime Pipeline

File execution:

1. `main()` creates global `Environment`.
2. `register_builtins()` installs always-available functions.
3. Source file mtime selects `.zoxc` cache or parse path.
4. `tokenize()` produces `Token[]`.
5. `create_parser()` stores token stream.
6. `produce_ast()` creates `Program`.
7. `eval_program()` evaluates statements.
8. `break_env_cycles()` releases captured-env cycles.
9. `free_environment()` releases global scope.

REPL:

1. Read line.
2. Tokenize, parse, evaluate.
3. Print non-`nil` result.
4. `longjmp` returns to prompt after runtime errors.

## Lexer

The lexer converts source text into `Token[]`.

It recognizes:

- numbers
- single-quoted and double-quoted strings
- identifiers, including UTF-8 identifier chars
- keywords and symbolic forms: `let`, `$`, `?`, `:?`, `@`, `#`, `~>`,
  `type`, `~!!`, `__>`, `_>>`, `_>>@`, `_>>!`, `??`, `!?`, `=>`, `|{`, `}|`
- comments starting with `-#`
- operators, delimiters, import aliases

Each token carries value, type, line, and column.

## Parser

The parser is recursive descent.

Core entry points:

- `create_parser()`
- `produce_ast()`
- `parse_stmt()`
- `parse_expr()`

Precedence chain:

```text
assignment -> logical_or -> logical_and -> equality -> comparison
-> additive -> bitwise -> multiplicative -> unary -> primary
```

Statement parsing handles imports, `let`, `~!!`, `__>`, `_>>`, and expression
statements with optional semicolons.

## AST

AST nodes share `Stmt` / `Expr` headers and use `NodeType` tags.

Important node families:

- literals: nil, boolean, number, string, list, dict
- identifiers and assignment
- binary and unary expressions
- control flow: if, while, for, break, continue, return
- functions and calls
- imports
- list/dict indexing and assignment

`src/ast/ast_serial.c` writes and reads `.zoxc` cache files. Cache invalidates when
stored source mtime differs from current source mtime.

## Evaluator

`evaluate(Stmt *node, Environment *env)` dispatches by `NodeType`.

Evaluation rules:

- values return with caller ownership
- binary expressions evaluate both sides, compute result, release operands
- function calls create a child env of the function's env: the module scope
  for module-level functions, a frozen capture snapshot for local ones
- writes (`a[i] = v`, `a{k} = v`, `a.f = v`, `a << v`) resolve the target as a
  place and make each container on the path uniquely owned before writing
- builtins call C function pointers directly
- pure Zox functions evaluate body statements in function env

Control flow uses global signal state:

```c
typedef enum { CF_NONE = 0, CF_BREAK, CF_CONTINUE, CF_RETURN } ControlFlowKind;

ControlFlowKind cf_signal;
ZoxVal cf_return_val;
```

Loops consume `CF_BREAK` and `CF_CONTINUE`. Function calls consume `CF_RETURN`.
Nested callers propagate unhandled signals.

## Runtime Values

Values are passed by value as `ZoxVal`:

- On 64-bit platforms (`ZOX_NAN_BOXING=1`), `ZoxVal` is an 8-byte IEEE-754
  NaN-boxed `uint64_t`.
- On other platforms (`ZOX_NAN_BOXING=0`), `ZoxVal` falls back to a portable
  16-byte tagged struct.

`nil`, booleans, and IEEE-754 numbers are stored directly as unboxed immediates
with no heap allocation and no reference-counting traffic.

Heap-allocated objects share `ZoxObj` as their common header:

```c
typedef struct {
  ValueType type;
  int ref_count;
} ZoxObj;
```

Concrete heap object types:

- `StringVal`
- `ListVal`
- `DictVal`
- `TypeVal`
- `StructVal`
- `FunctionVal`
- `ModuleVal`
- `ProcessVal`
- `FileHandle`

Static objects (such as compiled string literals) use `ref_count = -1`
(`STATIC_REF`); `retain()` and `release()` skip them.

Runtime allocation (`src/zox_alloc.c`):

- pooled fixed-size structs: `StringVal`, `ListVal`, `DictVal`, `TypeVal`, `StructVal`, `FunctionVal`, `Environment`
- not pooled: string contents, list item arrays, dict bucket arrays, AST arrays, token arrays
- per-type free lists with a cap of 128 objects; excess freed immediately
- `--alloc-stats` prints per-kind counters (alloc, reuse, heap, freed, pooled, depth) to stderr

## Environment

`Environment` stores scoped variables with open addressing.

```c
struct Environment {
  Environment *parent;
  HashEntry *entries;
  size_t capacity;
  size_t size;
  const char *scope_name;
  int ref_count;
  void *owned_program;
  void **so_handles;
  size_t so_handle_count;
};
```

Responsibilities:

- variable declaration and assignment
- parent-scope resolution
- environment reference counting
- imported module AST ownership
- dynamic module handle ownership
- closure capture snapshots (`capture_environment`)
- toplevel-scope cycle breaking at shutdown


## Ownership Contract

Zox values have value semantics. The runtime implements that with shared,
reference-counted objects that are copied on write: a "copy" is a retained
pointer, and the real (one level deep) copy happens only when an owner writes
to an object that someone else also holds (`slot_make_unique`). Because a
shared object is never written, values can never form cycles.

| Operation | Ownership |
|---|---|
| `evaluate()` | returns caller-owned value |
| `declare_var()` | retains stored value |
| `declare_owned()` | declares then releases creator ref |
| `assign_var()` | releases old value, retains new value |
| `list_append_val()` | retains appended item |
| `dict_set_val()` | retains stored value |
| `MK_FUNCTION(..., env, ...)` | keeps `capture_environment(env)` |
| `free_runtime_val(FUNCTION_T)` | releases that env |
| `resolve_mut(expr, env)` | borrowed, uniquely-owned container at a place |
| `slot_make_unique(slot)` | replaces a shared container by its own copy |

Scopes and closures:

- an env is either toplevel (`is_toplevel`: the global scope and each module
  scope), a frame/block env, or a frozen capture
- frame and block envs are released when their frame or block ends; nothing
  outlives them, because functions do not point at them
- `capture_environment()` returns the toplevel env itself for module-level
  functions; otherwise it copies every visible local into a new frozen env
  whose parent is the toplevel env
- a write to a captured name is redirected to the calling frame
  (`assign_var`, `lookup_slot_mut`), so captures are immutable
- a capture refers to its own function through `weak_self` (not retained), so
  local functions can recurse without owning themselves
- known limitation: a capture is a snapshot taken when the function is defined,
  so a local function cannot see a sibling defined after it (no mutual
  recursion between local functions). A forward declaration (`$ a, b;`) with
  late-bound weak references to the group would lift this; not implemented

Cycle handling:

- the only remaining cycles are toplevel env <-> the functions it declares
- `break_env_cycles()` clears those env refs before final shutdown

## Imports

Import resolution lives in `src/eval/eval_import.c`.

Resolution order:

1. native module name
2. direct `.zo`, `.so`, `.dll` path
3. search paths: `.`, `./lib`, `./packages`, `/usr/local/lib/zox/packages`

Import kinds:

| Kind | Behavior |
|---|---|
| native | call registered `init_*_module()` into temporary module env |
| `.zo` | tokenize, parse, evaluate module source, keep AST in `owned_program` |
| `.so` / `.dll` | load dynamic module, call `zox_init_module`, keep handle in parent env |

Dynamic modules use `src/zox_module.h` and must export:

```c
void zox_init_module(Environment *env);
```

## Builtins and Modules

Implementation files and headers are grouped under `src/`. Sources for dynamic
modules live in `src/lib/`, while loadable `.so` files and Zox modules live in
the repository's `lib/` directory.

Builtins are registered in `register_builtins()` with `declare_owned()`.

Native modules:

- `math`
- `file`
- `string`
- `os`
- `process`

The process module uses `posix_spawnp` and `waitpid`, with independent anonymous
temporary files for stdout and stderr. Children can write while the parent runs
without threads or an event loop. Internal capture descriptors use close-on-exec;
the child gets duplicates as stdout/stderr and `/dev/null` as stdin. Output is
read with `pread`, so reading does not move offsets shared with descendants.

`ProcessVal` is a reference-counted opaque identity with a native destructor.
The last reference kills and reaps an unfinished child and frees capture files
and its cached result. A native registry provides fallback cleanup through
`atexit` when runtime errors or `os.exit` bypass scope cleanup. Process handles
are shared resources; result dictionaries retain ordinary copy-on-write behavior.

Dynamic modules in `lib/`:

- `collections`
- `functional`
- `json`

Pure Zox module:

- `lib/assert.zo`

## Errors

Errors use `setjmp` / `longjmp` through `ExecutionContext`.

File mode aborts current execution. REPL mode prints the error and returns to
the prompt.

`error_cursor` is updated by the parser as tokens are consumed so runtime
errors can report useful source positions.

## Cache

File execution uses `.zoxc` binary AST cache:

- cache path appends/replaces `.zo` with `.zoxc`
- cache stores magic, version, source mtime, serialized AST
- source mtime mismatch invalidates cache
