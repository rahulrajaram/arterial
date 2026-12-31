# Security policy

## Reporting a vulnerability

Please use [GitHub private vulnerability reporting](https://github.com/rahulrajaram/arterial/security/advisories/new) to report a suspected vulnerability privately.

Include:
- the affected commit or release version,
- minimal reproduction steps,
- expected and observed behavior, and
- likely impact (for example, memory corruption, sandbox/limit bypass, or silent miscompilation).

Remove tokens, credentials, and private data from examples and logs. Please avoid opening public issues for unpatched vulnerabilities.

## Scope and execution boundary

Arterial compiles and runs Common Lisp code natively with the invoking user's operating-system permissions. **It is not a sandbox.**

- `--max-calls N` bounds compiled calls and backward loop edges, not wall-clock time, memory, filesystem access, or network access.
- Run untrusted code only inside an external OS container, VM, or restricted user account.
- Security fixes target the latest development revision on `main`.
