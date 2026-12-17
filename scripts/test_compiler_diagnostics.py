#!/usr/bin/env python3
"""Regression checks for source locations, AST caches and cross-call signals."""
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
os.chdir(ROOT)
LTO = ["--lto"] if os.environ.get("ZOX_TEST_LTO") == "1" else []


def run(*args, input=None):
    return subprocess.run(args, input=input, capture_output=True, text=True, timeout=30)


def location(stderr):
    match = re.search(r"Error at (.*):(\d+):(\d+)\n", stderr)
    assert match, f"missing source location: {stderr!r}"
    return Path(match[1]).resolve(), int(match[2]), int(match[3])


with tempfile.TemporaryDirectory(prefix="zox-diagnostics-") as directory:
    directory = Path(directory)
    binary = directory / "program"
    cases = [
        ("division", "$ divide(x) {\n    _>> x / 0\n}\nprintln(divide(4));\n", 2, 11),
        ("operand", "println(1 +\n    missing);\n", 2, 5),
        ("call", "let x = 1;\nx();\n", 2, 1),
        ("arity", "$ f(x) { x }\nf();\n", 2, 1),
        ("condition", "?(42) { println(1) };\n", 1, 1),
        ("condition_string", '?("no") { 1 };\n', 1, 1),
        ("index", "let xs = {1};\nprintln(xs[8]);\n", 2, 9),
        ("assignment", "let xs = {1};\nxs[8] = 2;\n", 2, 1),
        ("redeclare", "$ f() {\n    let x = 1;\n    let x = 2;\n}\nf();\n", 3, 5),
        ("builtin", "println(len(42));\n", 1, 9),
        ("caller", "$ f() { _>> 2 }\nprintln(f() / 0);\n", 2, 13),
        ("forward_before_def", '$ early() {\n    _>> later(println("side"))\n}\nearly();\n$ later(x) { _>> x }\n', 2, 9),
    ]
    for name, source, line, column in cases:
        path = directory / f"{name}.zo"
        path.write_text(source)
        if name == "division":
            # Version 1 cannot store positions; it must be discarded and rebuilt.
            path.with_suffix(".zoxc").write_bytes(b"ZOXC\x01")
        # First run parses; the second must preserve positions from the cache.
        interpreted = [run("./zox", str(path)) for _ in range(2)]
        built = run("./zoxc", str(path), "-o", str(binary), *LTO)
        assert built.returncode == 0, built.stderr
        compiled = run(str(binary))
        for result in [*interpreted, compiled]:
            assert result.returncode == 1, (name, result)
            assert location(result.stderr) == (path, line, column), (name, result.stderr)
        assert compiled.stderr == interpreted[0].stderr == interpreted[1].stderr, name
        assert compiled.stdout == interpreted[0].stdout == interpreted[1].stdout, name
        print(f"PASS diagnostics/{name} (parsed, cached, compiled)")

    alias = os.path.relpath(path, ROOT)
    cached = run("./zox", alias)
    assert f"Error at {alias}:" in cached.stderr, cached.stderr
    print("PASS diagnostics/cached source path spelling")

    module = directory / "helper.zo"
    module.write_text("let present = 1;\n")
    path = directory / "missing_import.zo"
    path.write_text(f'~> "{module}" {{ absent }};\n')
    interpreted = run("./zox", str(path))
    built = run("./zoxc", str(path), "-o", str(binary), *LTO)
    assert built.returncode == 0, built.stderr
    compiled = run(str(binary))
    assert compiled.returncode == interpreted.returncode == 1
    assert location(compiled.stderr) == (path, 1, 1), compiled.stderr
    assert compiled.stderr == interpreted.stderr
    print("PASS diagnostics/missing import name")

    module.write_text("$ fail() {\n    _>> 1 / 0\n}\n")
    path = directory / "importer.zo"
    path.write_text(f'~> "{module}" {{ fail }};\nfail();\n')
    interpreted = run("./zox", str(path))
    built = run("./zoxc", str(path), "-o", str(binary), *LTO)
    assert built.returncode == 0, built.stderr
    module.unlink()  # Compiled diagnostics must work without the source module.
    compiled = run(str(binary))
    assert compiled.returncode == interpreted.returncode == 1
    assert location(compiled.stderr) == location(interpreted.stderr) == (module, 2, 11)
    assert compiled.stderr == interpreted.stderr
    print("PASS diagnostics/imported function (source removed)")

    # Syntax errors in imported files must name the module, rather than its importer.
    module.write_text("$ broken( {\n")
    path.write_text(f'~> "{module}" {{ broken }};\n')
    for command in [("./zox", str(path)), ("./zoxc", str(path), "-o", str(binary), *LTO)]:
        result = run(*command)
        assert result.returncode == 1
        assert f"Parser Error at {module}:1:" in result.stderr, result.stderr
    print("PASS diagnostics/imported syntax error")

    module.write_text("$ fail() {\n    _>> 1 / 0\n}\n")
    repl = run("./zox", input=f'~> "{module}" {{ fail }};\nfail();\nmissing;\nexit\n')
    assert repl.returncode == 0, repl.stderr
    assert f"Error at {module}:2:11" in repl.stderr, repl.stderr
    assert "Error at <stdin>:1:1" in repl.stderr, repl.stderr
    print("PASS diagnostics/REPL recovers source after an imported error")

    # Known output prevents a shared interpreter/compiler bug from passing.
    source = "tests/compiler/control_calls.zo"
    expected = ("after direct break\nafter direct continue\nafter indirect break\n"
                "after closure continue\nafter argument signals\n7\n43\n")
    built = run("./zoxc", source, "-o", str(binary), *LTO)
    assert built.returncode == 0, built.stderr
    for command in [("./zox", source), (str(binary),)]:
        result = run(*command)
        assert result.returncode == 0 and result.stdout == expected, result
    print("PASS control/cross-call signals")

    # The executable name in os.args() intentionally follows native argv.
    path.write_text("~> os { args };\nlet argv = args();\nprintln(argv[1]);\nprintln(argv[2]);\n")
    built = run("./zoxc", str(path), "-o", str(binary), *LTO)
    assert built.returncode == 0, built.stderr
    result = run(str(binary), "one", "two words")
    assert result.returncode == 0 and result.stdout == "one\ntwo words\n", result
    print("PASS control/native arguments")

print("Compiler diagnostics: 19 checks passed")
