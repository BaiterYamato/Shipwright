"""SDK v1 (D13): o que o NEI pede ao acesso interno do host ("nei-core") e o pin de cada desvio.

Entradas (todas do build do NEI):
  --names     nomes que a DLL resolve (gen_imports.py --out-names);
  --nei-fork  pasta do sync (extracted/*.c com as tabelas nei_overlay_<arquivo>[] e overlay-report.txt);
  --sdk-root  árvore do host do SDK (fontes para o pin, OotNativePublicSymbols.c, tools/linkspan_source_pin.py).
Saídas:
  --out-list  lista no formato do host (tools/internal-catalog-nei.txt): `name` para nome só resolvido fora do
              catálogo público, `patch <nome> <arquivo>` para cada função sobreposta (os 7 fixos + as do overlay);
  --out-pins  provider/patch-pins.json com o pin de cada `patch`, pelo mesmo normalizador do host.
"""
import argparse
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


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--names", required=True)
    ap.add_argument("--nei-fork", required=True)
    ap.add_argument("--sdk-root", required=True)
    ap.add_argument("--out-list", required=True)
    ap.add_argument("--out-pins", required=True)
    a = ap.parse_args()
    sys.path.insert(0, os.path.join(a.sdk_root, "tools"))
    import linkspan_source_pin as sp

    public_c = os.path.join(a.sdk_root, "soh", "soh", "native", "OotNativePublicSymbols.c")
    with open(public_c, encoding="utf-8") as f:
        public = set(re.findall(r'\{\s*"([^"]+)"', f.read()))
    with open(a.names, encoding="utf-8") as f:
        names = {line.strip() for line in f if line.strip()}
    try:
        patches = overlay_targets(a.nei_fork)
        for name in FIXED:
            patches.setdefault(name, sp.locate(a.sdk_root, name))
        pins = {n: sp.pin(a.sdk_root, path, n) for n, path in patches.items()}
    except (OSError, ValueError) as e:
        print("gen_internal_list: %s" % e, file=sys.stderr)
        return 1
    lines = ["# Gerado por nei-core/fork/gen_internal_list.py. Nomes que o NEI pede ao host fora do catálogo",
             "# público e as funções que ele desvia (com o arquivo do pin). O host confere com --check.",
             "access %s" % ACCESS]
    lines += ["name %s" % n for n in sorted(names - public - set(patches))]
    lines += ["patch %s %s" % (n, patches[n]) for n in sorted(patches)]
    text = "\n".join(lines) + "\n"
    for path, content in ((a.out_list, text), (a.out_pins, sp.pins_json(pins))):
        old = open(path, encoding="utf-8").read() if os.path.exists(path) else None
        if old != content:
            os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
            with open(path, "w", encoding="utf-8", newline="\n") as f:
                f.write(content)
    print("nei internal: %d nomes, %d desvios (%d fixos + %d do overlay)" % (
        len(names - public - set(patches)), len(patches), len(FIXED), len(patches) - len(FIXED)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
