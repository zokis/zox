#!/usr/bin/env python3
"""Compare normal and LTO binaries, checking their results against the interpreter."""
import argparse
import json
import os
from pathlib import Path
import platform
import statistics
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
os.chdir(ROOT)
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--runs", type=int, default=7)
parser.add_argument("--output", type=Path, help="save machine-specific measurements as JSON")
options = parser.parse_args()
if options.runs < 3:
    parser.error("use at least 3 runs")

SOURCES = {
    "fib": "$ fib(n) { ?(n < 2) { n } : { fib(n-1) + fib(n-2) } } println(fib(33));",
    "loop": "$ f() { let s = 0; @(let i = 0; i < 10000000; i = i+1) { s = s+i } s } println(f());",
    "lists": "$ f() { let xs = {}; @(let i = 0; i < 2000000; i = i+1) { xs << i } len(xs) } println(f());",
    "dicts": '$ f() { let d = ["x" -> 0]; @(let i = 0; i < 3000000; i = i+1) { d{"x"} = d{"x"}+1 } d{"x"} } println(f());',
    "structs": "type P { x, y }; $ f() { let s = 0; @(let i = 0; i < 2000000; i = i+1) { let p = P(i, 1); s = s+p.x+p.y } s } println(f());",
    "closures": "$ make(n) { $ add(x) { n+x } add } $ f() { let add = make(3); let s = 0; @(let i = 0; i < 2000000; i = i+1) { s = s+add(i) } s } println(f());",
}


def run(*args):
    result = subprocess.run(args, capture_output=True, timeout=120)
    if result.returncode:
        raise RuntimeError(f"{args}: {result.stderr.decode(errors='replace')}")
    return result


report = {
    "platform": platform.platform(),
    "compiler": run(os.environ.get("CC", "cc"), "--version").stdout.decode().splitlines()[0],
    "optimization": "-O2, with/without -flto for both generated C and runtime",
    "runs": options.runs,
    "statistic": "median wall time including process startup; alternating order; one warmup",
    "cases": {},
}
for line in Path("/proc/cpuinfo").read_text().splitlines():
    if line.startswith("model name"):
        report["cpu"] = line.split(":", 1)[1].strip()
        break
print(report["compiler"], flush=True)
print(f"Median of {options.runs} runs, milliseconds (normal / LTO)", flush=True)
with tempfile.TemporaryDirectory(prefix="zox-lto-bench-") as directory:
    directory = Path(directory)
    for name, source in SOURCES.items():
        path = directory / f"{name}.zo"
        path.write_text(source + "\n")
        expected = run("./zox", str(path)).stdout
        commands = {}
        compile_times = {}
        for mode, flags in [("normal", []), ("lto", ["--lto"])]:
            binary = directory / f"{name}-{mode}"
            start = time.perf_counter()
            run("./zoxc", str(path), "-o", str(binary), *flags)
            compile_times[mode] = time.perf_counter() - start
            commands[mode] = binary
            assert run(str(binary)).stdout == expected, (name, mode)
        timings = {mode: [] for mode in commands}
        for iteration in range(options.runs):
            modes = ["normal", "lto"] if iteration % 2 == 0 else ["lto", "normal"]
            for mode in modes:
                start = time.perf_counter()
                result = run(str(commands[mode]))
                elapsed = time.perf_counter() - start
                assert result.stdout == expected, (name, mode)
                timings[mode].append(elapsed * 1000)
        medians = {mode: statistics.median(samples) for mode, samples in timings.items()}
        ratio = medians["normal"] / medians["lto"]
        report["cases"][name] = {
            "source": source,
            "milliseconds": timings,
            "median_ms": medians,
            "speedup": ratio,
            "compile_seconds": compile_times,
            "binary_bytes": {mode: path.stat().st_size for mode, path in commands.items()},
        }
        print(f'{name:10} {medians["normal"]:8.2f} / {medians["lto"]:8.2f}  ({ratio:.2f}x)', flush=True)

if options.output:
    options.output.parent.mkdir(parents=True, exist_ok=True)
    options.output.write_text(json.dumps(report, indent=2) + "\n")
    print(f"Measurements: {options.output}")
