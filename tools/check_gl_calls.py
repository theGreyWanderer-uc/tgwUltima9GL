"""Check that every OpenGL call in u9gl goes through the call table (u9gl/src/gl/glapi.h).

Run by u9gl/build.sh before compiling; exits 1 on any error. The table is how the frame's
calls are recorded and played later (glqueue.c, outside PR #24): a call that bypasses it runs
at once, ahead of the recorded calls queued before it, and the frame is drawn out of order -
silently, since it still compiles. So:

  - a file that calls a gl* function directly must include glapi.h (which turns the call
    into u9gl_api.<Name>), and every such function must be in the table;
  - wglGetProcAddress is called only by glapi.c (u9gl_getproc), so every extension entry
    point can be wrapped by the recorder;
  - glapi.c and glqueue.c are the exceptions: they hold and call the real functions.

Usage: python tools/check_gl_calls.py   (from anywhere)
"""

import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "u9gl", "src")
GLAPI_H = os.path.join(SRC, "gl", "glapi.h")
EXEMPT = {os.path.join("gl", "glapi.c"), os.path.join("gl", "glapi.h"), os.path.join("gl", "glqueue.c")}

CALL = re.compile(r"\bgl([A-Z][A-Za-z0-9]*)\s*\(")
WGL_PROC = re.compile(r"\bwglGetProcAddress\s*\(")
INCLUDE = re.compile(r'#\s*include\s*"(?:\.\./gl/)?glapi\.h"')


def strip(text):
    """Comments and string/char literals blanked, line breaks kept (so line numbers hold)."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append("".join("\n" if ch == "\n" else " " for ch in text[i:j]))
            i = j
        elif text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == chr(92) else 1
            out.append(c + " " * (min(j, n) - i - 1) + (c if j < n else ""))
            i = j + 1
        else:
            out.append(c)
            i += 1
    return "".join(out)


def table_names():
    text = open(GLAPI_H, encoding="utf-8").read()
    names = set(re.findall(r"__typeof__\(gl([A-Za-z0-9]+)\)\s*\*\s*([A-Za-z0-9]+);", text))
    return {a for a, b in names if a == b}


def main():
    if not os.path.exists(GLAPI_H):
        print("check_gl_calls: %s missing" % GLAPI_H)
        return 1
    table = table_names()
    errors = []
    files = 0
    for dirpath, _, names in os.walk(SRC):
        for name in names:
            if not name.endswith((".c", ".h")):
                continue
            path = os.path.join(dirpath, name)
            rel = os.path.relpath(path, SRC)
            if rel in EXEMPT:
                continue
            raw = open(path, encoding="utf-8", errors="replace").read()
            code = strip(raw)
            calls = [(code.count("\n", 0, m.start()) + 1, m.group(1)) for m in CALL.finditer(code)]
            if WGL_PROC.search(code):
                ln = code.count("\n", 0, WGL_PROC.search(code).start()) + 1
                errors.append("%s:%d: wglGetProcAddress outside glapi.c - use u9gl_getproc()" % (rel, ln))
            if not calls:
                continue
            files += 1
            if not INCLUDE.search(raw):
                errors.append("%s:%d: calls gl%s directly but does not include glapi.h"
                              % (rel, calls[0][0], calls[0][1]))
            for ln, fn in calls:
                if fn not in table:
                    errors.append("%s:%d: gl%s is not in the call table (glapi.h)" % (rel, ln, fn))
    for e in errors:
        print("check_gl_calls: " + e)
    if errors:
        print("check_gl_calls: %d problem(s) - every OpenGL call must go through u9gl_api" % len(errors))
        return 1
    print("gl calls: %d files call OpenGL, all through the table (%d functions)" % (files, len(table)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
