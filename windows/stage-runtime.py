"""Stage the pinned Windows x64 runtime set and keep test programs outside dist."""
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
OUT = HERE.parent / "dist"
BUILD = HERE.parent / ".build/windows"
SWIFT = ("swiftCore.dll", "swiftWinSDK.dll")
CRT = ("msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll")
DATA = ("desktop.tsv", "common.tsv")
FILES = ("Ladno.exe", "LadnoCore.dll", *SWIFT, *CRT, *DATA,
         "LICENSE", "NOTICE.txt", "Swift-LICENSE.txt")


def locate_runtime():
    override = os.environ.get("SWIFT_RUNTIME")
    paths = [override] if override else os.get_exec_path()
    for path in paths:
        if path and (Path(path) / "swiftCore.dll").is_file():
            return Path(path)
    raise SystemExit("Set SWIFT_RUNTIME to the folder containing the matching swiftCore.dll.")


def stage():
    swift = locate_runtime()
    if "VCToolsRedistDir" not in os.environ:
        raise SystemExit("Open the Visual Studio 2022 x64 developer prompt first.")
    crt = Path(os.environ["VCToolsRedistDir"]) / "x64/Microsoft.VC143.CRT"
    # Never copy arbitrary DLLs from PATH, the working directory or a user profile.
    runtime = {name.lower(): (swift if name in SWIFT else crt) / name for name in SWIFT + CRT}
    seen = set()
    queue = [OUT / "Ladno.exe", OUT / "LadnoCore.dll"]
    while queue:
        imports = subprocess.check_output(["dumpbin.exe", "/nologo", "/dependents", queue.pop()])
        for line in imports.splitlines():
            if not re.fullmatch(rb"[\w.-]+\.dll", line.strip(), re.IGNORECASE):
                continue
            name = line.strip().decode("ascii").lower()
            if name in seen:
                continue
            seen.add(name)
            if name in runtime:
                queue.append(runtime[name])
            elif name.startswith(("swift", "foundation", "_foundation", "blocksruntime",
                                  "dispatch", "vcruntime", "msvcp", "concrt")):
                raise SystemExit(f"Unexpected dependency: {name}. Review the runtime set.")
    unused = set(runtime) - seen
    if unused:
        raise SystemExit(f"Runtime set changed. Review unused DLLs: {sorted(unused)}")
    for source in runtime.values():
        shutil.copyfile(source, OUT / source.name)
    for name in (*DATA, "Swift-LICENSE.txt"):
        shutil.copyfile(HERE / name, OUT / name)
    for name in ("NOTICE.txt", "LICENSE"):
        shutil.copyfile(HERE.parent / name, OUT / name)
    (BUILD / "package.txt").write_text("\n".join(sorted(FILES)) + "\n", encoding="utf-8")


def stage_tests():
    folder = BUILD / "test-bin"
    folder.mkdir(parents=True, exist_ok=True)
    for name in ("LadnoCore.dll", *SWIFT, *CRT, *DATA):
        shutil.copyfile(OUT / name, folder / name)


if __name__ == "__main__":
    if sys.argv[1:] == ["--tests"]:
        stage_tests()
    elif len(sys.argv) == 1:
        stage()
    else:
        sys.exit("Usage: stage-runtime.py [--tests]")
