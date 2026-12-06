"""SDK v1 (SDK-V1-API, D3/D6/D7/D2): stability levels and the loader fixes list stay complete and consistent.

Checks, from the sources only (no build, no game):
- every OoT hook point and service name published in soh/soh/native and soh/native-sdk/include has a level in
  oot_api_levels.h, and every level there names a published item;
- every ShipNativeRuntime member has a level in ship_api_stability.h;
- D3: no item whose payload or table carries a game pointer is STABLE; the four D3 hooks and the environment
  service are EXPERIMENTAL;
- docs/sdk-api-levels.md and its pt-BR copy list every hook and service with the same level as the header;
- docs/loader-fixes.md and its pt-BR copy list the fixes decided in D2/D9/D10/D16, with a status each.

Usage: test_api_levels.py --source <repo root>
"""

import argparse
import pathlib
import re
import sys

LEVELS = {"LINKSPAN_API_STABLE": "stable", "LINKSPAN_API_EXPERIMENTAL": "experimental",
          "LINKSPAN_API_INTERNAL": "internal"}
DOC_LEVELS = {"stable": "stable", "experimental": "experimental", "internal": "internal",
              "estável": "stable", "interno": "internal"}

# Items whose payload or table carries a pointer to a game struct (surface audit SUPERFICIE.json
# payload_pointers, plus the LightInfo returned by linkspan.oot.lights). D3 forbids them at STABLE.
GAME_POINTER_ITEMS = {
    "oot.actor.damage", "oot.actor.draw", "oot.actor.init", "oot.actor.update", "oot.graphics.effect",
    "oot.graphics.world_draw", "oot.input.pad", "oot.light.fairy", "oot.light.point_color", "oot.play.destroy",
    "oot.play.draw_end", "oot.play.update", "oot.player.action", "oot.player.ledge_grab_allowed",
    "oot.player.limb_draw", "oot.player.limb_transform", "oot.player.mask_draw", "oot.player.roll_allowed",
    "oot.player.update_end", "oot.player.voice_sfx", "oot.render.actor_draw", "oot.render.file_select_sky",
    "oot.render.sky", "oot.render.sky_clouds", "oot.render.sky_gradient", "oot.render.world_lights",
    "oot.room.actors", "linkspan.oot.environment", "linkspan.oot.lights", "linkspan.oot.actors",
    "linkspan.oot.camera", "linkspan.oot.colliders", "linkspan.oot.engine", "linkspan.oot.fog",
    "linkspan.oot.fog_box", "linkspan.oot.movement", "linkspan.oot.player-body", "linkspan.oot.render",
    "linkspan.oot.scene_query", "linkspan.oot.skeletons",
}
D3_EXPERIMENTAL = {"oot.graphics.effect", "oot.graphics.world_draw", "oot.light.fairy",
                   "oot.player.limb_transform", "linkspan.oot.environment"}
# Fixes the loader-fixes list must carry (D2, D9, D10, D16), by a word that must appear in the row.
REQUIRED_FIXES = ["setlocale", "heap", "BGCHECK_SCENE", "tex2D3PointFilter", "horseData", "C button"]
REQUIRED_FIXES_PT = ["setlocale", "heap", "BGCHECK_SCENE", "tex2D3PointFilter", "horseData", "botão C"]
FIX_STATUS = {"in host", "in SAVECOMPAT", "awaiting user decision", "no host", "na SAVECOMPAT",
              "aguarda decisão do usuário"}

NAME_DEFINE = re.compile(r'^\s*#define\s+(LINKSPAN_OOT_\w+)\s+"((?:oot|linkspan\.oot)\.[^"]+)"', re.M)
LEVEL_DEFINE = re.compile(r"^\s*#define\s+(\w+)_STABILITY\s+(LINKSPAN_API_\w+)", re.M)
RUNTIME_MEMBER = re.compile(r"\(SHIP_NATIVE_CALL\s*\*\s*(\w+)\)")
DOC_ROW = re.compile(r"^\|\s*`([a-z][\w.\-]*)`\s*\|\s*([^|]+?)\s*\|", re.M)
# D3 (PARECER-API A4): derive game-pointer violations directly from header signatures, so a new
# hook or service carrying a game pointer cannot pass as STABLE even if absent from GAME_POINTER_ITEMS.
GAME_POINTER_RE = re.compile(
    r"\b(?:PlayState|Actor|Player|SaveContext|LightInfo|GraphicsContext|CollisionContext|Gfx|EnItem00)\s*\*"
    r"|\bvoid\s*\*\s*(?:play_state|actor|player|save_ctx|gfx_ctx|light_info)\b"
)


def strip_comments(src: str) -> str:
    src = re.sub(r"/\*.*?\*/", " ", src, flags=re.S)
    return re.sub(r"//[^\n]*", "", src)


