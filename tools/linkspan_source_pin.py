"""SDK v1 (D13): pin por função = SHA-256 do fonte normalizado da definição da função no host.

Um normalizador só, usado nos dois lados: o host (tools/gen-internal-catalog.py, a cada build) e o build do provider
(nei-core: patch-pins.json). Os dois calculam o mesmo hash para o mesmo fonte.

Normalização:
  1. tira comentários // e /* */ (sem tocar em literais de string e de caractere);
  2. acha cada definição de topo da função (nome seguido de '(' ... ')' e '{' no nível 0 de chaves), do fim da
     declaração anterior (';', '}' ou linha de pré-processador) até a '}' que fecha o corpo;
  3. junta as definições na ordem do arquivo (variantes de #if contam todas), troca toda sequência de espaço por um
     espaço e corta as pontas;
  4. SHA-256 do UTF-8.
Muda o pin: qualquer mudança no texto da função fora de comentário e espaço. Não muda: comentário, indentação,
quebra de linha, outra função, outro arquivo.

Uso:
  python linkspan_source_pin.py pin   --root <host> --file <caminho relativo> --name <função>
  python linkspan_source_pin.py pins  --root <host> --list <lista> --out <patch-pins.json>
  python linkspan_source_pin.py locate --root <host> --name <função>
Lista: uma entrada por linha; `patch <nome> <arquivo>` é desviável; `name <nome>` só resolve; `access <lista>` dá o
nome da lista; '#' comenta. <nome> pode ser "arquivo.c!Funcao".
"""
import argparse
import functools
import hashlib
import json
import os
import re
import sys

SOURCE_DIRS = ("soh/src", "soh/soh")
SOURCE_EXT = (".c", ".cpp")


def strip_comments(text):
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == "/" and i + 1 < n and text[i + 1] == "/":
            j = text.find("\n", i)
            i = n if j < 0 else j
        elif c == "/" and i + 1 < n and text[i + 1] == "*":
            j = text.find("*/", i + 2)
            out.append(" ")
            i = n if j < 0 else j + 2
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c:
                if text[j] == "\\":
                    j += 1
                elif text[j] == "\n":
                    break
                j += 1
            out.append(text[i:j + 1])
            i = j + 1
        else:
            out.append(c)
            i += 1
    return "".join(out)


def _skip_literal(text, i):
    q = text[i]
    j = i + 1
    while j < len(text) and text[j] != q:
        if text[j] == "\\":
            j += 1
        elif text[j] == "\n":
            break
        j += 1
    return j + 1


def _preprocessor_lines(text):
    """Intervalos [início, fim) das linhas de pré-processador (com continuação '\\')."""
    spans = []
    pos = 0
    for line in text.splitlines(keepends=True):
        start = pos
        pos += len(line)
        if spans and spans[-1][2]:
            spans[-1] = (spans[-1][0], pos, line.rstrip("\r\n").endswith("\\"))
            continue
        if line.lstrip().startswith("#"):
            spans.append((start, pos, line.rstrip("\r\n").endswith("\\")))
    return [(a, b) for a, b, _ in spans]


IDENT = re.compile(r"[A-Za-z_]\w*")
TRANSPARENT = re.compile(r'extern\s*"C(\+\+)?"|namespace(\s+[\w:]+)?')


def definitions(text, name):
    """Textos das definições de topo de `name` em `text` (já sem comentários), na ordem do arquivo."""
    return all_definitions(text).get(name, [])


def all_definitions(text):
    """{nome: [textos das definições de topo]} de `text` (já sem comentários), numa passada só."""
    pre = _preprocessor_lines(text)
    in_pre = bytearray(len(text) + 1)
    for a, b in pre:
        for k in range(a, b):
            in_pre[k] = 1
    found = {}
    depth = 0
    stack = []
    decl_start = 0
    i, n = 0, len(text)
    while i < n:
        if in_pre[i]:
            j = i
            while j < n and in_pre[j]:
                j += 1
            if depth == 0:
                decl_start = j
            i = j
            continue
        c = text[i]
        if c in "\"'":
            i = _skip_literal(text, i)
            continue
        if c == "{":
            # extern "C" { e namespace X { não abrem escopo de função: o que vem dentro continua no topo.
            transparent = depth == 0 and TRANSPARENT.fullmatch(text[decl_start:i].strip()) is not None
            stack.append(transparent)
            if transparent:
                decl_start = i + 1
            else:
                depth += 1
        elif c == "}":
            if stack and stack.pop():
                decl_start = i + 1
            else:
                depth -= 1
                if depth == 0:
                    decl_start = i + 1
        elif c == ";" and depth == 0:
            decl_start = i + 1
        elif depth == 0 and (c.isalpha() or c == "_"):
            m = IDENT.match(text, i)
            if i == 0 or not (text[i - 1].isalnum() or text[i - 1] == "_"):
                j = m.end()
                while j < n and text[j] in " \t\r\n":
                    j += 1
                if j < n and text[j] == "(":
                    end = _definition_end(text, j, in_pre)
                    if end:
                        found.setdefault(m.group(0), []).append(text[decl_start:end])
                        decl_start = end
                        i = end
                        continue
            i = m.end()
            continue
        i += 1
    return found


