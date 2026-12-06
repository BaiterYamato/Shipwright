"""SDK v1 (D13): catálogo interno do host, gerado a cada build a partir de uma lista de acesso interno.

A lista (tools/internal-catalog-nei.txt, gerada pelo build do NEI com nei-core/fork/gen_internal_list.py) diz o que um
provider com `internal_access = "<lista>"` pode pedir fora do catálogo público:
  access <lista>             nome da lista;
  name <nome>                só resolve (por soh.symbols, que o host confere contra o próprio executável);
  patch <nome> <arquivo>     resolve e pode ser desviado; o pin é o SHA-256 do fonte normalizado da função no host
                             (tools/linkspan_source_pin.py, o mesmo normalizador que o provider usa no patch-pins.json).

Saída (--out-c): tabela C em ordem de strcmp com {nome, pin ou NULL} e o nome da lista, lida por
soh/soh/native/OotNativeInternalCatalogLookup.cpp. Só regrava se o conteúdo mudou.

--check-provider <lista do provider>: confere se este host oferece tudo o que o provider pede (mesma lista, todo
`name`/`patch` presente aqui; `patch` dele precisa ser `patch` aqui). Sai 1 com a primeira falta.
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import linkspan_source_pin as sp  # noqa: E402


def c_string(text):
    out = ['"']
    for ch in text:
        if ch in '"\\':
            out.append("\\" + ch)
        elif 32 <= ord(ch) < 127:
            out.append(ch)
        else:
            raise ValueError("nome com caractere fora de ASCII imprimível: %r" % text)
    out.append('"')
    return "".join(out)


def strcmp_key(name):
    return name.encode("utf-8")


def build(root, list_path):
    access, entries = sp.read_list(list_path)
    rows = []
    for name in sorted(entries, key=strcmp_key):
        path = entries[name]
        rows.append((name, sp.pin(root, path, name) if path else None))
    return access, rows


def render(access, rows, list_rel):
    lines = [
        "/* Gerado por tools/gen-internal-catalog.py a partir de %s; arquivo gerado. */" % list_rel,
        '#include "OotNativeInternalCatalog.h"',
        "",
        "const char LinkSpan_InternalAccess[] = %s;" % c_string(access),
        "const LinkSpanInternalSymbol LinkSpan_InternalSymbols[] = {",
    ]
    for name, pin in rows:
        lines.append("    { %s, %s }," % (c_string(name), c_string(pin) if pin else "0"))
    if not rows:
        lines.append("    { 0, 0 },")
    lines += [
        "};",
        "const size_t LinkSpan_InternalSymbolCount = %d;" % len(rows),
        "",
    ]
    return "\n".join(lines)


def check_provider(host_list, provider_list):
    host_access, host = sp.read_list(host_list)
    access, wanted = sp.read_list(provider_list)
    if access != host_access:
        return "o provider pede a lista '%s'; este host oferece '%s'" % (access, host_access)
    for name in sorted(wanted):
        if name not in host:
            return "'%s' não está na lista '%s' do host" % (name, host_access)
        if wanted[name] and not host[name]:
            return "'%s' é desviado pelo provider, mas a lista do host não o marca como patch" % name
        if wanted[name] and wanted[name] != host[name]:
            return "'%s': arquivo do pin difere (host %s, provider %s)" % (name, host[name], wanted[name])
    return None


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", required=True, help="raiz do host (fontes em soh/src e soh/soh)")
    ap.add_argument("--list", required=True)
    ap.add_argument("--out-c")
    ap.add_argument("--check-provider")
    a = ap.parse_args(argv)
    try:
        if a.check_provider:
            problem = check_provider(a.list, a.check_provider)
            if problem:
                print("gen-internal-catalog: %s" % problem, file=sys.stderr)
                return 1
            print("gen-internal-catalog: o host oferece tudo o que %s pede" % os.path.basename(a.check_provider))
        if a.out_c or not a.check_provider:
            access, rows = build(a.root, a.list)
            pins = sum(1 for _, pin in rows if pin)
            if a.out_c:
                text = render(access, rows, os.path.relpath(a.list, a.root).replace("\\", "/"))
                old = sp.read(a.out_c) if os.path.exists(a.out_c) else None
                if old != text:
                    os.makedirs(os.path.dirname(os.path.abspath(a.out_c)), exist_ok=True)
                    with open(a.out_c, "w", encoding="utf-8", newline="\n") as f:
                        f.write(text)
            print("catálogo interno '%s': %d nomes, %d com pin" % (access, len(rows), pins))
    except (OSError, ValueError) as e:
        print("gen-internal-catalog: %s" % e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
