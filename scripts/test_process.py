#!/usr/bin/env python3
"""Process isolation, failure and lifecycle checks on interpreted and native Zox."""
import json
import os
from pathlib import Path
import resource
import select
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
os.chdir(ROOT)
INTERPRETER = os.environ.get("ZOX_TEST_INTERPRETER", str(ROOT / "zox"))
LTO = ["--lto"] if os.environ.get("ZOX_TEST_LTO") == "1" else []


def limit_descriptors():
    resource.setrlimit(resource.RLIMIT_NOFILE, (64, 64))


def run(*args, input=None, limited=False):
    return subprocess.run(args, input=input, capture_output=True, text=True, timeout=15,
                          preexec_fn=limit_descriptors if limited else None)


def gone(pid):
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return True
    return False


with tempfile.TemporaryDirectory(prefix="zox-process-") as temporary:
    directory = Path(temporary)
    worker = directory / "worker.py"
    worker.write_text('''import os
from pathlib import Path
import sys
import time

mode = sys.argv[1]
if mode == "rendezvous":
    Path(sys.argv[2]).write_text("ready")
    deadline = time.monotonic() + 5
    while not Path(sys.argv[3]).exists():
        if time.monotonic() > deadline:
            sys.exit(3)
        time.sleep(0.01)
    print("joined")
elif mode == "record":
    Path(sys.argv[2]).write_text(str(os.getpid()))
    time.sleep(30)
elif mode == "ready":
    deadline = time.monotonic() + 5
    while not Path(sys.argv[2]).exists():
        if time.monotonic() > deadline:
            sys.exit(3)
        time.sleep(0.01)
elif mode == "context":
    print(os.getcwd())
    print(os.environ["ZOX_PROCESS_TEST_VALUE"])
    print("clean" if not any(Path("/proc/self/fd", fd).exists()
          for fd in os.listdir("/proc/self/fd") if int(fd) > 2) else "leaked")
elif mode == "nul":
    sys.stdout.buffer.write(b"before\\0after")
''')

    def spawn(mode, *args):
        argv = [sys.executable, str(worker), mode, *map(str, args)]
        return "spawn({" + ", ".join(json.dumps(arg) for arg in argv) + "})"

    def commands(name, body):
        path = directory / f"{name}.zo"
        path.write_text("~> process {spawn, poll, wait, terminate};\n" + body)
        binary = directory / name
        built = run("./zoxc", str(path), "-o", str(binary), *LTO)
        assert built.returncode == 0, built.stderr
        # The second interpreted execution also exercises the AST cache.
        return [(INTERPRETER, str(path)), (INTERPRETER, str(path)), (str(binary),)]

    a, b = directory / "a.ready", directory / "b.ready"
    body = (f"let a = {spawn('rendezvous', a, b)};\n"
            f"let b = {spawn('rendezvous', b, a)};\n"
            'let ra = wait(a); let rb = wait(b);\n'
            'print(ra{"stdout"}); print(rb{"stdout"});\n'
            'println(ra{"exit_code"}); println(rb{"exit_code"});\n')
    for command in commands("parallel", body):
        a.unlink(missing_ok=True)
        b.unlink(missing_ok=True)
        result = run(*command)
        assert result.returncode == 0 and result.stdout == "joined\njoined\n0\n0\n", result
    print("PASS process/two workers rendezvous (parsed, cached, compiled)")

    os.environ["ZOX_PROCESS_TEST_VALUE"] = "inherited value"
    for command in commands("context", f'let r = wait({spawn("context")}); print(r{{"stdout"}});'):
        result = run(*command)
        assert result.returncode == 0, result
        assert result.stdout == f"{ROOT}\ninherited value\nclean\n", result
    print("PASS process/inherited cwd, environment and CLOEXEC descriptors")

    # Binary output is truncated at the first NUL instead of failing the result.
    for command in commands("binary_output", f'let r = wait({spawn("nul")}); println(r{{"stdout"}}); println(r{{"exit_code"}});'):
        result = run(*command)
        assert result.returncode == 0 and result.stdout == "before\n0\n", result
    print("PASS process/binary output truncated at NUL")

    invalid = [
        ("not_list", 'spawn("printf");', "non-empty list of strings"),
        ("empty_list", "spawn({});", "non-empty list of strings"),
        ("bad_item", 'spawn({"printf", 1});', "non-empty list of strings"),
        ("empty_program", 'spawn({""});', "non-empty executable name"),
        ("missing_program", 'spawn({"/zox/missing/executable"});', "process.spawn:"),
        ("bad_poll", "poll(1);", "expects one process handle"),
        ("bad_wait", "wait(nil);", "expects one process handle"),
        ("bad_terminate", 'terminate({"fake"});', "expects one process handle"),
        ("bad_arity", "spawn();", "argument"),
        ("mod_zero", "println(5 % 0);", "Modulo by zero"),
        ("mod_fraction", "println(5 % 0.5);", "Modulo by zero"),
    ]
    for name, body, expected in invalid:
        errors = []
        for command in commands(name, body):
            result = run(*command)
            assert result.returncode == 1 and expected in result.stderr, (name, result)
            errors.append(result.stderr)
        assert errors[0] == errors[1] == errors[2], (name, errors)
    print(f"PASS process/{len(invalid)} invalid calls and output errors with matching diagnostics")

    pidfile = directory / "child.pid"
    for ending, trailer in [("scope", "nil"), ("shutdown", ""),
                            ("exit", "~> os {exit}; exit(0);"),
                            ("error", "len(42);")]:
        body = (f"let p = {spawn('record', pidfile)};\n"
                f"wait({spawn('ready', pidfile)});\n")
        if ending == "scope":
            body = "$ launch() {\n" + body + trailer + "\n}\nlaunch();\n"
            # Check before the parent exits, to distinguish scope destruction
            # from the fallback atexit handler.
            body += 'println("scope released"); ~> os {sleep}; sleep(300);\n'
        else:
            body += trailer
        for command in commands(ending, body):
            pidfile.unlink(missing_ok=True)
            if ending == "scope":
                with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                      text=True) as parent:
                    assert select.select([parent.stdout], [], [], 10)[0], "scope test timed out"
                    assert parent.stdout.readline() == "scope released\n"
                    pid = int(pidfile.read_text())
                    assert gone(pid), (ending, pid)
                    stdout, stderr = parent.communicate(timeout=10)
                    assert parent.returncode == 0, (stdout, stderr)
            else:
                result = run(*command)
                assert result.returncode == (1 if ending == "error" else 0), result
                pid = int(pidfile.read_text())
                assert gone(pid), (ending, pid)
        print(f"PASS process/{ending} kills and reaps its child")

    # Keep completed handles alive: wait must close their capture descriptors.
    body = '''let handles = {};
@(let i = 0; i < 80; i = i + 1) {
    let p = spawn({"printf", "x"});
    wait(p);
    handles << p;
};
println(wait(handles[79]){"stdout"});
'''
    for command in commands("collected_descriptors", body):
        result = run(*command, limited=True)
        assert result.returncode == 0 and result.stdout == "x\n", result
    print("PASS process/completed handles release descriptors under a 64-FD limit")

    # Failure must not leave open output files on a recovering REPL either.
    repl = run(INTERPRETER, input='~> process {spawn};\n'
               + 'spawn({"/zox/missing/executable"});\n' * 128
               + 'println("still running");\nexit\n', limited=True)
    assert repl.returncode == 0 and "still running" in repl.stdout, repl
    assert repl.stderr.count("process.spawn:") == 128, repl.stderr
    assert repl.stderr.count("No such file or directory") == 128, repl.stderr
    print("PASS process/REPL recovers after repeated spawn failures")

print("Process integration checks passed")