def _definition_end(text, paren, in_pre):
    """Depois de '(' em `paren`: fecha os parênteses e, se vier '{', devolve o índice após a '}' do corpo."""
    n = len(text)
    level = 0
    i = paren
    while i < n:
        c = text[i]
        if c in "\"'":
            i = _skip_literal(text, i)
            continue
        if c == "(":
            level += 1
        elif c == ")":
            level -= 1
            if level == 0:
                break
        elif c in ";{}" and level == 0:
            return None
        i += 1
    else:
        return None
    i += 1
    while i < n and (text[i] in " \t\r\n" or in_pre[i]):
        i += 1
    if i >= n or text[i] != "{":
        return None
    depth = 0
    while i < n:
        if in_pre[i]:
            i += 1
            continue
        c = text[i]
        if c in "\"'":
            i = _skip_literal(text, i)
            continue
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return i + 1
        i += 1
    return None


def normalize(defs):
    return re.sub(r"\s+", " ", "\n".join(defs)).strip()


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


def split_lookup(name):
    """'arquivo.c!Funcao' -> ('arquivo.c', 'Funcao'); 'Funcao' -> (None, 'Funcao')."""
    if "!" in name:
        f, short = name.split("!", 1)
        return f, short
    return None, name


@functools.lru_cache(maxsize=64)
def _index(path):
    return all_definitions(strip_comments(read(path)))


def pin(root, relpath, name):
    _, short = split_lookup(name)
    defs = _index(os.path.join(root, relpath)).get(short, [])
    if not defs:
        raise ValueError("%s: definição de %s não encontrada" % (relpath, short))
    return hashlib.sha256(normalize(defs).encode("utf-8")).hexdigest()


def locate(root, name):
    """Arquivo (relativo, com '/') que define a função; exige definição única entre os fontes do host."""
    qualifier, short = split_lookup(name)
    pattern = re.compile(r"\b%s\s*\(" % re.escape(short))
    hits = []
    for base in SOURCE_DIRS:
        for folder, _, files in os.walk(os.path.join(root, base)):
            for file in files:
                if not file.endswith(SOURCE_EXT) or (qualifier and file != qualifier):
                    continue
                path = os.path.join(folder, file)
                text = read(path)
                if not pattern.search(text):
                    continue
                if definitions(strip_comments(text), short):
                    hits.append(os.path.relpath(path, root).replace("\\", "/"))
    if len(hits) != 1:
        raise ValueError("%s: %d definições no host (%s)" % (name, len(hits), ", ".join(sorted(hits)[:5])))
    return hits[0]


def read_list(path):
    """Devolve (nome da lista, {nome: arquivo ou None}) de uma lista de acesso interno."""
    access, entries = None, {}
    for number, raw in enumerate(read(path).splitlines(), 1):
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        parts = line.split()
        if parts[0] == "access" and len(parts) == 2:
            access = parts[1]
        elif parts[0] == "name" and len(parts) == 2:
            entries.setdefault(parts[1], None)
        elif parts[0] == "patch" and len(parts) == 3:
            entries[parts[1]] = parts[2]
        else:
            raise ValueError("%s:%d: linha inválida: %s" % (path, number, raw))
    if not access:
        raise ValueError("%s: falta a linha 'access <nome>'" % path)
    return access, entries


def pins_json(pins):
    """Formato fixo de patch-pins.json (o core aceita só esta forma de JSON)."""
    rows = ['  {"name": %s, "source_sha256": "%s"}' % (json.dumps(n), p) for n, p in sorted(pins.items())]
    return "[\n" + ",\n".join(rows) + ("\n" if rows else "") + "]\n"


def main(argv=None):
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    a = sub.add_parser("pin")
    a.add_argument("--root", required=True)
    a.add_argument("--file", required=True)
    a.add_argument("--name", required=True)
    b = sub.add_parser("pins")
    b.add_argument("--root", required=True)
    b.add_argument("--list", required=True)
    b.add_argument("--out", required=True)
    c = sub.add_parser("locate")
    c.add_argument("--root", required=True)
    c.add_argument("--name", required=True)
    args = ap.parse_args(argv)
    try:
        if args.cmd == "pin":
            print(pin(args.root, args.file, args.name))
        elif args.cmd == "locate":
            print(locate(args.root, args.name))
        else:
            _, entries = read_list(args.list)
            pins = {n: pin(args.root, f, n) for n, f in entries.items() if f}
            text = pins_json(pins)
            if not os.path.exists(args.out) or read(args.out) != text:
                with open(args.out, "w", encoding="utf-8", newline="\n") as f:
                    f.write(text)
            print("patch-pins: %d funções" % len(pins))
    except (OSError, ValueError) as e:
        print("linkspan_source_pin: %s" % e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
