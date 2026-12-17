# Zox Language Spec

Zox is interpreted, dynamically typed, and expression-based. Blocks return the
last evaluated value unless `_>>` returns earlier.

## Types

| Type | Literal |
|---|---|
| `nil` | `nil` |
| `boolean` | `true`, `false` |
| `number` | `42`, `3.14`, `-7` |
| `string` | `"hello"`, `'world'` |
| `list` | `{1, "two", true}` |
| `dict` | `["x" -> 1; "y" -> 2]` |
| `function` | `$ f(x) { x * 2 }` |
| `process` | returned by `process.spawn(argv)` |

Global constants: `nil`, `true`, `false`, `PI`.

## Comments

Only line comments exist.

```zox
let x = 5; -# line comment
-# full-line comment
```

## Variables

```zox
let x = 10;
x = 20;
```

Collection assignment:

```zox
let xs = {1, 2, 3};
xs[0] = 99;

let d = ["k" -> "v"];
d{"k"} = "next";
```

## Operators

Arithmetic:

| Operator | Meaning |
|---|---|
| `+` | add |
| `-` | subtract |
| `*` | multiply |
| `/` | divide |
| `%` | modulo |
| `**` | power |

Comparison and logic:

| Operator | Meaning |
|---|---|
| `==`, `!=` | equality |
| `<`, `<=`, `>`, `>=` | comparison |
| `&&` | logical AND |
| `\|\|` | logical OR |

Bitwise:

| Operator | Meaning |
|---|---|
| `&` | AND |
| `\|` | OR |
| `^` | XOR |
| `<<` | shift left / list append |
| `>>` | shift right |

Strings:

| Operator | Meaning |
|---|---|
| `string + string` | concat |
| `string - string` | remove occurrences |
| `string * number` | repeat |
| `==`, `!=` | compare |

Lists:

| Operator | Meaning |
|---|---|
| `list + list` | concat |
| `list - list` | difference |
| `list * list` | Cartesian product |
| `list * number` | repeat |
| `list & list` | intersection |
| `list \| list` | union |
| `list ^ list` | symmetric difference |
| `list << value` | append; in place when `list` is a variable or a path into one |

Element-wise list operators: `&+`, `&-`, `&*`, `&/`, `&%`.

Dicts:

| Operator | Meaning |
|---|---|
| `dict + dict` | merge, right side overwrites |

Precedence, low to high:

1. assignment `=`
2. logical OR `||`
3. logical AND `&&`
4. bitwise `|`, `^`, `&`, `<<`, `>>`
5. equality `==`, `!=`
6. comparison `<`, `<=`, `>`, `>=`
7. additive `+`, `-`
8. multiplicative `*`, `/`, `%`
9. unary `-`, `+`
10. primary literals, calls, indexing

## Control Flow

Conditional:

```zox
?(x > 10) {
    "large"
} :? (x > 0) {
    "positive"
} : {
    "zero"
}
```

While:

```zox
let i = 0;
#(i < 5) {
    println(i);
    i = i + 1
}
```

For:

```zox
@(let i = 0; i < 5; i = i + 1) {
    println(i)
}
```

Break, continue, return:

```zox
~!!  -# break
__>  -# continue
_>>  -# return nil
_>> x -# return x
```

## Functions

```zox
$ add(a, b) {
    a + b
}

println(add(2, 3)) -# 5
```

Functions are first-class. A function defined inside another function or block
captures the local variables it can see **by copy**, at the moment it is defined.

```zox
$ make_adder(n) {
    $ adder(x) { x + n }
}

let add5 = make_adder(5);
println(add5(10)) -# 15
```

Rules:

- Later changes to the outer variable are not seen by the function, and
  assignments the function makes to a captured variable last only for that call.
- Variables of the module (top level of a file) are not captured: functions read
  and write them directly, so shared mutable state lives at module level.
- A local function can call itself, and can call local functions defined
  **before** it. It cannot call a local function defined after it (see
  "Known limitation" below).

```zox
$ counter_demo() {
    let c = 0;
    $ inc() { c = c + 1; c }
    inc();
    println(inc()); -# 1 (each call starts from the captured 0)
    println(c)      -# 0
}
```

### Known limitation: mutual recursion between local functions

A function captures the locals visible when it is defined, so it cannot see a
sibling defined later. Two local functions that call each other therefore fail:

```zox
$ check(n) {
    $ is_even(x) { ?(x == 0) { _>> true }; is_odd(x - 1) }
    $ is_odd(x)  { ?(x == 0) { _>> false }; is_even(x - 1) }
    is_even(n)
}
check(4)
-# Error: Value not found for variable is_odd
```

Module-level functions are not affected, because they read the module scope
directly:

```zox
$ is_even(x) { ?(x == 0) { _>> true }; is_odd(x - 1) }
$ is_odd(x)  { ?(x == 0) { _>> false }; is_even(x - 1) }
println(is_even(4)) -# true
```

Workarounds, in order of preference:

1. Move the functions to module level when they do not use the enclosing
   function's locals.
2. Pass the other function as an argument:

