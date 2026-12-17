#!/usr/bin/env bash
# Compiles every example and unit test with zoxc and checks that the binary
# behaves like the interpreter: same stdout, same exit status.

set -uo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

if [ "$#" -gt 0 ]; then
  TEST_CASES=("$@")
else
  TEST_CASES=(examples/*.zo tests/unit/*.zo tests/compiler/*.zo)
fi

TMP_DIR="$(mktemp -d "${TMPDIR:-/tmp}/zoxc-test-XXXXXX")"
trap 'rm -rf "$TMP_DIR"' EXIT

pass_count=0
fail_count=0
failed=()
COMPILER_FLAGS=()
if [ "${ZOX_TEST_LTO:-0}" = 1 ]; then COMPILER_FLAGS+=(--lto); fi

fail() {
  printf 'FAIL %s (%s)\n' "$1" "$2"
  fail_count=$((fail_count + 1))
  failed+=("$1")
}

for test_file in "${TEST_CASES[@]}"; do
  name="$(echo "$test_file" | tr '/' '_')"
  expected_out="$TMP_DIR/$name.expected"
  actual_out="$TMP_DIR/$name.actual"
  compiled_bin="$TMP_DIR/$name.bin"

  ./zox "$test_file" > "$expected_out" 2> /dev/null < /dev/null
  expected_status=$?

  if ! ./zoxc "$test_file" -o "$compiled_bin" "${COMPILER_FLAGS[@]}" > "$TMP_DIR/$name.build" 2>&1; then
    fail "$test_file" "does not compile"
    sed 's/^/    /' "$TMP_DIR/$name.build" | head -20
    continue
  fi

  "$compiled_bin" > "$actual_out" 2> /dev/null < /dev/null
  actual_status=$?

  if [ "$expected_status" -ne "$actual_status" ]; then
    fail "$test_file" "exit status $actual_status, interpreter gives $expected_status"
  elif ! diff -u "$expected_out" "$actual_out" > "$TMP_DIR/$name.diff"; then
    fail "$test_file" "output differs"
    head -20 "$TMP_DIR/$name.diff" | sed 's/^/    /'
  else
    printf 'PASS %s\n' "$test_file"
    pass_count=$((pass_count + 1))
  fi
done

printf '\nCompiler tests: %d passed / %d failed\n' "$pass_count" "$fail_count"
for test_file in "${failed[@]:-}"; do
  [ -n "$test_file" ] && printf '  - %s\n' "$test_file"
done
[ "$fail_count" -eq 0 ]
