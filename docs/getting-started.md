# Getting started

Install Arterial on x86-64 Linux, precompile the standard library, and verify the binary. Source-build commands were tested on Arterial `0.0.1` with Blood 0.0.24.

## Install release 0.0.1

Download and run the installer to place `arterial` in `~/.local/bin`:

```sh caption="Install Arterial 0.0.1"
# Installs arterial to ~/.local/bin (set ARTERIAL_BASE to override)
curl -fsSL https://rahulrajaram.github.io/arterial/install.sh | sh
```

Ensure `~/.local/bin` (or `$ARTERIAL_BASE/bin`) is on `PATH`, then continue to [Precompile the standard library](#2-precompile-the-standard-library).

## Prerequisites (building from source)

- **Operating system:** Linux on x86-64.
- **Blood 0.0.24:** Install the `0.0.24` release from [github.com/anomalyco/blood](https://github.com/anomalyco/blood). Other versions might fail to build Arterial.
- **Required C libraries:** OpenSSL (`libssl`, `libcrypto`) and `libffi` development headers/libraries (linked by `package.blood`; runtime libraries are also required for the prebuilt binary).
- **Optional tools:**
  - Python 3 (runs static checks and builds this site).
  - [SBCL](https://www.sbcl.org/) (runs differential tests and benchmarks).

Confirm the Blood version before you build:

```sh caption="Check Blood version"
blood --version
```

```output caption="Expected output"
blood 0.0.24
```

## 1. Clone and build

Clone the repository and build with full LLVM link-time optimization (LTO):

```sh caption="Clone, build, and install"
git clone https://github.com/rahulrajaram/arterial.git
cd arterial
blood build arterial.main -o arterial --lto full
install -Dm755 arterial ~/.local/bin/arterial
```

`--lto full` produces the release binary (equivalent to `--release --opt 3 --lto full` on Blood 0.0.24). Building without `--lto full` finishes faster and gives the same results, but runs more instructions and collects garbage about three times slower.

## 2. Precompile the standard library

Without a cached image, Arterial compiles each standard library function from source the first time a program uses it. Running `build` once saves a precompiled image to your cache directory so later runs start faster:

```sh caption="Precompile the standard library"
arterial build
```

```output caption="Example output"
/home/user/.cache/arterial/ready-3928856-17244469769062029096.image
```

After you rebuild `arterial`, run `arterial build` again. See [CLI reference](cli.md#precompiled-library-cache) for cache directory precedence, invalidation, and `ARTERIAL_CACHE=off`.

## 3. Verify the installation

> [!WARNING] Lisp programs can access the files and network resources available to the account running Arterial. Run untrusted code in a container or VM. See [SECURITY.md](../SECURITY.md).

Evaluate two expressions and syntax-check standard input:

```sh caption="Verify evaluation and syntax checking"
arterial eval -p '(+ 40 2)'
arterial eval -p '(format nil "~R" 42)'
echo '(+ 40 2)' | arterial check -
```

```output caption="Expected output"
42
"forty-two"
```

`arterial check` prints nothing and exits with status `0` when all forms parse cleanly.

## Troubleshooting

| Symptom | Cause | Action |
| --- | --- | --- |
| `blood build` fails with a syntax error | Wrong Blood version | Confirm `blood --version` reports `0.0.24`. |
| `arterial build` exits `2` | `ARTERIAL_CACHE=off` or no absolute cache path | Set `ARTERIAL_CACHE_DIR` to an absolute path and unset `ARTERIAL_CACHE`. |
| First run is slow after a rebuild | Cached image does not match the new binary | Run `arterial build` again. |
| Program exits `3` | Feature is not supported yet | Read the error on stderr, then check [Everyday forms that are refused](../LIMITS.md#everyday-forms-that-are-refused). |

## Next steps

- [Run your first program](guides/first-program.md) to create a file, check syntax, run it, and inspect diagnostics.
- [CLI reference](cli.md) for standalone packaging (`build -o`), options, exit codes, and error codes.
- [Compatibility & limits](reference/compatibility.md) for supported features, tested libraries, and known issues.
