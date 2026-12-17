# Zox Testing Guide

## Overview

Zox has two test suites:

1. **Legacy Regression Tests** (`tests/`) - print-based tests with expected output files
2. **Unit Tests** (`tests/unit/`) - modern assertion-based tests using `~> test` framework
3. **Compiler Equivalence Tests** (`scripts/test_compiler.sh`, `make compiler-test`) - compile every file in `examples/` and `tests/unit/` with `zoxc` and check that the binary gives the same stdout and exit status as `zox`. Pass file paths to run only those.

`make process-test` checks the POSIX process module on both runtimes. It includes
unit assertions for capture, exit status, literal arguments, polling, termination
and output beyond pipe capacity. `scripts/test_process.py` also checks worker
rendezvous (both must run concurrently), parsed/cached/compiled diagnostics,
descriptor inheritance, and killing/reaping children at scope and program exit.
These integration checks also run under `make compiler-test` and its LTO variant.

New tests should use the unit test framework. Legacy tests are maintained for backward compatibility and regression testing.

## Unit Testing Framework

The unit test framework uses the `~> test` module for structured assertions and test organization.

### Basic Structure

```zox
~> test { test, suite,
           assert_eq, assert_true, assert_false,
           test_summary };

suite("Feature name");

$ test_function_name() {
    -# test code
    assert_eq(result, expected)
}

test("description", test_function_name);

test_summary()
```

### Running Unit Tests

Run all tests in `tests/unit/`:
```bash
./zox tests/run_unit_tests.zo
```

Run a single test file:
```bash
./zox tests/unit/recursion.zo
```

Run lib unit tests:
```bash
./zox tests/run_libs_unit_tests.zo
```

### Test Organization

**Core tests** (`tests/unit/`):
- `append.zo` - List append operations
- `assert_module.zo` - Assertion functions
- `basic_types.zo` - Basic operations (lists, dicts, arithmetic)
- `benchmarks.zo` - Performance benchmarks
- `benchmarks_memory.zo` - Memory stress tests
- `cartesian.zo` - Cartesian product
- `collections_edge.zo` - Advanced collection operations
- `collections_nested_edges.zo` - Complex nested structures
- `control_flow.zo` - Conditionals, loops, break/continue/return
- `dict_helpers.zo` - Dict utility functions (has_key, get, setdefault)
- `framework_demo.zo` - Test framework demonstration
- `higher_order.zo` - Higher-order functions, closures, currying
- `recursion.zo` - Recursive and iterative functions
- `shadowing.zo` - Variable shadowing in loops
- `strings.zo` - String operations
- `while_let.zo` - Loop scoping and closures

**Library tests** (`tests/libs/unit/`):
- `json.zo` - JSON parsing and stringification
- `functional.zo` - Map, filter, reduce, etc.
- `collections.zo` - Range, zip, flatten, unique, chunk, count

### Available Assertions

```zox
assert_eq(actual, expected)      -# equality
assert_neq(a, b)                 -# inequality
assert_true(condition)           -# boolean true
assert_false(condition)          -# boolean false
assert_lt(a, b)                  -# less than
assert_gt(a, b)                  -# greater than
assert_lte(a, b)                 -# less than or equal
assert_gte(a, b)                 -# greater than or equal
assert_in(item, list)            -# membership
assert_not_in(item, list)        -# non-membership
assert_len(collection, n)        -# length
assert_contains(str, substr)     -# substring
assert_type(value, typename)     -# type check
assert_nil(value)                -# is nil
```

## Legacy Regression Tests

Legacy tests are in `tests/` and `tests/libs/`. Each test has:
- `.zo` file: source code
- `.expected` file: expected output

### Running Legacy Tests

Run all regression tests:
```bash
make test          -# core tests
make testlibs      -# library tests
```

The test runner compares actual output against `.expected` files.

## Compiler Equivalence Tests

`zoxc` compiles Zox to C and then to a native binary. The compiled program must
behave exactly like the interpreter, so its tests compare the two.

Run all compiler tests:
```bash
make compiler-test
```

This also runs `scripts/test_compiler_diagnostics.py`, which checks exact error
locations and messages when parsing, loading an AST cache and running a compiled
binary. It covers imported functions after their source is removed, imported
syntax errors, signals crossing function calls and native command-line arguments.
It also checks recovery of the REPL's source location after an imported function
raises an error.

Run the same suite with link-time optimization:
```bash
make compiler-test-lto
```

