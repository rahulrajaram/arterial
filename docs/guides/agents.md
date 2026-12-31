# Automation and diagnostics

Use exit codes, JSONL diagnostics, and `--max-calls` to invoke Arterial from scripts, CI jobs, and automated tools.

> [!WARNING] Lisp programs can access the files and network resources available to the account running Arterial. Run untrusted code in a container or VM. See [SECURITY.md](../../SECURITY.md).

## Check and run workflow

Use separate diagnostics files for `check` and `run` so the second command does not overwrite the first.

### 1. Check syntax

Check syntax without running program logic. `check` executes only top-level `in-package` and `defpackage` forms:

```sh caption="Check syntax and write check.jsonl"
arterial check -d check.jsonl solution.lisp
```

### 2. Run with diagnostics and a call limit

Run the file with JSONL diagnostics and a call limit. Place all options before the filename:

```sh caption="Run with diagnostics and a call limit"
arterial run -p -d run.jsonl --diagnostics-restarts --max-calls 50000000 solution.lisp
```

`--max-calls N` limits compiled calls and backward loop edges. Wall-clock time, memory, filesystem access, and network access are controlled separately by the operating system or container runtime.

### 3. Branch on the exit status

| Exit | Meaning | Action |
| ---: | --- | --- |
| `0` | All forms succeeded | Parse stdout if you passed `-p`. |
| `1` | Reader error or signaled Lisp error | Read `run.jsonl` (or `check.jsonl`), fix the reported location and code, and retry. |
| `2` | Invalid CLI usage or I/O error | Fix command arguments or file permissions. |
| `3` | Unsupported feature | Replace the unsupported construct. Retrying the same input returns `3` again. |
| `4` | `--max-calls N` exceeded | Check for infinite recursion or unbounded loops. Raise `N` only if the work is expected. |

### 4. Explain an unfamiliar error code

Print the description of any unfamiliar error code:

```sh caption="Explain an error code"
arterial explain condition
```

## Example JSONL output

Given this `solution.lisp`:

```lisp caption="solution.lisp"
(restart-case (error "boom")
  (use-fallback () :report "Return 0." 0))
```

Running `arterial run -p -d run.jsonl --diagnostics-restarts --max-calls 50000000 solution.lisp` exits with status `1` and writes:

```json caption="run.jsonl"
{"event":"run","file":"solution.lisp","hash":"..."}
{"event":"diagnostic","severity":"error","code":"condition","condition":"SIMPLE-ERROR","file":"solution.lisp","start":[1,1],"end":[2,43],"message":"SIMPLE-ERROR: boom","expansion":["RESTART-CASE"],"frames":[],"more":0,"notes":[],"restarts":[{"name":"USE-FALLBACK","args":"()","report":"Return 0.","start":[1,1],"end":[2,43]}]}
```

## Diagnostics contract

- The first line is a `run` record containing the 64-bit FNV-1a hash of the input text.
- Later lines are `diagnostic` records with `severity` (`error`, `warning`, or `refused`), source coordinates (`start` and `end` as `[line,column]`), optional `help`, optional `caused_by`, and up to 50 stack frames.
- For exit-3 refusals, `severity` is `"refused"` and `code` is `""` (or `"reader"` for unsupported reader notation). Filter on `severity == "refused"`, not `code == "refused"`.
- A `withdrawn` event (`{"event":"withdrawn","id":N,"reason":R}`) cancels an earlier warning after a later form resolves it.
- Programs can attach custom tags with `arterial:with-diagnostic-tag`.
- Consumers should ignore event types and keys they do not recognize.

See [reports.md](../../spec/reports.md) for the complete diagnostics specification.

## Caching in CI and ephemeral environments

When `$HOME` is read-only or reset between runs:

- Set `ARTERIAL_CACHE_DIR` to a writable absolute directory, then run `arterial build` once after installing or rebuilding `arterial`.
- Or ship a standalone binary created with `arterial build -o arterial-standalone`. It ignores `ARTERIAL_CACHE` and requires no cache directory at build time or runtime.
- Set `ARTERIAL_CACHE=off` to compile from source on every run.
