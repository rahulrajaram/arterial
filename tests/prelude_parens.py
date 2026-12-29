#!/usr/bin/env python3
"""Static checker for balanced parens and single top-level form in src/prelude.blood LIBRARY."""

from __future__ import annotations

import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
PRELUDE = ROOT / "src" / "prelude.blood"

ANY_DEF_RE = re.compile(r'Definition\s*\{\s*name:\s*"([^"]+)"')
DEF_RE = re.compile(
    r'Definition\s*\{\s*name:\s*"([^"]+)",\s*text:\s*r(#+)"(.*?)"\2\s*\}',
    re.DOTALL,
)


def check_form(text: str) -> str | None:
    """Return None if text contains exactly one balanced Lisp form, else an error message."""
    n = len(text)
    i = 0
    depth = 0
    forms = 0
    while i < n:
        c = text[i]
        # Skip whitespace
        if c in " \t\r\n\f":
            i += 1
            continue
        # Line comment
        if c == ";":
            while i < n and text[i] != "\n":
                i += 1
            continue
        # Block comment #| ... |#
        if c == "#" and i + 1 < n and text[i + 1] == "|":
            i += 2
            bdepth = 1
            while i < n and bdepth > 0:
                if text[i] == "#" and i + 1 < n and text[i + 1] == "|":
                    bdepth += 1
                    i += 2
                elif text[i] == "|" and i + 1 < n and text[i + 1] == "#":
                    bdepth -= 1
                    i += 2
                else:
                    i += 1
            if bdepth != 0:
                return "unclosed #| block comment"
            continue
        # Character literal #\x (skip next char or token)
        if c == "#" and i + 1 < n and text[i + 1] == "\\":
            if depth == 0:
                forms += 1
            i += 2
            if i < n:
                i += 1
                while i < n and text[i].isalnum():
                    i += 1
            continue
        # String literal
        if c == '"':
            if depth == 0:
                forms += 1
            i += 1
            while i < n and text[i] != '"':
                if text[i] == "\\" and i + 1 < n:
                    i += 2
                else:
                    i += 1
            if i >= n:
                return "unclosed string literal"
            i += 1
            continue
        # Escaped symbol |...|
        if c == "|":
            if depth == 0:
                forms += 1
            i += 1
            while i < n and text[i] != "|":
                if text[i] == "\\" and i + 1 < n:
                    i += 2
                else:
                    i += 1
            if i >= n:
                return "unclosed |...| symbol"
            i += 1
            continue
        if c == "(":
            if depth == 0:
                forms += 1
            depth += 1
            i += 1
            continue
        if c == ")":
            depth -= 1
            if depth < 0:
                line = text.count("\n", 0, i) + 1
                col = i - text.rfind("\n", 0, i)
                return f"extra ')' at form line {line}:{col}"
            i += 1
            continue
        # Reader macro prefix / atom
        if c in "'`,":
            i += 1
            if i < n and text[i] == "@":
                i += 1
            continue
        if c == "#":
            i += 1
            continue
        # Ordinary atom token
        if depth == 0:
            forms += 1
        while i < n and text[i] not in " \t\r\n\f();\"'|":
            if text[i] == "\\" and i + 1 < n:
                i += 2
            else:
                i += 1
    if depth > 0:
        return f"unclosed '(' (remaining depth {depth})"
    if forms != 1:
        return f"expected exactly 1 top-level form, found {forms}"
    return None


def main() -> int:
    src = PRELUDE.read_text(encoding="utf-8")
    count = 0
    errors: list[str] = []
    for m in DEF_RE.finditer(src):
        count += 1
        name, body = m.group(1), m.group(3)
        err = check_form(body)
        if err is not None:
            line = src.count("\n", 0, m.start()) + 1
            errors.append(f"src/prelude.blood:{line}: {name}: {err}")
    expected = len(ANY_DEF_RE.findall(src))
    if count != expected:
        print(f"prelude_parens: parsed {count} of {expected} LIBRARY definitions!", file=sys.stderr)
        return 1
    if count == 0:
        print("prelude_parens: found 0 LIBRARY definitions!", file=sys.stderr)
        return 1
    if errors:
        for e in errors:
            print(e, file=sys.stderr)
        print(f"prelude_parens: {count} definitions, {len(errors)} wrong", file=sys.stderr)
        return 1
    print(f"prelude_parens: {count} definitions, 0 wrong")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