def read(path: pathlib.Path) -> str:
    return path.read_text(encoding="utf-8").replace("\r\n", "\n")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", required=True, type=pathlib.Path)
    args = parser.parse_args()
    root = args.source
    failures = []

    published = {}  # macro -> name
    header_game_pointers = set()
    for folder in (root / "soh/soh/native", root / "soh/native-sdk/include"):
        for header in sorted(folder.glob("*.h")):
            clean = strip_comments(read(header))
            defs = list(NAME_DEFINE.finditer(clean))
            for idx, match in enumerate(defs):
                macro, name = match.group(1), match.group(2)
                published[macro] = name
                if len(defs) == 1:
                    section = clean
                else:
                    start = match.start()
                    end = defs[idx + 1].start() if idx + 1 < len(defs) else len(clean)
                    section = clean[start:end]
                if GAME_POINTER_RE.search(section):
                    header_game_pointers.add(name)

    levels_text = read(root / "soh/soh/native/oot_api_levels.h")
    levels = {}
    for macro, level in LEVEL_DEFINE.findall(levels_text):
        if level not in LEVELS:
            failures.append(f"oot_api_levels.h: {macro}_STABILITY has unknown level {level}")
            continue
        if macro in levels:
            failures.append(f"oot_api_levels.h: {macro}_STABILITY defined twice")
        levels[macro] = LEVELS[level]

    by_name = {}
    for macro, name in published.items():
        if macro not in levels:
            failures.append(f"{name} ({macro}) has no level in oot_api_levels.h")
        else:
            by_name[name] = levels[macro]
    for macro in levels:
        if macro not in published and macro != "LINKSPAN_OOT_PUBLIC_SYMBOLS":
            failures.append(f"oot_api_levels.h: {macro}_STABILITY names no published hook or service")

    all_game_pointers = GAME_POINTER_ITEMS | header_game_pointers
    for name, level in sorted(by_name.items()):
        if name in all_game_pointers and level == "stable":
            failures.append(f"D3: {name} carries a game pointer but is STABLE")
    for name in sorted(D3_EXPERIMENTAL):
        if by_name.get(name) != "experimental":
            failures.append(f"D3: {name} must be EXPERIMENTAL (is {by_name.get(name)})")

    abi = read(root / "extern/ship-lua/include/shiplua/native/ship_native_abi.h")
    runtime = re.search(r"typedef struct ShipNativeRuntime \{(.*?)\} ShipNativeRuntime;", abi, re.S)
    stability = read(root / "extern/ship-lua/include/shiplua/native/ship_api_stability.h")
    runtime_levels = dict(LEVEL_DEFINE.findall(stability))
    if not runtime:
        failures.append("ship_native_abi.h: ShipNativeRuntime not found")
    else:
        for member in RUNTIME_MEMBER.findall(runtime.group(1)):
            key = f"SHIP_NATIVE_RUNTIME_{member.upper()}"
            if runtime_levels.get(key) not in LEVELS:
                failures.append(f"ship_api_stability.h: runtime member {member} has no level")
    if '#include "ship_api_stability.h"' not in abi:
        failures.append("ship_native_abi.h does not include ship_api_stability.h")

    for doc in ("docs/sdk-api-levels.md", "docs/sdk-api-levels.pt-BR.md"):
        rows = {}
        for name, cell in DOC_ROW.findall(read(root / doc)):
            word = cell.strip().strip("*").strip().lower()
            if word in DOC_LEVELS:
                rows[name] = DOC_LEVELS[word]
        for name, level in sorted(by_name.items()):
            if name not in rows:
                failures.append(f"{doc}: {name} is not listed")
            elif rows[name] != level:
                failures.append(f"{doc}: {name} is {rows[name]}, header says {level}")

    for doc, required in (("docs/loader-fixes.md", REQUIRED_FIXES), ("docs/loader-fixes.pt-BR.md", REQUIRED_FIXES_PT)):
        text = read(root / doc)
        table = [line for line in text.splitlines() if re.match(r"^\|\s*LF-\d+", line)]
        if not table:
            failures.append(f"{doc}: no LF-n rows")
        for line in table:
            cells = [cell.strip() for cell in line.strip("|").split("|")]
            if cells[-1].strip("* ") not in FIX_STATUS:
                failures.append(f"{doc}: {cells[0]} has status {cells[-1]!r}")
        for word in required:
            if not any(word in line for line in table):
                failures.append(f"{doc}: no row for {word}")

    for failure in failures:
        print("FAILED:", failure)
    if failures:
        return 1
    stable = sum(1 for level in by_name.values() if level == "stable")
    print(f"api levels: OK ({len(by_name)} hooks/services, {stable} stable; "
          f"{len(runtime_levels)} runtime members; loader fixes listed)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
