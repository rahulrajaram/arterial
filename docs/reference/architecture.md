# Architecture & source map

Arterial compiles Common Lisp directly to native x86-64 machine code using a Blood runtime and a small C shim for OS threads, FFI, and networking.

## What happens when Arterial runs a file

1. **Startup and library cache:** `src/main.blood` parses CLI flags with `src/cli.blood` and loads the precompiled standard library if one is embedded (`build -o`) or found in the cache directory with a matching binary hash.
2. **Read:** `src/reader.blood` reads one top-level form at a time, recording line and column spans and handling reader conditionals (`#+`/`#-`), nested block comments (`#|...|#`), and `#S(...)` structures.
3. **Expand and lower:** Arterial expands macros and lambda lists, resolves lexical and special bindings, and lowers each form into a typed IR tree. Standard library definitions needed by the form are compiled lazily from source only if they are not already present in the precompiled image.
4. **Emit machine code:** `src/compile.blood` emits native x86-64 code into `W^X` executable memory via `pkg/x64` and `pkg/execmem`.
5. **Execute on the runtime:** Generated code runs directly against the semispace copying collector, nonmoving large-object space, OS thread pool, networking layer, and condition/restart system.
6. **Report and exit:** Unhandled errors and refusals render to stderr (and JSONL if `-d` is set) using the stored source spans. After all top-level forms finish, Arterial exits with status `0`–`4`.

## Key optimizations

- Two-register callee-saved loop pinning (`r15`/`rbx`) with spill and reload across block exits.
- Hoisted `RAW_OCTETS` guards and bounded fixnum and `dotimes`-index checks.
- Inline bump allocation for `%make-vector` (0..64) and `%make-string` (0..256).
- Stack-allocated `HANDLER-CASE` frames.
- Direct `call`/`ret` leaf-helper ABI for bounded host queries and arithmetic stubs (13.5 ns/call vs ~88 ns on the full request path).
- Guarded unboxed SSE2 double-float `dotimes` loops with private GC-rooted boxes and chunked MXCSR exception replay.
- Shared out-of-line SSE2 float stubs and native CLOS stubs (`gf_mono_stub`, `gf_hash_pic_stub`, `gf_slot_reader_stub`, `slot_value_stub`).

## Memory management and runtime

- **Copying collector (`src/heap.blood`, `src/collect.blood`, `src/verify.blood`):** default 1 GiB semispace (2 GiB reserved) with 64 KiB thread-local allocation buffers (TLABs), `_Alignas(64)` bump isolation, fixnum short-circuit forwarding, and deferred raw copy.
- **Nonmoving large-object space (LOS):** pointer-free `KIND_RAW`, `KIND_STRING`, and large `KIND_VECTOR` payloads of 64 KiB or more live in a mark-swept nonmoving space with 4 KiB card-mark write barriers and `munmap` on sweep.
- **Lock-free safepoints and thread pool:** a reusable 16-worker idle OS-thread pool and lock-free safepoint parking with bounded `pause` spin.
- **Async networking:** Linux `epoll` nonblocking TCP primitives and a GC-safe `io_uring` batch reactor (`_Alignas(64)` lock-free slots, sparse fixed files, multishot direct accept, `URING-EXEC-BATCH`, `URING-BUF-COUNT4`, and `:reuseport`).
- **Weak references and finalizers (`src/weak.blood`):** integrated across both the copying semispace and LOS.

## Source map

| Path | Responsibility |
| --- | --- |
| `src/cli.blood`, `src/main.blood` | CLI parsing, top-level runner, exit statuses |
| `src/reader.blood`, `src/conditionals.blood` | Reader, spans, `#+`/`#-`, `#|...|#` |
| `src/tree.blood`, `src/lambda_list.blood`, `src/setf.blood` | Macro expansion, lowering, `SETF` places |
| `src/compile.blood`, `src/asm.blood` | x86-64 codegen, native stubs, leaf-helper ABI |
| `src/entries.blood`, `src/requests.blood` | Lisp/host boundary, 231 runtime requests, SWAR `recase` |
| `src/object.blood`, `src/heap.blood`, `src/collect.blood`, `src/weak.blood` | Object layout, TLABs, copying GC, LOS, weak refs |
| `src/verify.blood` | Stress-mode heap verifier |
| `src/integers.blood`, `src/floats.blood`, `src/ratios.blood`, `src/complex.blood` | Numeric tower and bignum stack fast paths |
| `src/functions.blood`, `src/mop.blood`, `src/conditions.blood`, `src/tables.blood` | CLOS/AMOP stubs, conditions, hash tables |
| `src/threads.blood`, `c/threads_shim.c` | OS threads, stop-the-world safepoints, locks, condition variables |
| `src/prelude.blood` | Standard Common Lisp library (1,431 definitions) |
| `src/image.blood`, `src/ready_cache.blood` | Precompiled library bundling and hash-bound cache |
| `src/asdf.blood`, `src/defsystem.blood`, `src/net.blood`, `src/ffi.blood` | ASDF/UIOP, TCP/UDP/TLS, `epoll`, `io_uring`, FFI |
| `pkg/x64`, `pkg/execmem` | Standalone x86-64 assembler and `W^X` executable memory |
| `spec/` | Machine-readable spec matrices and `reports.md` |