```zox
$ is_even(x, odd) { ?(x == 0) { _>> true }; odd(x - 1, is_even) }
$ is_odd(x, even) { ?(x == 0) { _>> false }; even(x - 1, is_odd) }
println(is_even(4, is_odd)) -# true
```

## Value Semantics

Collections behave as independent copies. Assigning a list, dict or struct to
another variable, storing it in a collection, or passing it to a function never
creates an alias.

```zox
let a = {1, 2};
let b = a;
b[0] = 99;
println(a) -# {1, 2}
println(b) -# {99, 2}

$ set_first(l) { l[0] = 7; l }
let c = set_first(a);
println(a) -# {1, 2}
println(c) -# {7, 2}
```

A write changes only the variable at the root of the path:

```zox
let m = {{1, 2}, {3, 4}};
m[1][0] = 30;     -# index, key and field paths can be combined
m[0] << 5;
println(m)        -# {{1, 2, 5}, {30, 4}}
```

To get a changed collection out of a function, return it and assign the
result (`xs = with_item(xs, 4)`). The only builtin that writes into its
argument is `setdefault(dict, key, value)`.

A value can never contain itself: `a[0] = a` stores a copy of `a`.

Process handles have resource identity: assignment, arguments and `copy(handle)`
retain the same child process. They compare by identity and print as `<process>`.
The dictionaries returned by `process.poll` and `process.wait` follow ordinary
collection value semantics.

## Custom Types

Custom types are lightweight, struct-like values with named fields.

Declaration:

```zox
type Point { x, y };
```

Instantiation uses a constructor-like call:

```zox
let p = Point(3, 4);
```

Field access and assignment use dot notation:

```zox
println(p.x);
p.y = 99;
```

Fields can also be accessed by index:

```zox
println(p[0]); -# first field
p[1] = 123;
```

Introspection:

- `typeof(value)` returns a tag like `type<Point>`
- `len(value)` returns the field count

Types can be nested:

```zox
type Address { city, zip };
type Person { name, address };
let p = Person("Alice", Address("NYC", "10001"));
println(p.address.city)
```

## Scoped Blocks

Scoped blocks use the `|{ ... }|` form.

They run their body in a new scope and are expressions: `_>>` inside the block
ends the block (not the enclosing function) and its value becomes the value of
the block. Variables declared inside are released when the block ends.

```zox
let x = |{
    let nested = { {1}, {2} };
    _>> nested
}|;
println(x[0][0])
```

Because `|{ ... }|` is an expression and catches `_>>` (including early returns
from `!?`), it is useful for:

- **Local try-blocks with `!?`**: chain fallible calls and handle `err` locally
  without returning from the enclosing function.
- **Multi-statement `??` arms**: run setup statements and local bindings inside
  a single match arm.
- **Exiting nested loops with a value**: `_>> value` leaves all loops inside
  the block at once.
- **Scoped initialization**: compute a value from temporary data that is
  released as soon as the block finishes.

See [examples/scoped_blocks.zo](../examples/scoped_blocks.zo) for complete examples.

## Result Values

Functions can return a Result-like dictionary using:

- `_>>@ expr` return an ok result
- `_>>! expr` return an err result

Propagation/unwrapping uses `!?`:

```zox
$ divide(a, b) {
    ?(b == 0) { _>>! "division by zero" } : { _>>@ a / b }
}

$ calculate(a, b, c) {
    let d = divide(a, b)!?; -# unwrap ok or early-return err
    _>>@ d + c
}
```

Common helpers include: `ok`, `err`, `is_ok`, `is_err`, `get_ok`, `get_err`.

## Pattern Matching

Pattern matching uses `?? (value) { ... }` with `=>` arms and `_` as a wildcard.

```zox
let x = 2;
let res = ?? (x) {
    1 => "one",
    2 => "two",
    _ => "unknown"
};
println(res)
```

Arms can also be boolean guards:

```zox
let age = 20;
let group = ?? (age) {
    age >= 65 => "senior",
    age >= 18 => "adult",
    _ => "minor"
};
println(group)
```

## Collections

Lists:

```zox
let xs = {10, 20, 30, 40};
println(xs[0]);    -# 10
println(xs[-1]);   -# 40
println(xs[1:3]);  -# {20, 30}
println(xs[:2]);   -# {10, 20}
println(xs[2:]);   -# {30, 40}
```

Dicts:

```zox
let d = ["x" -> 100; "y" -> 200];
println(d{"x"}); -# 100
d{"z"} = 300;
```

## Imports

```zox
~> math {abs, sqrt as root};
~> file {open, fRead, fClose};
~> "./lib/json.so" {parse, stringify};
```

Lookup order:

1. native modules
2. direct `.zo`, `.so`, `.dll` path
3. `./`, `./lib`, `./packages`, `/usr/local/lib/zox/packages`

Dot names map to paths: `foo.bar` searches as `foo/bar`.

## Builtins

| Function | Summary |
|---|---|
| `print(value)` | print without newline |
| `println(value)` | print with newline |
| `len(value)` | string/list/dict length |
| `keys(dict)` | dict keys |
| `values(dict)` | dict values |
| `sum(list)` | numeric list sum |
| `find(target, value)` | string/list index or dict key presence |
| `copy(value)` | deep-copy lists/dicts |
| `typeof(value)` | runtime type name |
| `random()` | float in `[0, 1)` |
| `random_int(min, max)` | integer in `[min, max]` |

