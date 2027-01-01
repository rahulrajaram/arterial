#!/usr/bin/env sh
# Install Arterial Common Lisp (Linux x86-64).
# Defaults to release 0.0.3 in ~/.local/bin/arterial.
# Set ARTERIAL_BASE to override the install prefix (binary goes to $ARTERIAL_BASE/bin).
# Set ARTERIAL_VERSION to install a different tagged release.

set -eu

VERSION="${ARTERIAL_VERSION:-0.0.3}"
BASE="${ARTERIAL_BASE:-$HOME/.local}"
BIN_DIR="${BASE}/bin"
REPO="rahulrajaram/arterial"
ARCHIVE="arterial-linux-x86_64.tar.gz"
BASE_URL="https://github.com/${REPO}/releases/download/v${VERSION}"
URL="${BASE_URL}/${ARCHIVE}"
SUMS_URL="${BASE_URL}/SHA256SUMS"

OS="$(uname -s)"
ARCH="$(uname -m)"

if [ "$OS" != "Linux" ] || [ "$ARCH" != "x86_64" ]; then
  printf 'arterial install.sh: unsupported platform %s/%s (requires Linux x86_64)\n' "$OS" "$ARCH" >&2
  exit 1
fi

for cmd in curl tar sha256sum; do
  if ! command -v "$cmd" >/dev/null 2>&1; then
    printf 'arterial install.sh: %s is required\n' "$cmd" >&2
    exit 1
  fi
done

TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT INT TERM

printf 'Downloading Arterial %s (%s)...\n' "$VERSION" "$URL"
curl -fsSL "$URL" -o "${TMP_DIR}/${ARCHIVE}"
curl -fsSL "$SUMS_URL" -o "${TMP_DIR}/SHA256SUMS"

(cd "$TMP_DIR" && sha256sum -c SHA256SUMS --ignore-missing >/dev/null) || {
  printf 'arterial install.sh: SHA-256 verification failed for %s\n' "$ARCHIVE" >&2
  exit 1
}

tar -xzf "${TMP_DIR}/${ARCHIVE}" -C "$TMP_DIR"

if [ ! -f "${TMP_DIR}/arterial" ]; then
  printf 'arterial install.sh: archive did not contain arterial binary\n' >&2
  exit 1
fi

mkdir -p "$BIN_DIR"
chmod 0755 "${TMP_DIR}/arterial"
mv -f "${TMP_DIR}/arterial" "${BIN_DIR}/arterial"

printf 'Installed %s/arterial (%s)\n' "$BIN_DIR" "$VERSION"

case ":${PATH:-}:" in
  *":${BIN_DIR}:"*) ;;
  *)
    printf 'Add %s to PATH:\n  export PATH="%s:$PATH"\n' "$BIN_DIR" "$BIN_DIR"
    ;;
esac
