"""DLL independente (provider-example 1.0.0 / ABI 1.4) com layouts reais; não substitui o playtest do jogo."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import tempfile
import tomllib
import zipfile


def run(*command):
    result = subprocess.run([str(arg) for arg in command], capture_output=True,
                            text=True, encoding="utf-8", errors="replace", timeout=180)
    if result.returncode:
        raise RuntimeError(f"{command}\n{result.stdout}\n{result.stderr}")
    return result.stdout


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--probe", type=Path, required=True)
    parser.add_argument("--host", type=Path, required=True)
    parser.add_argument("--sdk", type=Path, required=True)
    parser.add_argument("--example", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--cmake", required=True)
    # O mesmo gerador do build do host: o runner do CI usa Ninja com o ambiente do MSVC e não tem o VS 2022.
    parser.add_argument("--generator", default="Visual Studio 17 2022")
    parser.add_argument("--make-program", default="")
    args = parser.parse_args()
    if args.generator.startswith("Visual Studio"):
        generator = ["-G", args.generator, "-A", "x64"]
    else:
        generator = ["-G", args.generator, "-DCMAKE_BUILD_TYPE=Release"]
        if args.make_program:
            generator.append(f"-DCMAKE_MAKE_PROGRAM={args.make_program}")
    before = hashlib.sha256(args.host.read_bytes()).hexdigest()
    sdk = args.sdk.resolve()
    example = args.example.resolve()
    args.output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="oot-independent-", dir=args.output.resolve()) as temporary:
        build = Path(temporary) / "build"
        run(args.cmake, "-S", example, "-B", build, *generator, f"-DOOT_NATIVE_SDK={sdk}")
        run(args.cmake, "--build", build, "--config", "Release")
        manifest = tomllib.loads((build / "mod" / "manifest.toml").read_text(encoding="utf-8"))
        provider = manifest["provider"]
        if (manifest.get("api") != ">=1.0.0 <2.0.0" or manifest.get("engine") != "upstream"
                or provider.get("abi_version") != "1.4" or "host_fingerprints" in provider
                or len(provider.get("host_layout_id", "")) != 64):
            raise AssertionError("provider-example precisa de API 1.0.0, engine upstream, ABI 1.4 e layout sem fingerprint")
        if list((build / "mod").rglob("soh.symbols")):
            raise AssertionError("Fixture independente não pode fornecer soh.symbols")
        print(run(args.probe, build / "mod", "sdk-probe").strip())
        package = args.output / "provider-example.zip"
        with zipfile.ZipFile(package, "w", zipfile.ZIP_DEFLATED) as archive:
            for relative in ("manifest.toml", "main.lua", "provider/linkspan_sdk_probe.dll"):
                archive.write(build / "mod" / relative, relative)
        if hashlib.sha256(args.host.read_bytes()).hexdigest() != before:
            raise AssertionError("O executável do host mudou ao compilar o mod")
    print(f"provider-example 1.0.0/ABI 1.4 compilado e carregado; host SHA-256 inalterado: {before}")


if __name__ == "__main__":
    main()
