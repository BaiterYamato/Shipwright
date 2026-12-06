"""SDK v1 (D4): lista as structs/unions expostas no SDK para a sonda de layout (layout_table.cpp).

Lê os headers C da superfície (sem comentários), acha cada struct/union com corpo e grava um .inc com os
#include relativos e uma linha LSP_ROOT(Nome) por tipo. O id não é o hash deste arquivo: é o hash da tabela que a
sonda mede com o compilador (tamanho, alinhamento e offset de cada campo, incluindo os tipos do libultraship
alcançados a partir das raízes). Headers C++ (namespace/std::/template/class) ficam de fora: não atravessam a ABI C.

Uso: python layout_roots.py --out <arquivo.inc> --root <dir>=<glob>[,<glob>...] ... [--exclude <subdir>]...
"""
import argparse
import re
from pathlib import Path

COMMENT = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)
CXX = re.compile(r"\bnamespace\b|\bstd::|\btemplate\s*<|\bclass\s+\w+\s*[:{]")
TYPEDEF_OPEN = re.compile(r"\btypedef\s+(?:struct|union)\b\s*(\w+)?\s*\{")
TAG_OPEN = re.compile(r"\b(?:struct|union)\s+(\w+)\s*\{")
IDENT = re.compile(r"^[A-Za-z_]\w*$")


CXX_GUARD = re.compile(r"^\s*#\s*if(?:def\s+__cplusplus|\s+defined\s*\(?\s*__cplusplus)")
PP_OPEN = re.compile(r"^\s*#\s*if")
PP_ELSE = re.compile(r"^\s*#\s*(?:else|elif)")
PP_END = re.compile(r"^\s*#\s*endif")


def without_cplusplus_blocks(text):
    """Tira os ramos `#ifdef __cplusplus` (ex.: o namespace LUS do z64.h): o que vale é a parte C do header."""
    out, depth, skip_at = [], 0, None
    for line in text.splitlines():
        if PP_OPEN.match(line):
            depth += 1
            if skip_at is None and CXX_GUARD.match(line):
                skip_at = depth
                continue
        elif PP_ELSE.match(line) and skip_at == depth:
            skip_at = -depth  # ramo C (#else) volta a contar
            continue
        elif PP_END.match(line):
            if skip_at is not None and abs(skip_at) == depth:
                skip_at = None
                depth -= 1
                continue
            depth -= 1
        if skip_at is None or skip_at < 0:
            out.append(line)
    return "\n".join(out)


def close_brace(text, start):
    depth = 0
    for index in range(start, len(text)):
        if text[index] == "{":
            depth += 1
        elif text[index] == "}":
            depth -= 1
            if depth == 0:
                return index
    return -1


def roots_of(text):
    names = set()
    for match in TYPEDEF_OPEN.finditer(text):
        end = close_brace(text, match.end() - 1)
        if end < 0:
            continue
        if match.group(1):
            names.add(match.group(1))
        tail = text[end + 1:text.find(";", end)]
        for declarator in tail.split(","):
            declarator = declarator.strip()
            if IDENT.match(declarator):
                names.add(declarator)
    for match in TAG_OPEN.finditer(text):
        names.add(match.group(1))
    return names


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--root", action="append", default=[], help="<dir>=<glob>[,<glob>]")
    parser.add_argument("--exclude", action="append", default=[], help="subdiretório relativo a ignorar")
    args = parser.parse_args()
    headers, roots = [], set()
    for spec in args.root:
        base, _, patterns = spec.partition("=")
        base = Path(base)
        for pattern in patterns.split(","):
            for path in sorted(base.glob(pattern)):
                relative = path.relative_to(base).as_posix()
                if any(relative.startswith(prefix.rstrip("/") + "/") for prefix in args.exclude):
                    continue
                text = without_cplusplus_blocks(COMMENT.sub(" ", path.read_text(encoding="utf-8", errors="replace")))
                if CXX.search(text):
                    continue
                found = roots_of(text)
                if found:
                    headers.append(relative)
                    roots |= found
    lines = ["// Gerado por soh/native-sdk/tools/layout_roots.py (SDK v1, D4). Não editar.",
             "#ifdef LSP_LAYOUT_HEADERS"]
    lines += ['#include "%s"' % header for header in sorted(set(headers), key=lambda h: (h != "z64.h", h))]
    lines += ["#else"]
    lines += ["LSP_ROOT(%s)" % name for name in sorted(roots)]
    lines += ["#endif", ""]
    content = "\n".join(lines)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    if not args.out.exists() or args.out.read_text(encoding="utf-8") != content:
        args.out.write_text(content, encoding="utf-8", newline="\n")
    print("layout roots: %d tipos em %d headers" % (len(roots), len(set(headers))))


if __name__ == "__main__":
    main()
