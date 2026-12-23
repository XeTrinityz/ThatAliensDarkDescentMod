"""Builds the release zip from build/release.

Run dev/build.ps1 -Preset release first. The zip holds ASF/Binaries/Win64, so it unpacks over the game's
ASF folder. Ultimate ASI Loader ships in it as winmm.dll. The PDB is kept beside the zip.

Needs pefile (pip install pefile) for the runtime check.
"""

import hashlib
import io
import re
import shutil
import sys
import urllib.request
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build" / "release"
SHARE = BUILD / "vcpkg_installed" / "x64-windows-static" / "share"
IN_ZIP = "ASF/Binaries/Win64/"
LICENSES = IN_ZIP + "plugins/ThatAliensDarkDescentMod/licenses"
CACHE = ROOT / "build" / "ual"

# The loader build the mod was tested with. Its dinput8.dll ships as winmm.dll.
LOADER_ZIP = "https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases/download/v10.1.3/Ultimate-ASI-Loader-NoPDB_x64.zip"
LOADER_ZIP_SHA = "97b80af427e39ddcebeafdbc476493ffd64b07217be74d165eb85cb524ba11f1"
LOADER_DLL_SHA = "500ef6a6faac49b79ffd116045720452adc8a40e4ee641a25e7cd1b4d1f07269"
LOADER_LICENSE = "https://raw.githubusercontent.com/ThirteenAG/Ultimate-ASI-Loader/v10.1.3/license"
LOADER_LICENSE_SHA = "ceca73c504e39084b0b80d2a437aea9988313d1915418d3c629c3e4a8313f5a1"

# Players can't be asked to install a runtime, so the ASI must not need one.
RUNTIME = ("vcruntime", "msvcp", "api-ms-win-crt-", "ucrtbase", "concrt", "vccorlib")

INSTALL = """That Aliens Dark Descent Mod {version} for Aliens: Dark Descent (Steam)

1. Copy the ASF folder from this zip into your AliensDarkDescent folder and let it merge.
   You end up with winmm.dll next to
   AliensDarkDescentGameSteam-Win64-Shipping.exe in ASF\\Binaries\\Win64,
   and plugins\\ThatAliensDarkDescentMod.asi beside it.
   If another mod already gave you an ASI loader, keep yours and copy only the plugins folder.
2. Start the game. Press F1 to open the menu, or press both sticks in on a controller.

Settings and logs are kept in plugins\\ThatAliensDarkDescentMod.
To remove the mod, delete plugins\\ThatAliensDarkDescentMod.asi and the plugins\\ThatAliensDarkDescentMod folder.
Delete winmm.dll too, unless another mod uses it.
"""


def version():
    text = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    match = re.search(r"project\(ThatAliensDarkDescentMod VERSION (\d+\.\d+\.\d+)", text)
    if not match:
        sys.exit("No project version found in CMakeLists.txt")
    return match.group(1)


def kit():
    """The xtkit checkout the release build used, from its CMake cache."""
    cache = BUILD / "CMakeCache.txt"
    if not cache.is_file():
        sys.exit(f"{cache} is missing. Run dev/build.ps1 -Preset release first.")
    match = re.search(r"^XTKIT_DIR:PATH=(.+)$", cache.read_text(encoding="utf-8"), re.MULTILINE)
    if not match or not (Path(match.group(1)) / "LICENSE").is_file():
        sys.exit("The release build's xtkit folder wasn't found.")
    return Path(match.group(1))


def no_loader(asi):
    """A release never ships the hot load code, so a build that has it is refused."""
    cache = (BUILD / "CMakeCache.txt").read_text(encoding="utf-8")
    if re.search(r"^MOD_HOTLOAD:BOOL=(ON|TRUE|1)$", cache, re.MULTILINE | re.IGNORECASE):
        sys.exit("build/release was configured with MOD_HOTLOAD on. Nothing was packed.")
    if (asi.parent / "ThatAliensDarkDescentModDev.asi").exists():
        sys.exit("build/release has ThatAliensDarkDescentModDev.asi in it. Nothing was packed.")


