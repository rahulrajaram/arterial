# The command line

    arterial run [-p] [-d OUT] FILE|-   evaluate each form of FILE; - reads standard input
    arterial eval [-p] [-d OUT] EXPR    evaluate the forms in EXPR (also: arterial -e EXPR)
    arterial check [-d OUT] FILE|-      read every form without running it
    arterial explain CODE               say what the code of an error means
    arterial build                      make the library ready-made for this program
    arterial build -o OUT               write a copy of this program with its library inside to OUT
    arterial help                       the same list (also --help and -h)

`-p` (`--print-values`) also prints the value or the error of each form, and `-d OUT` (`--diagnostics OUT`) also writes
each report to OUT as a line of JSON (see `spec/reports.md`). Options come before the file or expression; `--` ends
them, for a name or expression that starts with `-`. A report names standard input `<stdin>` and an expression `<eval>`.

The exit status is the same for every command: 0 if all is well, 1 if a form ended in an error or text could not be read,
2 for bad usage, input that cannot be read or output that cannot be written, and 3 if the program needs something
arterial does not support.

## The first forms

`arterial [--print-values] [--diagnostics OUT] FILE`, `arterial --explain CODE` and `arterial --precompile OUT` give what
they gave before, output, errors and status alike; `tests/output.sh` and `tests/cli.sh` check that. A wrong command line
of those forms still gives the old usage line. Only command lines that used to be wrong now do something:
`--help` and `-h` print the help, `-e EXPR` evaluates, and a command word alone (`arterial run`) gives that command's
usage line unless a file of that name exists, which then runs as before.

## check

`check` reads each form as `run` would and reports text that no Lisp can read, with the same reports and status. It runs
only `in-package` and `defpackage` forms at top level, because what they do changes how the rest is read, as when a file
is compiled. It does not expand macros or compile, so a form that reads well can still fail when it runs. A reader macro
that the program defines itself is not known to it.

## The ready-made library

Without help, arterial compiles each function of its Lisp library from text the first time a program needs it. The
answers are the same either way; a ready-made library only saves the time. A program that uses `format`, `loop` and
`defstruct` ran 27.9 million instructions without it, 10.3 million with the library kept apart, and 4.1 million with it
inside the program (`valgrind --tool=callgrind`; about 22 ms against 13 ms of wall time).

- `arterial build` writes the library for the program that runs it into the cache directory and prints the file's
  name. From then on every run of that same program uses it.
- The cache directory is `$ARTERIAL_CACHE_DIR`, else `$XDG_CACHE_HOME/arterial`, else `~/.cache/arterial`. A relative
  path is passed over, so nothing is written where a program happens to run. `ARTERIAL_CACHE=off` makes arterial
  ignore the cache, and makes `build` fail with status 2.
- A cached library is used only by the program that made it: the file records a hash of the whole program file. Hashing
  2.4 MB on every run would cost about as much as compiling a few definitions, so the file also records the program
  file's device, inode, size and times. While those are unchanged the hash is not recomputed; otherwise it is. The
  kernel sets the time of change, and a running program cannot be written to. `build` waits until that time is over a
  second old (two seconds on a file system that keeps whole seconds), so a later change always gives a different time,
  as in Git's racy-index rule.
- A cached library that does not fit, is damaged or cut short is ignored, never refused: nothing in the command line
  asked for it. A record that fails its checksum when it is first needed is compiled from text instead. A library
  inside the program (`build -o`, `--precompile`) is still refused when damaged, as before.
- After a rebuild the old cache file no longer fits: run `arterial build` again. Old files stay until removed.

## Where later work plugs in

- **COMPILE-FILE and FASL files.** `src/cli.blood` decides what a command line asks for and `run_file` in
  `src/main.blood` carries it out. A compiled file would be another cache entry next to the library, keyed by a hash of
  its source and the program's identity as in `src/ready_cache.blood`. `run` would look for it in the same way that
  `find_image` looks for the library. The commands would stay the same; `build FILE` could add an entry ahead of time.
- **Two kinds of build.** A fast-start build (Graal-like, with everything inside) is what `build -o` already makes:
  `find_image` finds the image behind the program before it looks at the cache, so such a program never consults it. A
  full-runtime build is today's plain program with the cache. Choosing between them is a build-time decision that needs
  no new command words.
- Tests for these: `src/cli_tests.blood` (parsing), `src/ready_cache_tests.blood` (identity, damage, fallback),
  `tests/cli.sh` (end to end, against the first forms) and `tests/image.py` (answers with and without a library).