## Native Modules

`math`:

`abs`, `sqrt`, `sin`, `cos`, `tan`, `log`, `pow`, `floor`, `ceil`, `round`,
`min`, `max`, `lmin`, `lmax`, `average`, `median`.

`file`:

`open`, `fRead`, `fReadLine`, `fWrite`, `fSeek`, `fClose`, `fExists`,
`fDelete`, `fCopy`, `fMove`.

`string`:

`upper`, `lower`, `trim`, `startsWith`, `endsWith`, `replace`, `split`,
`join`, `toNumber`, `toString`.

`os`:

`exit`, `env`, `args`, `exec`.

### Process

The `process` module starts independent OS processes on POSIX platforms. It is
available in the interpreter and in binaries generated by `zoxc`. Windows calls
report an unsupported-platform error.

```zox
~> process {spawn, poll, wait, terminate};

let first = spawn({"printf", "%s\n", "first job"});
let second = spawn({"printf", "%s\n", "second job"});
let a = wait(first);
let b = wait(second);
print(a{"stdout"});
print(b{"stdout"});
```

| Function | Behavior |
|---|---|
| `spawn(argv)` | Starts a child and immediately returns an opaque `process` handle. `argv` must be a non-empty list of strings with a non-empty executable name. |
| `poll(handle)` | Checks without waiting for the child to exit. Returns `nil` while running, or the completed result dictionary. Reading completed output can still perform file I/O. |
| `wait(handle)` | Blocks until the child exits, then returns its result dictionary. Other children keep running. |
| `terminate(handle)` | Sends SIGTERM to a running child. Returns `true` when sent, `false` if it has already exited. Does not wait for completion. |

The completed result has these keys:

| Key | Value |
|---|---|
| `pid` | Child process ID, as a number. |
| `exit_code` | Numeric exit status on normal exit, otherwise `nil`. |
| `signal` | Numeric terminating signal on signal termination, otherwise `nil`. |
| `stdout` | Captured standard output, preserving trailing newlines. |
| `stderr` | Captured standard error, preserving trailing newlines. |

Repeated `poll` and `wait` calls return the cached result with ordinary value
semantics: changing a returned dictionary does not change subsequent results.
An executable that exits unsuccessfully still returns a result; invalid arguments,
spawn failures and capture failures raise runtime errors with source positions.

Arguments are passed directly to `posix_spawnp`, with no implicit shell parsing,
quoting, globbing or interpolation. Executables without a slash are searched on
`PATH`. Invoke `sh -c` explicitly when shell syntax is needed. The child inherits
the working directory and environment. Its stdin is `/dev/null` (immediate EOF).

Stdout and stderr go to separate anonymous temporary files. This avoids bounded
pipe deadlocks while the parent is busy or waiting for a different child, without
threads or an event loop. Captured output occupies temporary storage until
collected; the completed strings are loaded into memory. There is currently no
output-size limit, streaming API or stdin writer. Output must be text without
embedded NUL bytes; binary output raises an error instead of being truncated.

Keep a handle alive for as long as its child is needed. Releasing its last
reference sends SIGKILL to an unfinished child, waits to reap it, and closes the
capture files. Program shutdown, `os.exit` and fatal runtime errors also clean up
remaining children. A child that has exited is reaped when polled, waited on or
released. Abruptly killing the Zox process with SIGKILL cannot run this cleanup.

`terminate` is a cooperative request: a child may handle or ignore SIGTERM.
Termination and cleanup apply to the direct child only, without managing its
descendants or process group. Results snapshot the direct child's output when
collected; descendants that continue writing after that point are not collected.
There are no shared Zox variables or function closures between processes.

## Library Modules

Dynamic C modules in `lib/`:

| Module | Functions |
|---|---|
| `collections` | `range`, `zip`, `flatten`, `unique`, `chunk`, `count`, `group_by` |
| `functional` | `map`, `filter`, `reduce`, `any`, `all`, `take`, `drop`, `zip_with`, `pipe` |
| `json` | `parse`, `stringify` |

Pure Zox module:

| Module | Functions |
|---|---|
| `assert` | `assert_true`, `assert_false`, `assert_eq`, `assert_neq`, `assert_lt`, `assert_gt`, `assert_lte`, `assert_gte`, `assert_in`, `assert_not_in`, `assert_len`, `assert_contains`, `assert_summary`, `assert_type` |

## Coercion

- Booleans can participate in numeric contexts: `true -> 1`, `false -> 0`.
- Strings and numbers do not coerce automatically.

## Examples

```zox
$ factorial(n) {
    ?(n <= 1) {
        _>> 1
    }
    n * factorial(n - 1)
}

println(factorial(10)) -# 3628800
```

```zox
~> math {sqrt, abs};

let data = ["val" -> -9; "label" -> "root"];
let v = abs(data{"val"});
println(data{"label"} + ": " + sqrt(v)); -# root: 3
```
