"""SDK v1 (D13): o que o NEI pede ao acesso interno do host ("nei-core") e o pin de cada desvio.

Entradas (todas do build do NEI):
  --names     nomes que a DLL resolve (gen_imports.py --out-names);
  --nei-fork  pasta do sync (extracted/*.c com as tabelas nei_overlay_<arquivo>[] e overlay-report.txt);
  --sdk-root  árvore do host do SDK (fontes para o pin, OotNativePublicSymbols.c, tools/linkspan_source_pin.py).
Saídas:
  --out-list  lista no formato do host (tools/internal-catalog-nei.txt): `name` para nome só resolvido fora do
              catálogo público, `patch <nome> <arquivo>` para cada função sobreposta (os 7 fixos + as do overlay);
  --out-pins  provider/patch-pins.json com o pin de cada `patch`, pelo mesmo normalizador do host.

SDK v1 (N2): a cópia do fork sai no configure (sync.py, árvore do host do nei-core) e o patch-pins.json a cada build
(árvore do host do SDK). Para as duas não se separarem:
  - no configure, logo depois do sync.py: --pin-root <árvore do sync> --out-snapshot <fork-pins.json>
    [--out-depends <lista>] grava os pins das funções que a cópia do fork sobrepõe, tirados da mesma árvore e no
    mesmo momento da cópia, e a lista dos arquivos deles (o CMake os põe em CMAKE_CONFIGURE_DEPENDS nas duas árvores);
  - a cada build: --expect <fork-pins.json> compara os pins da árvore do SDK com os da cópia. Divergiu (host mudou sem
    reconfigurar, ou as duas árvores diferem): apaga o patch-pins.json e falha o build.
"""
import argparse
import json
import os
import re
import sys

# Desvios fixos das glues (fork_glue.cpp: Player_Update/Player_Draw pela tabela do fork, FilterPlayerInput e
# EffectSs_Spawn; kaleido_glue.cpp: os 3 do kaleido). Os do overlay saem das tabelas geradas.
FIXED = ("Player_Update", "Player_Draw", "LinkSpan_FilterPlayerInput", "EffectSs_Spawn",
         "KaleidoScope_DrawItemSelect", "KaleidoScope_UpdateItemEquip", "KaleidoScope_SetupItemEquip")
ACCESS = "nei-core"
TABLE = re.compile(r"NeiOverlayEntry nei_overlay_(\w+)\[\]\s*=\s*\{(.*?)\};", re.S)
ENTRY = re.compile(r'\{\s*"([^"]+)"\s*,')


def overlay_targets(nei_fork):
    """{nome: arquivo do host} das funções do host que o fork sobrepõe (overlay-report.txt, "sobrepostas").

    Entram todas: as que overlay_glue desvia uma a uma (tabelas nei_overlay_*) e as que só a cópia do fork chama
    (z_player.c inteiro entra pelo desvio de Player_Update/Player_Draw). Um pin divergente em qualquer uma recusa
    todos os desvios do NEI: a cópia do fork vale inteira contra um fonte do host.
    """
    targets = {}
    current = None
    with open(os.path.join(nei_fork, "overlay-report.txt"), encoding="utf-8") as f:
        for line in f:
            if not line.strip():
                continue
            if not line[0].isspace():
                current = line.strip()
            elif line.strip().startswith("sobrepostas:"):
                for name in line.split(":", 1)[1].split():
                    if targets.setdefault(name, current) != current:
                        raise ValueError("%s sobreposta em dois arquivos (%s, %s)" % (name, targets[name], current))
    folder = os.path.join(nei_fork, "extracted")
    for file in sorted(os.listdir(folder)):
        if not file.endswith(".c"):
            continue
        with open(os.path.join(folder, file), encoding="utf-8", errors="replace") as f:
            text = f.read()
        for _, body in TABLE.findall(text):
            for lookup in ENTRY.findall(body):
                if lookup not in targets:
                    raise ValueError("%s: desvio %s fora das sobrepostas de overlay-report.txt" % (file, lookup))
    return targets


def patch_pins(sp, root, nei_fork):
    """({nome: arquivo}, {nome: pin}) das funções sobrepostas, com fonte e local dos fixos tirados de `root`."""
    patches = overlay_targets(nei_fork)
    for name in FIXED:
        patches.setdefault(name, sp.locate(root, name))
    return patches, {n: sp.pin(root, path, n) for n, path in patches.items()}


def read_pins(path):
    """{nome: pin} de um JSON no formato de pins_json (patch-pins.json ou fork-pins.json)."""
    with open(path, encoding="utf-8") as f:
        return {row["name"]: row["source_sha256"] for row in json.load(f)}


