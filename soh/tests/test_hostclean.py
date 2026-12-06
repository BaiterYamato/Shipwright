"""SDK v1 (SDK-V1-HOSTCLEAN, D5): the host carries no free camera and no scene-specific fog path.

Checks the built soh.exe and the sources it came from:
- no free-camera hook, lease owner, log tag or console toggle in the binary;
- no Kokiri air/beam/shaft CVar in the binary;
- Mouse.cpp is the Shipwright 9.3.0 blob (git object b5141c80...), so no hook is installed without a mod;
- the fog host, the world pass, the D3D11 renderer and the fog shader keep no scene rule or opening coordinates;
- the free-camera headers are gone.

Usage: test_hostclean.py --exe <soh.exe> --source <repo root>
       test_hostclean.py --selftest-eol --source <repo root>
"""

import argparse
import hashlib
import pathlib
import re
import sys

UPSTREAM_MOUSE_BLOB = "b5141c8099cf17c4fd300d124d02fb40af206691"

BINARY_FORBIDDEN = [
    "[FlyCamera]",
    "soh.debug.fly-camera",
    "FlyCameraToggle",
    "FogreKokiri",
]

SOURCE_FORBIDDEN = {
    "soh/soh/Enhancements/controls/Mouse.cpp": ["FlyCamera", "flyCamera"],
    "soh/soh/native/OotNativeViewGame.cpp": ["SCENE_KOKIRI_FOREST", "FogreKokiri", "KokiriAir"],
    "soh/soh/Enhancements/Graphics/ShaderPacks/WorldPass.cpp": ["FogreKokiri", "KokiriAir"],
    "libultraship/src/fast/Fast3dWindow.cpp": ["FlyCamera"],
    "libultraship/src/fast/backends/gfx_direct3d11.cpp": ["FogreKokiri", "KokiriAir"],
    "libultraship/src/fast/backends/fog_volume_shader.h": ["Kokiri", "1100.0", "405.0", "285.0"],
    "libultraship/include/fast/fog_air_profile.h": ["Kokiri"],
}

REMOVED = [
    "soh/soh/Enhancements/controls/FlyCamera.h",
    "libultraship/include/fast/FlyCameraInput.h",
]


def git_blob_sha1(data: bytes) -> str:
    """Blob id as git stores it. A checkout with core.autocrlf=true (or a copy made
    outside git) has CRLF on disk while the blob has LF, so line endings are
    normalized first (SDK-V1-API, review I1)."""
    data = data.replace(b"\r\n", b"\n")
    return hashlib.sha1(b"blob %d\0" % len(data) + data).hexdigest()


def selftest_eol(source: pathlib.Path) -> int:
    """The Mouse.cpp check gives the same answer for LF and CRLF copies of the file."""
    mouse = (source / "soh/soh/Enhancements/controls/Mouse.cpp").read_bytes()
    lf = mouse.replace(b"\r\n", b"\n")
    crlf = lf.replace(b"\n", b"\r\n")
    results = {"lf": git_blob_sha1(lf), "crlf": git_blob_sha1(crlf), "disk": git_blob_sha1(mouse)}
    failures = [f"{kind}: {blob}" for kind, blob in results.items() if blob != UPSTREAM_MOUSE_BLOB]
    if b"\r\n" not in crlf:
        failures.append("crlf copy has no CRLF")
    if git_blob_sha1(lf + b"// changed\n") == UPSTREAM_MOUSE_BLOB:
        failures.append("a changed Mouse.cpp still matches the 9.3.0 blob")
    for failure in failures:
        print("FAILED:", failure)
    if failures:
        return 1
    print(f"hostclean eol: OK (LF, CRLF and disk copies are blob {UPSTREAM_MOUSE_BLOB[:8]}; a change is caught)")
    return 0


def binary_contains(data: bytes, text: str) -> bool:
    return text.encode("ascii") in data or text.encode("utf-16-le") in data


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", type=pathlib.Path)
    parser.add_argument("--source", required=True, type=pathlib.Path)
    parser.add_argument("--selftest-eol", action="store_true",
                        help="only check that the Mouse.cpp blob check ignores LF/CRLF")
    args = parser.parse_args()
    if args.selftest_eol:
        return selftest_eol(args.source)
    if args.exe is None:
        parser.error("--exe is required")

    failures = []
    exe = args.exe.read_bytes()
    for text in BINARY_FORBIDDEN:
        if binary_contains(exe, text):
            failures.append(f"{args.exe.name} contains {text!r}")

    mouse = (args.source / "soh/soh/Enhancements/controls/Mouse.cpp").read_bytes()
    if git_blob_sha1(mouse) != UPSTREAM_MOUSE_BLOB:
        failures.append(f"Mouse.cpp is not the 9.3.0 blob ({git_blob_sha1(mouse)})")

    for relative, needles in SOURCE_FORBIDDEN.items():
        text = (args.source / relative).read_text(encoding="utf-8", errors="replace")
        for needle in needles:
            if needle in text:
                failures.append(f"{relative} contains {needle!r}")

    world = (args.source / "soh/soh/Enhancements/Graphics/ShaderPacks/WorldPass.cpp").read_text(
        encoding="utf-8", errors="replace")
    match = re.search(r"bool UsesSolarGeometry\([^)]*\)\s*\{(.*?)\n\}", world, re.S)
    if not match:
        failures.append("WorldPass.cpp: UsesSolarGeometry not found")
    elif "SCENE_" in match.group(1) or "curRoom" in match.group(1):
        failures.append("WorldPass.cpp: UsesSolarGeometry still has a scene rule")
    elif "LinkSpan_FogAirRequestsSolar" not in match.group(1):
        failures.append("WorldPass.cpp: UsesSolarGeometry does not ask the fog air profile")

    for relative in REMOVED:
        if (args.source / relative).exists():
            failures.append(f"{relative} still exists")

    for failure in failures:
        print("FAILED:", failure)
    if failures:
        return 1
    print(f"hostclean: OK ({len(BINARY_FORBIDDEN)} binary strings, {len(SOURCE_FORBIDDEN)} sources, "
          f"{len(REMOVED)} removed headers)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
