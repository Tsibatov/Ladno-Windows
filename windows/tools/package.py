"""Create the portable x64 ZIP from a reviewed set of files. No directory globs."""
from hashlib import sha256
from pathlib import Path
import struct
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

ROOT = Path(__file__).resolve().parents[2]
ARTIFACT = "Ladno-Windows-x64.zip"
# Changes to the runtime dependency graph require a separate packaging review.
RELEASE = (
    "Ladno.exe", "LadnoCore.dll", "desktop.tsv", "common.tsv",
    "swiftCore.dll", "swiftWinSDK.dll", "msvcp140.dll",
    "vcruntime140.dll", "vcruntime140_1.dll",
    "LICENSE", "NOTICE.txt", "Swift-LICENSE.txt",
)


def package(root):
    build = root / ".build/windows"
    dist = root / "dist"
    manifest = (build / "package.txt").read_text(encoding="utf-8").splitlines()
    if sorted(manifest) != sorted(RELEASE):
        raise ValueError("Unexpected build manifest. Review the release file list.")
    data = {}
    for name in RELEASE:
        path = dist / name
        if path.is_symlink() or path.resolve() != root / "dist" / name:
            raise ValueError(f"Unexpected file location: {name}")
        content = path.read_bytes()
        if not content:
            raise ValueError(f"Empty release file: {name}")
        if name.endswith((".exe", ".dll")):
            offset = struct.unpack_from("<I", content, 60)[0]
            if content[:2] != b"MZ" or content[offset:offset+6] != b"PE\0\0\x64\x86":
                raise ValueError(f"Expected an x64 Windows binary: {name}")
        else:
            source = root / name if name in ("LICENSE", "NOTICE.txt") else root / "windows" / name
            if content != source.read_bytes():
                raise ValueError(f"Stale or modified data: {name}")
        data[name] = content
    output = build / ARTIFACT
    with ZipFile(output, "w") as archive:
        for name, content in data.items():
            # Supply only a filename and bytes. Local paths and times stay out.
            entry = ZipInfo(name)
            entry.create_system = 0
            entry.external_attr = 0x20
            archive.writestr(entry, content, compress_type=ZIP_DEFLATED, compresslevel=9)
    with ZipFile(output) as archive:
        if archive.namelist() != list(RELEASE) or archive.testzip() is not None:
            raise ValueError("Archive verification failed")
    checksum = sha256(output.read_bytes()).hexdigest()
    (build / (ARTIFACT + ".sha256")).write_bytes(f"{checksum}  {ARTIFACT}\n".encode("ascii"))
    return checksum


if __name__ == "__main__":
    print(package(ROOT), ARTIFACT)
