# Run your first program

Create a small Common Lisp file, check its syntax, run it, then introduce a syntax error and inspect the error output and JSONL diagnostic record.

## Prerequisites

- An installed `arterial` binary on `PATH`. See [Getting started](../getting-started.md).

> [!WARNING] Lisp programs can access the files and network resources available to the account running Arterial. Run untrusted code in a container or VM.

## 1. Create a file

Save the following program as `hello.lisp`:

```lisp caption="hello.lisp"
(defstruct point x y)
(format t "y = ~D~%" (point-y (make-point :x 3 :y 4)))
```

## 2. Check syntax

Run `check` to verify that every form parses cleanly without executing program logic:

```sh caption="Check hello.lisp"
arterial check hello.lisp
```

`check` prints nothing and exits with status `0` when all forms parse. It runs only top-level `in-package` and `defpackage` forms because they affect how later tokens are read. It does not expand macros or invoke user-defined reader macros.

## 3. Run the file

Run `hello.lisp`:

```sh caption="Run hello.lisp"
arterial run hello.lisp
```

```output caption="Expected stdout (exit 0)"
y = 4
```

Add `-p` (`--print-values`) before the filename to print each form's return value as well.

## 4. Inspect a syntax error and JSONL diagnostic

Add an extra closing parenthesis to the end of `hello.lisp`:

```lisp caption="hello.lisp (with syntax error)"
(defstruct point x y)
(format t "y = ~D~%" (point-y (make-point :x 3 :y 4))))
```

Run `check` with `-d check.jsonl`:

```sh caption="Check the file and write JSONL diagnostics"
arterial check -d check.jsonl hello.lisp
echo "exit=$?"
```

```output caption="Expected stderr and exit code"
hello.lisp:2:55: error[reader-error/unmatched]: this `)` closes nothing
  2 | (format t "y = ~D~%" (point-y (make-point :x 3 :y 4))))
    |                                                       ^
  note: the form before it began at 2:1 and was complete
  note: nothing after this place was read
exit=1
```

`check.jsonl` contains a `run` record followed by a `diagnostic` record:

```json caption="check.jsonl"
{"event":"run","file":"hello.lisp","hash":"..."}
{"event":"diagnostic","severity":"error","code":"reader-error/unmatched","condition":"READER-ERROR","file":"hello.lisp","start":[2,55],"end":[2,56],"message":"this `)` closes nothing",...}
```

Use `explain` to print the definition of any error code:

```sh caption="Explain an error code"
arterial explain reader-error/unmatched
```

## 5. Run a quick inline expression or read from stdin

Use `eval` for inline code and `-` to read from standard input. Place `--` before any filename or expression that starts with `-`:

```sh caption="Inline eval and stdin"
arterial eval -p '(+ 1 2 3)'
printf '(format t "hello~%%")\n' | arterial run -
```

## Next steps

- Package the precompiled library inside a standalone binary with `arterial build -o arterial-standalone`. See [CLI reference](../cli.md#cmd-build).
- Read [Automation and diagnostics](agents.md) to process exit codes and JSONL records in scripts or CI.
- Read [Benchmarks vs SBCL 2.7.0](benchmarks.md) for performance measurements.
