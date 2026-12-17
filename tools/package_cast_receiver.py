"""Stage a frozen opt-in Windows cast receiver for a FULL package."""
from argparse import ArgumentParser
from hashlib import file_digest
import json
from pathlib import Path
import shutil
import stat
import struct
import subprocess
import sys

ENTRY = "RLPlayerCastReceiver.exe"
INVENTORY = "release-inventory.json"
MAX_TOTAL = 256 * 1024 * 1024

def digest(path):
    with path.open("rb") as stream:
        return file_digest(stream, "sha256").hexdigest()

def no_links(path):
    attrs = getattr(path.lstat(), "st_file_attributes", 0)
    return not path.is_symlink() and not attrs & stat.FILE_ATTRIBUTE_REPARSE_POINT

def windows_x64(path):
    with path.open("rb") as handle:
        dos = handle.read(64)
        if len(dos) < 64 or dos[:2] != b"MZ":
            return False
        handle.seek(struct.unpack_from("<I", dos, 0x3C)[0])
        return handle.read(6) == b"PE\0\0\x64\x86"

def stage(source, target, expected):
    if target.exists() or source.name != "RLPlayerCastReceiver" or not no_links(source):
        raise ValueError("Receiver staging requires its isolated, original output folder")
    total = 0
    files = {}
    for path in sorted(source.rglob("*")):
        if not no_links(path) or not (path.is_file() or path.is_dir()):
            raise ValueError(f"Unsafe bundled item: {path.name}")
        if path.is_dir():
            continue
        relative = path.relative_to(source).as_posix()
        if path.suffix.lower() in (".exe",".dll",".pyd") and not windows_x64(path):
            raise ValueError(f"Expected a Windows x64 portable binary: {relative}")
        if path.name == INVENTORY:
            raise ValueError("Input directory already contains a packaging receipt")
        total += path.stat().st_size
        if total > MAX_TOTAL or len(files) > 2000:
            raise ValueError("Receiver runtime exceeded size or file count bound")
        files[relative] = digest(path)
    if files.get(ENTRY, "") != expected.lower() or not (source/"_internal").is_dir():
        raise ValueError("Receiver entry SHA-256 or self-contained payload missing")
    if not any("license" in key.lower() or "notice" in key.lower() for key in files):
        raise ValueError("Bundled libraries require their distribution notices")
    shutil.copytree(source,target)
    for relative, checksum in files.items():
        if digest(target/relative) != checksum:
            raise ValueError(f"Receiver copy mismatch: {relative}")
    child = subprocess.run([str(target/ENTRY),"--help"],cwd=target,timeout=20,
                           encoding="utf-8",errors="replace",capture_output=True,
                           creationflags=subprocess.CREATE_NO_WINDOW)
    if child.returncode or "--player-port" not in child.stdout or "--network" not in child.stdout:
        raise ValueError("Copied receiver did not start independently and return its own help")
    receipt = {"entry":ENTRY,"entrySha256":expected.lower(),"packageBytes":total,"files":files}
    with (target/INVENTORY).open("x",encoding="utf-8") as handle:
        json.dump(receipt,handle,indent=2,sort_keys=True)
    print(f"PORTABLE_CAST_BUNDLE_PASS files={len(files)} bytes={total} entrySha256={expected.lower()}")
    return receipt

if __name__ == "__main__":
    parser=ArgumentParser(description=__doc__)
    parser.add_argument("--input",required=True,type=Path)
    parser.add_argument("--output",required=True,type=Path)
    parser.add_argument("--entry-sha256",required=True)
    args=parser.parse_args()
    try:
        stage(args.input.resolve(),args.output.resolve(),args.entry_sha256)
    except (OSError,ValueError,subprocess.SubprocessError) as error:
        print(str(error),file=sys.stderr)
        sys.exit(1)
