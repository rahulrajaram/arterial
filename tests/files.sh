#!/usr/bin/env bash
# Tests chunked UTF-8 reads across a 4096-byte boundary, non-seekable FIFO fallback,
# and poll_fd readiness/timeout behavior through listen.
set -eu
arterial=$(realpath -m "${ARTERIAL:-$(dirname "$0")/../arterial}")
[ -x "$arterial" ] || { echo "build first: blood build arterial.main -o arterial"; exit 2; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT

python3 - "$arterial" "$tmp" <<'PY'
import os, subprocess, sys, threading

arterial, tmp = sys.argv[1], sys.argv[2]
failures = 0

def check(name, ok, detail=""):
    global failures
    if ok:
        print(f"ok   {name}")
    else:
        print(f"FAIL {name}: {detail}")
        failures += 1

def run_lisp(expr, timeout=5):
    return subprocess.run(
        [arterial, "--print-values", "-e", expr],
        capture_output=True, text=True, timeout=timeout,
    )

# 1. Regular file UTF-8 sequences split across the 4096-byte boundary.
cases = [
    ("file-split-2byte", 4095, "é", 233),
    ("file-split-3byte", 4094, "€", 8364),
    ("file-split-4byte", 4093, "𝄞", 119070),
]
for name, prefix_len, ch, code in cases:
    p = os.path.join(tmp, f"{name}.txt")
    with open(p, "wb") as f:
        f.write(b"a" * prefix_len + ch.encode("utf-8") + b"z")
    want = f"({prefix_len + 2} 97 {code} 122)"
    r = run_lisp(f'(with-open-file (s "{p}") (let ((x (read-line s))) (list (length x) (char-code (char x {prefix_len - 1})) (char-code (char x {prefix_len})) (char-code (char x {prefix_len + 1})))))')
    check(name, r.returncode == 0 and r.stdout.strip() == want, f"rc={r.returncode} out={r.stdout!r} err={r.stderr!r}")

# 2. Non-seekable FIFO with valid UTF-8 aligned at the 4096-byte boundary succeeds.
fifo_ok = os.path.join(tmp, "ok.fifo")
os.mkfifo(fifo_ok)
def write_ok():
    with open(fifo_ok, "wb") as wf:
        wf.write(b"a" * 4094 + "é".encode("utf-8") + b"z")
t = threading.Thread(target=write_ok, daemon=True)
t.start()
r = run_lisp(f'(with-open-file (s "{fifo_ok}") (let ((x (read-line s))) (list (length x) (char-code (char x 4094)) (char-code (char x 4095)))))')
t.join(timeout=2)
check("fifo-aligned-utf8", r.returncode == 0 and r.stdout.strip() == "(4096 233 122)", f"rc={r.returncode} out={r.stdout!r} err={r.stderr!r}")

# 3. Non-seekable FIFO with split UTF-8 at byte 4096 refuses cleanly (Sys.seek fails on pipe).
fifo_split = os.path.join(tmp, "split.fifo")
os.mkfifo(fifo_split)
def write_split():
    with open(fifo_split, "wb") as wf:
        wf.write(b"a" * 4095 + "é".encode("utf-8") + b"z")
t = threading.Thread(target=write_split, daemon=True)
t.start()
r = run_lisp(f'(with-open-file (s "{fifo_split}") (read-line s))')
t.join(timeout=2)
check("fifo-split-utf8-refuses", r.returncode == 3 and "file input is not UTF-8" in r.stderr, f"rc={r.returncode} out={r.stdout!r} err={r.stderr!r}")

# 4. poll_fd readiness and timeout via ARTERIAL:WAIT-READABLE / READ-LINE-WITH-TIMEOUT on a non-seekable FIFO.
fifo_poll = os.path.join(tmp, "poll.fifo")
os.mkfifo(fifo_poll)
ready_event = threading.Event()
done_event = threading.Event()
def writer_poll():
    with open(fifo_poll, "wb", buffering=0) as wf:
        ready_event.wait(timeout=3)
        wf.write(b"hello\n")
        done_event.wait(timeout=3)
t = threading.Thread(target=writer_poll, daemon=True)
t.start()
expr = (
    f'(with-open-file (s "{fifo_poll}") '
    '(let ((t0 (arterial:wait-readable s 0)) '
    '(t30 (arterial:wait-readable s 30))) '
    '(format t "~S ~S~%" t0 t30) (finish-output) '
    '(let ((tr (arterial:wait-readable s 1000))) '
    '(multiple-value-bind (line status) (arterial:read-line-with-timeout s 1000 nil :eof) '
    '(format t "~S ~S ~S~%" tr line status)))))'
)
proc = subprocess.Popen([arterial, "-e", expr], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
first = proc.stdout.readline().strip()
ready_event.set()
rest, err = proc.communicate(timeout=5)
done_event.set()
t.join(timeout=2)
check("fifo-poll-timeout-then-ready", proc.returncode == 0 and first == "NIL NIL" and rest.strip() == 'T "hello" T', f"rc={proc.returncode} first={first!r} rest={rest!r} err={err!r}")

# 5. poll_fd on FIFO at EOF (writer closed) -> wait-readable returns T and read-line-with-timeout returns :EOF.
fifo_eof = os.path.join(tmp, "eof.fifo")
os.mkfifo(fifo_eof)
def writer_eof():
    with open(fifo_eof, "wb"):
        pass
t = threading.Thread(target=writer_eof, daemon=True)
t.start()
r = run_lisp(f'(with-open-file (s "{fifo_eof}") (let ((w (arterial:wait-readable s 100))) (multiple-value-bind (v st) (arterial:read-line-with-timeout s 100 nil :eof) (list w v st))))')
t.join(timeout=2)
check("fifo-poll-eof", r.returncode == 0 and r.stdout.strip() == "(T :EOF :EOF)", f"rc={r.returncode} out={r.stdout!r} err={r.stderr!r}")

sys.exit(1 if failures else 0)
PY
