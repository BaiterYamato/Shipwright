"""SDK v1 (D4): o layout id é portátil e cobre os tipos do libultraship.

Recompila a sonda (tools/layout_table.cpp) fora do build do host, num diretório temporário com outro caminho, só
com os include dirs/definições do OotNativeSdk.cmake, e compara o SHA-256 da tabela com OOT_NATIVE_LAYOUT_ID:
  same      outro diretório de build                              -> mesmo id e mesma tabela
  comment   cópia de soh/include com comentário e formatação novos -> mesmo id (outro caminho de fonte, inclusive)
  lus-field cópia do include do libultraship com um campo a mais   -> id diferente, só nos tipos afetados
  pack      empacotamento 2 nos headers do jogo (LSP_LAYOUT_PACK)  -> id diferente
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import sys
import subprocess
import tempfile

SDK_LIST = r"set\({name} \[==\[(.*?)\]==\]\)"


def run(*command):
    result = subprocess.run([str(arg) for arg in command], capture_output=True, text=True, encoding="utf-8",
                            errors="replace", timeout=900)
    if result.returncode:
        raise RuntimeError(f"{command}\n{result.stdout[-4000:]}\n{result.stderr[-4000:]}")
    return result.stdout


def norm(path):
    return os.path.normpath(str(path)).replace("\\", "/").rstrip("/")


def sdk_value(text, name):
    match = re.search(SDK_LIST.format(name=name), text, re.S)
    if not match:
        raise AssertionError(f"OotNativeSdk.cmake sem {name}")
    return match.group(1)


def table_types(table):
    types, current = {}, None
    for line in table.splitlines():
        if line.startswith("type "):
            current = line.split()[1]
            types[current] = [line]
        elif current and line.startswith("  "):
            types[current].append(line)
    return types


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sdk", type=Path, required=True)
    parser.add_argument("--table", type=Path, required=True, help="tabela do build do host")
    parser.add_argument("--project", type=Path, required=True)
    parser.add_argument("--probe-source", type=Path, required=True)
    parser.add_argument("--roots-script", type=Path, required=True)
    parser.add_argument("--source-root", type=Path, required=True)
    parser.add_argument("--sdk-source", type=Path, required=True)
    parser.add_argument("--lus-header", required=True, help="header do libultraship a mutar (relativo a include/)")
    parser.add_argument("--lus-type", required=True, help="tipo do libultraship que tem de aparecer na tabela")
    parser.add_argument("--lus-anchor", required=True, help="regex do campo onde entra o campo novo")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--cmake", required=True)
    parser.add_argument("--generator", default="Visual Studio 17 2022")
    args = parser.parse_args()
    generator = ["-G", args.generator, "-A", "x64"] if args.generator.startswith("Visual Studio") else \
        ["-G", args.generator, "-DCMAKE_BUILD_TYPE=Release"]
    sdk_text = args.sdk.read_text(encoding="utf-8")
    expected = sdk_value(sdk_text, "OOT_NATIVE_LAYOUT_ID")
    includes = [entry for entry in sdk_value(sdk_text, "OOT_NATIVE_INCLUDE_DIRS").split(";") if entry]
    definitions = sdk_value(sdk_text, "OOT_NATIVE_COMPILE_DEFINITIONS")
    host_table = args.table.read_bytes().replace(b"\r\n", b"\n")
    if hashlib.sha256(host_table).hexdigest() != expected:
        raise AssertionError("tabela do host não bate com OOT_NATIVE_LAYOUT_ID")
    host_types = table_types(host_table.decode())
    if args.lus_type not in host_types:
        raise AssertionError(f"cobertura: tipo do libultraship {args.lus_type} ausente da tabela do host")
    soh_include = norm(args.source_root / "soh" / "include")
    lus_include = norm(args.source_root / "libultraship" / "include")
    results = {"expected": expected, "host_types": len(host_types), "scenarios": {}}

    with tempfile.TemporaryDirectory(prefix="linkspan layout id ") as temporary:
        work = Path(temporary)

        def probe(name, replace=None, soh_root=soh_include, extra=""):
            root = work / name
            mapped = []
            for entry in includes:
                value = norm(entry)
                for old, new in (replace or {}).items():
                    if value == old or value.startswith(old + "/"):
                        value = new + value[len(old):]
                mapped.append(value)
            roots_dir = root / "roots"
            run(sys.executable, "-I", args.roots_script, "--out", roots_dir / "oot_layout_probe.inc",
                "--root", f"{soh_root}=**/*.h", "--exclude", "libc", "--exclude", "tables",
                "--root", f"{norm(args.source_root / 'soh' / 'soh' / 'native')}=*.h",
                "--root", f"{norm(args.source_root / 'soh' / 'native-sdk' / 'include')}=*.h",
                "--root", f"{norm(args.sdk_source / 'include')}=shiplua/native/*.h")
            sdk = root / "sdk.cmake"
            sdk.write_text("set(LSP_INCLUDE_DIRS [==[%s]==])\nset(LSP_COMPILE_DEFINITIONS [==[%s]==])\n"
                           "set(LSP_EXTRA_OPTIONS [==[%s]==])\n" % (";".join(mapped), definitions, extra),
                           encoding="utf-8")
            build = root / "b u i l d"
            run(args.cmake, "-S", args.project, "-B", build, *generator, f"-DLSP_SDK={norm(sdk)}",
                f"-DLSP_ROOTS_DIR={norm(roots_dir)}", f"-DLSP_PROBE_SOURCE={norm(args.probe_source)}")
            run(args.cmake, "--build", build, "--config", "Release")
            exe = next(build.rglob("layout_probe.exe"))
            table_path = root / "table.txt"
            print(run(exe, table_path).strip())
            table = table_path.read_bytes().replace(b"\r\n", b"\n")
            layout = hashlib.sha256(table).hexdigest()
            changed = sorted(name for name, lines in table_types(table.decode()).items()
                             if host_types.get(name) != lines)
            changed += sorted(name for name in host_types if name not in table_types(table.decode()))
            results["scenarios"][name] = {"build_dir": norm(build), "layout_id": layout,
                                          "same_as_host": layout == expected, "changed_types": changed,
                                          "changed_count": len(changed)}
            print(f"{name}: {layout} ({'igual' if layout == expected else 'diferente'}; "
                  f"{len(changed)} tipos mudaram) em {norm(build)}")
            return layout, table

        layout, table = probe("same")
        if layout != expected or table != host_table:
            raise AssertionError("outro diretório de build deu outro id/tabela")

        soh_copy = work / "fonte copiada" / "include"
        shutil.copytree(soh_include, soh_copy)
        math = soh_copy / "z64math.h"
        text = math.read_text(encoding="utf-8")
        mutated = "/* SDK-V1-LAYOUT: comentário novo */\n\n" + re.sub(r"\{\n", "{   // comentário\n\n", text, count=3)
        mutated = mutated.replace("    ", "\t", 5)
        if mutated == text:
            raise AssertionError("mutação de comentário não alterou o header")
        math.write_text(mutated, encoding="utf-8")
        layout, _ = probe("comment", {soh_include: norm(soh_copy)}, soh_root=norm(soh_copy))
        if layout != expected:
            raise AssertionError("comentário/formatação mudou o id")

        lus_copy = work / "lus copiado" / "include"
        shutil.copytree(lus_include, lus_copy)
        header = lus_copy / args.lus_header
        text = header.read_text(encoding="utf-8")
        mutated, count = re.subn(args.lus_anchor, lambda m: m.group(0) + " unsigned int lspMutation;", text, count=1)
        if count != 1:
            raise AssertionError(f"âncora {args.lus_anchor!r} não achada em {args.lus_header}")
        header.write_text(mutated, encoding="utf-8")
        layout, _ = probe("lus-field", {lus_include: norm(lus_copy)})
        if layout == expected or args.lus_type not in results["scenarios"]["lus-field"]["changed_types"]:
            raise AssertionError(f"campo novo em {args.lus_type} não mudou o id")

        layout, _ = probe("pack", extra="/DLSP_LAYOUT_PACK=2")
        if layout == expected:
            raise AssertionError("pack(2) não mudou o id")

    args.output.mkdir(parents=True, exist_ok=True)
    (args.output / "layout-id-test.json").write_text(json.dumps(results, indent=1, ensure_ascii=False),
                                                     encoding="utf-8")
    print(f"layout id portátil {expected[:12]}: mesmo id em outro build e com comentários; muda com campo LUS "
          f"({args.lus_type}) e com empacotamento")


if __name__ == "__main__":
    main()
