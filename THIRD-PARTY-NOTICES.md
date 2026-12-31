# Third-party notices

Arterial itself is licensed under the MIT License (see [LICENSE](LICENSE)).

## Self-hosted documentation fonts

The static documentation site under `docs/_assets/fonts/` bundles Latin variable font subsets so that pages render consistently with zero third-party network requests:

| Font | File | License |
| --- | --- | --- |
| Roboto | `docs/_assets/fonts/roboto-latin.woff2` | SIL OFL 1.1 ([OFL-Roboto.txt](docs/_assets/fonts/OFL-Roboto.txt)) |
| Roboto Mono | `docs/_assets/fonts/roboto-mono-latin.woff2` | SIL OFL 1.1 ([OFL-RobotoMono.txt](docs/_assets/fonts/OFL-RobotoMono.txt)) |

## Runtime C dependencies

Arterial links against system OpenSSL (`libssl`, `libcrypto`), `libffi`, `libdl`, and `pthreads` on Linux (see `package.blood`). Check your distribution's license terms when redistributing binaries.