def write_if_changed(path, content):
    old = open(path, encoding="utf-8").read() if os.path.exists(path) else None
    if old != content:
        os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(content)


def divergences(expected, pins):
    """Linhas legíveis com o que mudou entre os pins da cópia do fork e os da árvore do SDK."""
    out = []
    for name in sorted(set(expected) | set(pins)):
        if name not in pins:
            out.append("%s: na cópia do fork, fora da árvore do SDK" % name)
        elif name not in expected:
            out.append("%s: na árvore do SDK, fora da cópia do fork" % name)
        elif expected[name] != pins[name]:
            out.append("%s: cópia do fork %s, árvore do SDK %s" % (name, expected[name][:12], pins[name][:12]))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--names")
    ap.add_argument("--nei-fork", required=True)
    ap.add_argument("--sdk-root", required=True)
    ap.add_argument("--out-list")
    ap.add_argument("--out-pins")
    ap.add_argument("--pin-root", help="configure: árvore de onde o sync.py tirou a cópia do fork")
    ap.add_argument("--out-snapshot", help="configure: pins da cópia do fork (fork-pins.json)")
    ap.add_argument("--out-depends", help="configure: arquivos do host com funções pinadas, um por linha")
    ap.add_argument("--expect", help="build: fork-pins.json do configure; divergiu, o build falha")
    a = ap.parse_args()
    sys.path.insert(0, os.path.join(a.sdk_root, "tools"))
    import linkspan_source_pin as sp

    if a.out_snapshot:
        if not a.pin_root:
            ap.error("--out-snapshot exige --pin-root")
        try:
            patches, pins = patch_pins(sp, a.pin_root, a.nei_fork)
        except (OSError, ValueError) as e:
            print("gen_internal_list: %s" % e, file=sys.stderr)
            return 1
        write_if_changed(a.out_snapshot, sp.pins_json(pins))
        if a.out_depends:
            write_if_changed(a.out_depends, "".join("%s\n" % p for p in sorted(set(patches.values()))))
        print("nei fork: %d pins da cópia do fork (%s)" % (len(pins), a.pin_root))
        return 0
    if not (a.names and a.out_list and a.out_pins):
        ap.error("--names, --out-list e --out-pins são obrigatórios fora do --out-snapshot")

    public_c = os.path.join(a.sdk_root, "soh", "soh", "native", "OotNativePublicSymbols.c")
    with open(public_c, encoding="utf-8") as f:
        public = set(re.findall(r'\{\s*"([^"]+)"', f.read()))
    with open(a.names, encoding="utf-8") as f:
        names = {line.strip() for line in f if line.strip()}
    try:
        patches, pins = patch_pins(sp, a.sdk_root, a.nei_fork)
        expected = read_pins(a.expect) if a.expect else None
    except (OSError, ValueError) as e:
        print("gen_internal_list: %s" % e, file=sys.stderr)
        return 1
    if expected is not None:
        diff = divergences(expected, pins)
        if diff:
            # Sem patch-pins.json velho no provider: nada empacota um pin que não protege a cópia do fork.
            if os.path.exists(a.out_pins):
                os.remove(a.out_pins)
            print("gen_internal_list: %d pins da árvore do SDK (%s) divergem da cópia do fork feita no configure:"
                  % (len(diff), a.sdk_root), file=sys.stderr)
            for line in diff[:40]:
                print("  " + line, file=sys.stderr)
            if len(diff) > 40:
                print("  ... e mais %d" % (len(diff) - 40), file=sys.stderr)
            print("  reconfigure o nei-core (cmake -S ... -B ...) com a árvore do host igual à do SDK.", file=sys.stderr)
            return 1
    lines = ["# Gerado por nei-core/fork/gen_internal_list.py. Nomes que o NEI pede ao host fora do catálogo",
             "# público e as funções que ele desvia (com o arquivo do pin). O host confere com --check.",
             "access %s" % ACCESS]
    lines += ["name %s" % n for n in sorted(names - public - set(patches))]
    lines += ["patch %s %s" % (n, patches[n]) for n in sorted(patches)]
    text = "\n".join(lines) + "\n"
    for path, content in ((a.out_list, text), (a.out_pins, sp.pins_json(pins))):
        write_if_changed(path, content)
    print("nei internal: %d nomes, %d desvios (%d fixos + %d do overlay)" % (
        len(names - public - set(patches)), len(patches), len(FIXED), len(patches) - len(FIXED)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