def runtime_imports(path):
    try:
        import pefile
    except ImportError:
        sys.exit("pefile isn't installed. Run: pip install pefile")
    pe = pefile.PE(str(path), fast_load=True)
    pe.parse_data_directories(directories=[
        pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_IMPORT"],
        pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT"],
    ])
    names = [entry.dll.decode() for attr in ("DIRECTORY_ENTRY_IMPORT", "DIRECTORY_ENTRY_DELAY_IMPORT")
             for entry in getattr(pe, attr, [])]
    return [name for name in names if name.lower().startswith(RUNTIME)]


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def fetch(url, expected):
    """Downloads once into build/ual and refuses anything that isn't the pinned file."""
    CACHE.mkdir(parents=True, exist_ok=True)
    path = CACHE / url.rsplit("/", 1)[1]
    if not path.exists():
        print(f"Downloading {url}")
        with urllib.request.urlopen(url, timeout=60) as response:
            path.write_bytes(response.read())
    data = path.read_bytes()
    if sha256(data) != expected:
        path.unlink()
        sys.exit(f"{path.name} isn't the pinned file. It was deleted, so nothing was packed.")
    return data


def loader():
    with zipfile.ZipFile(io.BytesIO(fetch(LOADER_ZIP, LOADER_ZIP_SHA))) as pack:
        dll = pack.read("dinput8.dll")
    if sha256(dll) != LOADER_DLL_SHA:
        sys.exit("dinput8.dll in the loader zip isn't the tested build.")
    return dll


def main():
    asi = BUILD / "ThatAliensDarkDescentMod.asi"
    if not asi.is_file():
        sys.exit(f"{asi} is missing. Run dev/build.ps1 -Preset release first.")
    no_loader(asi)
    bad = runtime_imports(asi)
    if bad:
        sys.exit(f"ThatAliensDarkDescentMod.asi needs {', '.join(bad)}, which players may not have. Nothing was packed.")

    stale = [path for path in [ROOT / "CMakeLists.txt", *(ROOT / "src").rglob("*")]
             if path.is_file() and path.stat().st_mtime > asi.stat().st_mtime]
    if stale:
        sys.exit(f"{stale[0].relative_to(ROOT)} is newer than the build. Run dev/build.ps1 -Preset release first.")

    number = version()
    xtkit = kit()
    out = ROOT / "dist" / f"ThatAliensDarkDescentMod-{number}.zip"
    out.parent.mkdir(exist_ok=True)
    notices = sorted(SHARE.glob("*/copyright"))
    if not notices:
        sys.exit(f"No licences under {SHARE}. Run dev/build.ps1 -Preset release first.")

    # Fetched before the zip is opened, so a failed download leaves no half-made zip behind.
    winmm = loader()
    loader_licence = fetch(LOADER_LICENSE, LOADER_LICENSE_SHA)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as archive:
        archive.writestr(IN_ZIP + "winmm.dll", winmm)
        archive.write(asi, IN_ZIP + "plugins/ThatAliensDarkDescentMod.asi")
        archive.writestr("That Aliens Dark Descent Mod - Install.txt", INSTALL.format(version=number).replace("\n", "\r\n"))
        archive.write(ROOT / "LICENSE", f"{LICENSES}/ThatAliensDarkDescentMod.txt")
        archive.write(xtkit / "LICENSE", f"{LICENSES}/xtkit.txt")
        archive.writestr(f"{LICENSES}/UltimateASILoader.txt", loader_licence)
        for font_licence in sorted((xtkit / "assets" / "fonts").glob("OFL-*.txt")):
            archive.write(font_licence, f"{LICENSES}/{font_licence.name}")
        # Every package vcpkg built is linked in, including what FreeType pulled with it.
        for notice in notices:
            archive.write(notice, f"{LICENSES}/{notice.parent.name}.txt")
    shutil.copy2(BUILD / "ThatAliensDarkDescentMod.pdb", out.with_suffix(".pdb"))

    print(f"{out} ({out.stat().st_size} bytes)")
    with zipfile.ZipFile(out) as archive:
        for name in archive.namelist():
            print(f"  {name}")


if __name__ == "__main__":
    main()