The LTO runtime is built separately as `libzoxrt_lto.a`. To compare performance
without changing the normal runtime:
```bash
make all runtime-lto
python3 scripts/bench_compiler_lto.py --runs 7 --output build/compiler-lto.json
```

The benchmark checks both binaries against the interpreter, warms them up, then
alternates their execution order and reports median wall time. Measurements are
local to the machine; they are not a pass/fail performance threshold.

Run only some files:
```bash
bash scripts/test_compiler.sh examples/match_test.zo tests/unit/lists.zo
```

The default set is every file in `examples/`, `tests/unit/` and
`tests/compiler/` (modules used only as imports live in `tests/compiler/mods/`). The last one holds programs written to stress the compiler's
optimizations (scopes kept in C locals, borrowed operands, direct calls, run-time
errors). For each file the runner:
1. Executes `./zox file.zo`
2. Compiles with `./zoxc file.zo -o tmp_bin`
3. Executes the compiled binary
4. Fails if stdout or the exit status differ

Run it from the repository root: imported `.zo` modules and `lib/*.so` are found
relative to the current directory, in compiled binaries as in the interpreter.

### CMake builds

Configure Release with both runtimes and place the executables in the repository
root, where the test scripts expect them:

```bash
make libs
cmake -S . -B build/cmake-release -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_RUNTIME_OUTPUT_DIRECTORY="$PWD" -DZOX_BUILD_LTO_RUNTIME=ON
cmake --build build/cmake-release --parallel 2
bash scripts/test_compiler.sh
bash scripts/test_compiler.sh tests/libs/unit/*.zo
python3 scripts/test_compiler_diagnostics.py
ZOX_TEST_LTO=1 bash scripts/test_compiler.sh
ZOX_TEST_LTO=1 bash scripts/test_compiler.sh tests/libs/unit/*.zo
ZOX_TEST_LTO=1 python3 scripts/test_compiler_diagnostics.py
```

Run these scripts directly to exercise the binaries built by CMake. Set
`ZOX_BUILD_LTO_RUNTIME=OFF` to build only the normal runtime.

## Writing Unit Tests

### Example: List operations

```zox
~> test { test, suite,
           assert_eq, assert_len,
           test_summary };

suite("List operations");

$ list_append() {
    let xs = {1, 2};
    xs << 3;
    assert_len(xs, 3);
    assert_eq(xs[2], 3)
}

$ list_concat() {
    let result = {1, 2} + {3, 4};
    assert_eq(result, {1, 2, 3, 4})
}

test("append", list_append);
test("concat", list_concat);

test_summary()
```

### Example: With imported modules

```zox
~> test { test, suite,
           assert_eq, assert_type,
           test_summary };

~> "./lib/json.so" { parse, stringify };

suite("JSON");

$ json_parse() {
    let arr = parse("[1, 2, 3]");
    assert_type(arr, "list");
    assert_eq(arr[0], 1)
}

test("parse", json_parse);

test_summary()
```

### Best Practices

1. **One assertion per test concern**: Each test should verify one logical aspect
2. **Descriptive test names**: Use snake_case that explains what's being tested
3. **Setup in function body**: Keep setup close to assertions for clarity
4. **No comments**: Well-named functions and assertions are self-documenting
5. **Group with suites**: Use `suite()` to organize related tests
6. **Test edge cases**: Empty collections, nil, out-of-range, etc.

## Build and Test Workflow

```bash
# Build everything
make full

# Run all unit tests
./zox tests/run_unit_tests.zo
./zox tests/run_libs_unit_tests.zo

# Run regression tests
make test
make testlibs

# Check performance baseline
make perf
```

## Test Coverage

- **Core**: 25 unit test files covering language features
- **Libraries**: 3 unit test files for json, functional, collections
- **Legacy**: 32 regression tests in `tests/`
- **Legacy libs**: 3 regression tests in `tests/libs/`

## Benchmarks

Performance benchmarks are in `tests/unit/benchmarks.zo` and `tests/unit/benchmarks_memory.zo`:

- Fibonacci (recursive)
- Bubble sort (200 items)
- Frequency count (300 items)
- Map/filter/reduce (400 items)
- String concatenation (1000 iterations)
- Cartesian product (30×30 items)
- Mutual recursion (200 calls)
- Large dataset stress test (5000+ items)

Run benchmarks:
```bash
./zox tests/unit/benchmarks.zo
./zox tests/unit/benchmarks_memory.zo
```

## Memory Testing

AddressSanitizer is available for memory safety testing:

```bash
make dev              # build with ASan
./zox file.zo         # ASan reports leaks on exit
```

All tests pass with zero memory leaks.
