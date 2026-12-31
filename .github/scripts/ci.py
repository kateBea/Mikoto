#!/usr/bin/env python3
"""Prepare the hosted toolchain and build Mikoto through its CMake presets."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import urllib.request
import zipfile


ROOT = Path(__file__).resolve().parents[2]
PRESETS = ["windows-release", "linux-release", "windows-distribution", "linux-distribution"]
# GitHub refuses larger files in a release.
RELEASE_FILE_LIMIT = 2 * 1024 ** 3
DEMOS = "Mikoto-Editor/Resources/Demos"
# Every Linux desktop has it, for its own message service. vcpkg only builds it as a shared library.
DESKTOP_LIBRARIES = {"libdbus-1.so.3"}
SLANG_VERSION = "2026.24.2"
SLANG_SHA256 = {
    "windows": "fb138ece3d9d67ecd34006a19cd08e60e089e3bbe2fab6949f6ae7f09bada757",
    "linux": "043e3a4e6ad9a22354e4eb7f4ee4738557f65c49bf6174d22b5369d45707c633",
}


def export_environment(name, value):
    value = str(value)
    os.environ[name] = value
    with Path(os.environ["GITHUB_ENV"]).open("a", encoding="utf-8") as output:
        output.write(f"{name}={value}\n")


def prepare_pins():
    manifest = json.loads((ROOT / "vcpkg.json").read_text(encoding="utf-8-sig"))
    revision = manifest["builtin-baseline"]
    if not re.fullmatch(r"[0-9a-f]{40}", revision):
        raise ValueError("vcpkg.json must contain a pinned builtin-baseline commit")
    with Path(os.environ["GITHUB_OUTPUT"]).open("a", encoding="utf-8") as output:
        output.write(f"vcpkg-ref={revision}\n")
        # A new hosted image can change the compiler ABI. Start a fresh cache
        # while still allowing compatible archives to restore from older images.
        output.write(f"image-version={os.environ.get('ImageVersion', 'unversioned')}\n")
    cache = Path(os.environ["RUNNER_TEMP"]) / "mikoto-vcpkg-cache"
    cache.mkdir(parents=True, exist_ok=True)
    export_environment("VCPKG_DEFAULT_BINARY_CACHE", cache)
    export_environment("VCPKG_BINARY_SOURCES", f"clear;files,{cache},readwrite")


def record_binary_cache():
    cache = Path(os.environ["VCPKG_DEFAULT_BINARY_CACHE"])
    # vcpkg names each archive by its package ABI. Hash the names, not several
    # gigabytes of archive contents, to identify an immutable cache snapshot.
    archives = sorted(path.relative_to(cache).as_posix() for path in cache.rglob("*.zip"))
    archive_set = hashlib.sha256("\n".join(archives).encode("utf-8")).hexdigest()
    with Path(os.environ["GITHUB_OUTPUT"]).open("a", encoding="utf-8") as output:
        output.write(f"archive-set={archive_set}\n")
        output.write(f"has-archives={'true' if archives else 'false'}\n")


def download_sdk(url, filename):
    downloads = Path(os.environ["RUNNER_TEMP"]) / "mikoto-sdk-downloads"
    downloads.mkdir(parents=True, exist_ok=True)
    archive = downloads / filename
    if not archive.exists():
        request = urllib.request.Request(url, headers={"User-Agent": "Mikoto-CI"})
        partial = archive.with_suffix(archive.suffix + ".part")
        with urllib.request.urlopen(request, timeout=120) as response:
            with partial.open("wb") as output:
                shutil.copyfileobj(response, output, length=1024 * 1024)
        partial.replace(archive)
    return archive


def install_sdk():
    version = os.environ["MIKOTO_CI_VULKAN_VERSION"]
    if not re.fullmatch(r"\d+\.\d+\.\d+\.\d+", version):
        raise ValueError("MIKOTO_CI_VULKAN_VERSION must be a fixed SDK version")
    windows = sys.platform == "win32"
    platform = "windows" if windows else "linux"
    filename = f"vulkansdk-windows-X64-{version}.exe" if windows else f"vulkansdk-linux-x86_64-{version}.tar.xz"
    # Official, versioned SDK endpoint: https://vulkan.lunarg.com/sdk/home
    archive = download_sdk(f"https://sdk.lunarg.com/sdk/download/{version}/{platform}/{filename}", filename)
    temporary_root = Path(os.environ["RUNNER_TEMP"])
    sdk = temporary_root / "mikoto-vulkan-sdk" / version
    sdk.mkdir(parents=True, exist_ok=True)
    logs = ROOT / "build/ci-logs"
    logs.mkdir(parents=True, exist_ok=True)
    if windows:
        # LunarG's unattended Qt installer uses an explicit destination and no UI.
        # https://vulkan.lunarg.com/doc/view/1.4.363.0/windows/getting_started.html#unattended-installation
        command = [str(archive), "--root", str(sdk), "--accept-licenses", "--default-answer", "--confirm-command", "install"]
    else:
        # Keep only the prebuilt x86_64 SDK; the archive also contains sources.
        command = ["tar", "--strip-components=2", "-xf", str(archive), "-C", str(sdk), f"{version}/x86_64"]
    with (logs / "vulkan-sdk.log").open("w", encoding="utf-8") as output:
        subprocess.run(command, check=True, stdout=output, stderr=subprocess.STDOUT,
                       creationflags=subprocess.CREATE_NO_WINDOW if windows else 0)

    if not (sdk / "include/vulkan/vulkan.h").is_file():
        raise FileNotFoundError(f"Vulkan SDK headers missing after extraction: {sdk}")
    export_environment("VULKAN_SDK", sdk)
    with Path(os.environ["GITHUB_PATH"]).open("a", encoding="utf-8") as output:
        output.write(f"{sdk / 'bin'}\n")
    if not windows:
        paths = [str(sdk / "lib")]
        if os.environ.get("LD_LIBRARY_PATH"):
            paths.append(os.environ["LD_LIBRARY_PATH"])
        export_environment("LD_LIBRARY_PATH", os.pathsep.join(paths))


def install_slang():
    version = os.environ["MIKOTO_CI_SLANG_VERSION"]
    if version != SLANG_VERSION:
        raise ValueError("Update the pinned Slang release checksums when changing the SDK version")
    windows = sys.platform == "win32"
    platform = "windows" if windows else "linux"
    package = "windows-x86_64.zip" if windows else "linux-x86_64-glibc-2.28.tar.gz"
    filename = f"slang-{version}-{package}"
    # The standalone release has the API headers/import libraries expected by
    # CMake/Slang.cmake. LunarG's nested headers are a different SDK layout.
    # https://github.com/shader-slang/slang/releases/tag/v2026.24.2
    archive = download_sdk(f"https://github.com/shader-slang/slang/releases/download/v{version}/{filename}", filename)
    with archive.open("rb") as source:
        if hashlib.file_digest(source, "sha256").hexdigest() != SLANG_SHA256[platform]:
            raise ValueError(f"Slang SDK checksum mismatch: {archive}")
    sdk = Path(os.environ["RUNNER_TEMP"]) / "mikoto-slang-sdk" / version
    sdk.mkdir(parents=True, exist_ok=True)
    if windows:
        with zipfile.ZipFile(archive) as source:
            source.extractall(sdk)
    else:
        with tarfile.open(archive) as source:
            source.extractall(sdk, filter="data")
    compiler = sdk / "bin" / ("slangc.exe" if windows else "slangc")
    required = [sdk / "include/slang.h", compiler]
    if windows:
        required.extend([sdk / "lib/slang.lib", sdk / "lib/slang-compiler.lib", sdk / "bin/slang.dll", sdk / "bin/slang-compiler.dll"])
    else:
        required.extend([sdk / "lib/libslang.so", sdk / "lib/libslang-compiler.so"])
    for path in required:
        if not path.is_file():
            raise FileNotFoundError(f"Slang SDK component missing after extraction: {path}")
    export_environment("MIKOTO_CI_SLANG_ROOT", sdk)
    with Path(os.environ["GITHUB_PATH"]).open("a", encoding="utf-8") as output:
        output.write(f"{sdk / 'bin'}\n")
    if not windows:
        paths = [str(sdk / "lib")]
        if os.environ.get("LD_LIBRARY_PATH"):
            paths.append(os.environ["LD_LIBRARY_PATH"])
        export_environment("LD_LIBRARY_PATH", os.pathsep.join(paths))
    subprocess.run([str(compiler), "-version"], check=True)


def configure(preset, build_type):
    ninja = shutil.which("ninja")
    if not ninja:
        raise FileNotFoundError("Ninja must be installed before configuring Mikoto")
    subprocess.run([ninja, "--version"], check=True)
    subprocess.run([
        "cmake", "--preset", preset,
        f"-DCMAKE_BUILD_TYPE={build_type}",
        f"-DCMAKE_MAKE_PROGRAM={Path(ninja).as_posix()}",
        # CMakeLists.txt selects required C++26 after project() installs the
        # compiler's dialect mapping. An early cache override also affects
        # MSVC's compiler-ABI probe, before /std:c++latest is mapped to CXX26.
        "-DMIKOTO_DEPENDENCY_PROVIDER=VCPKG",
        # Keep the hosted runner's limited disk available as packages finish;
        # installed libraries and the binary cache remain available to the build.
        "-DVCPKG_INSTALL_OPTIONS=--clean-after-build",
        "-DMIKOTO_BUILD_EDITOR=ON",
        "-DMIKOTO_BUILD_RUNTIME=ON",
        "-DMKT_BUILD_SLANG=OFF",
        f"-DMIKOTO_SLANG_ROOT={os.environ['MIKOTO_CI_SLANG_ROOT']}",
        # The demos are packed straight from the repository ( package ).
        *(["-DMIKOTO_DISTRIBUTION_DEMOS=OFF"] if preset.endswith("-distribution") else []),
        f"-DVK_OIDN_SLANGC={Path(os.environ['MIKOTO_CI_SLANG_ROOT']) / 'bin' / ('slangc.exe' if sys.platform == 'win32' else 'slangc')}",
    ], check=True, cwd=ROOT)


def build(preset):
    # Override the editor-only target list of the existing build presets so the
    # runtime stays a first-class CI consumer of the same engine library.
    # MikotoDistribution builds both, too, and puts them into a folder.
    targets = ["MikotoDistribution"] if preset.endswith("-distribution") else ["MikotoEditor", "MikotoRuntime"]
    subprocess.run([
        "cmake", "--build", "--preset", preset, "--target", *targets, "--parallel", "2",
    ], check=True, cwd=ROOT)


def write_archive(archive, files):
    """Packs ( file, name in the archive ) pairs, and checks that a release can hold the result."""
    if archive.suffix == ".zip":
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as output:
            for file, name in files:
                output.write(file, name)
    else:
        # Keeps which files may be run, which not every program for zips does.
        with tarfile.open(archive, "w:gz", compresslevel=6) as output:
            for file, name in files:
                output.add(file, name, recursive=False)
    size = archive.stat().st_size
    free = shutil.disk_usage(archive.parent).free
    print(f"{archive.name}: {len(files)} files, {size / 1e6:.0f} MB; {free / 1e9:.1f} GB free", flush=True)
    if size >= RELEASE_FILE_LIMIT:
        raise ValueError(f"{archive.name} is too large for a release: GitHub takes less than 2 GiB for each file")


def check_linux_libraries(program):
    """Refuses a program whose libraries are only found on this machine, where it was built."""
    # The SDKs' folders are in it here, but on nobody else's computer.
    environment = {name: value for name, value in os.environ.items() if name != "LD_LIBRARY_PATH"}
    output = subprocess.run(["ldd", str(program)], check=True, env=environment, stdout=subprocess.PIPE, text=True).stdout
    built = [ROOT.resolve(), Path(os.environ["RUNNER_TEMP"]).resolve()]
    system, missing = [], []
    for name, path in re.findall(r"^\s*(\S+) => (not found|/\S+)", output, re.MULTILINE):
        if (program.parent / Path(name).name).exists():
            continue
        if name in DESKTOP_LIBRARIES:
            system.append(name)
        elif path == "not found" or any(Path(path).resolve().is_relative_to(folder) for folder in built):
            missing.append(name)
        else:
            system.append(name)
    print(f"{program.name} needs from the system: {', '.join(sorted(system))}", flush=True)
    if missing:
        raise FileNotFoundError(f"{program.name} needs libraries that aren't beside it: {', '.join(missing)}")


def package(preset, version):
    if not re.fullmatch(r"[0-9A-Za-z][0-9A-Za-z._-]*", version):
        raise ValueError(f"Not a name for a release: {version}")
    windows = preset.startswith("windows-")
    suffix = ".exe" if windows else ""
    binaries = ROOT / "build" / preset
    distribution = binaries / "Distribution/Mikoto"
    programs = [distribution / f"MikotoEditor{suffix}", distribution / f"Player/MikotoRuntime{suffix}"]
    symbols = [binaries / "Mikoto-Editor/MikotoEditor.pdb", binaries / "Mikoto-Runtime/MikotoRuntime.pdb"] if windows else []
    for path in [*programs, distribution / "app-config.toml", *symbols]:
        if not path.is_file():
            raise FileNotFoundError(f"Missing in the distribution: {path}")
    if not windows:
        for program in programs:
            check_linux_libraries(program)

    release = ROOT / "build/release"
    shutil.rmtree(release, ignore_errors=True)
    release.mkdir(parents=True)

    # The names of the files in a release. The version is the tag.
    name = f"Mikoto-{version}-{'windows' if windows else 'linux'}-x86_64"
    write_archive(release / f"{name}{'.zip' if windows else '.tar.gz'}", [
        (path, f"Mikoto/{path.relative_to(distribution).as_posix()}")
        for path in sorted(distribution.rglob("*")) if path.is_file()])

    # The demos are the same for both systems, and a pdb is only made on Windows.
    if not windows:
        return
    write_archive(release / f"{name}-symbols.zip", [(path, path.name) for path in symbols])

    # Only what Git knows, so nothing private in the folder gets in. The names start where MikotoEditor.exe is.
    # The files beside the demos' folders, such as Groups.yaml, come with the editor.
    listed = subprocess.run(["git", "ls-files", "-z", "--", DEMOS], check=True, cwd=ROOT, stdout=subprocess.PIPE)
    demos = [Path(demo).relative_to(DEMOS) for demo in listed.stdout.decode("utf-8").split("\0") if demo]
    demos = [demo for demo in demos if len(demo.parts) > 1]
    if not demos:
        raise FileNotFoundError(f"No demos in {DEMOS}")
    write_archive(release / f"Mikoto-{version}-demos.zip", [
        (ROOT / DEMOS / demo, f"Resources/Editor/Demos/{demo.as_posix()}") for demo in demos])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("pins")
    commands.add_parser("cache-state")
    commands.add_parser("sdk")
    config = commands.add_parser("configure")
    config.add_argument("--preset", choices=PRESETS, required=True)
    config.add_argument("--build-type", choices=["Release", "RelWithDebInfo", "Debug"], required=True)
    compile_command = commands.add_parser("build")
    compile_command.add_argument("--preset", choices=PRESETS, required=True)
    package_command = commands.add_parser("package")
    package_command.add_argument("--preset", choices=["windows-distribution", "linux-distribution"], required=True)
    package_command.add_argument("--version", required=True)
    args = parser.parse_args()
    if args.command == "pins":
        prepare_pins()
    elif args.command == "cache-state":
        record_binary_cache()
    elif args.command == "sdk":
        install_sdk()
        install_slang()
    elif args.command == "configure":
        configure(args.preset, args.build_type)
    elif args.command == "package":
        package(args.preset, args.version)
    else:
        build(args.preset)


if __name__ == "__main__":
    main()
