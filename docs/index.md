# Arterial

> [!WARNING] Arterial is early pre-alpha software (0.0.1) and will change significantly, with no backward compatibility guarantees before 1.0. It is built in [Blood](https://github.com/anomalyco/blood), which is also pre-1.0. Arterial is not a sandbox and has documented [known issues](reference/compatibility.md#known-issues) and [limits](../LIMITS.md). For execution boundaries and vulnerability reporting, see [SECURITY.md](../SECURITY.md).

Arterial implements most of [ANSI Common Lisp](https://www.lispworks.com/documentation/HyperSpec/Front/index.htm) and includes CLOS/AMOP, ASDF, OS threads, CFFI, TCP/UDP/TLS, Linux `io_uring`, and structured JSONL diagnostics.

If you are evaluating performance, see [Benchmarks vs SBCL 2.7.0](guides/benchmarks.md).

## Start here

<ul class="ar-cards is-three">
  <li><a href="getting-started/"><strong>Build Arterial</strong><span>Check prerequisites, build with full LTO, and precompile the standard library.</span></a></li>
  <li><a href="guides/first-program/"><strong>Run your first program</strong><span>Create a file, check syntax, run it, and inspect a diagnostic record.</span></a></li>
  <li><a href="reference/compatibility/"><strong>Check compatibility</strong><span>Review supported features, tested libraries, limitations, and known issues.</span></a></li>
  <li><a href="guides/benchmarks/"><strong>Benchmarks</strong><span>Compare HTTP throughput and Common Lisp workloads against SBCL 2.7.0.</span></a></li>
  <li><a href="guides/agents/"><strong>Automation and diagnostics</strong><span>Use exit codes, JSONL output, and call limits from scripts or CI.</span></a></li>
  <li><a href="reference/cli/"><strong>CLI reference</strong><span>Commands, flags, environment variables, and all 31 error codes.</span></a></li>
</ul>
