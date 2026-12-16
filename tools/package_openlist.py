"""Stage the original, pinned OpenList Windows executable and its corresponding sources."""

from __future__ import annotations

import argparse
import hashlib
from pathlib import Path
import shutil
import stat
import sys
import zipfile

import check_private_material
import make_source_archive


VERSION = "4.2.10"
WINDOWS_ZIP = "openlist-windows-amd64.zip"
WINDOWS_ZIP_SHA256 = "e5317fb186a541558421ffebd4b0b9579d0292f9e884025f0b85994bbf6c7c81"
WINDOWS_EXE_SHA256 = "23578aabc8e04770fc75b705e7ad50f7391b03f6ec7f68957fa89b7b03b3761d"
SOURCE_RELEASES = (
    ("OpenList", "3074adcfb09b73e80d290ecc554498a55888c7c289e0425e4cd0e22c6b4a4a37",
     "7c26f1012c2951441233dce4ef309753fc76165d", "LICENSE", "go.mod"),
    ("OpenList-Frontend", "4828f84f651b39806dd16ac4227756f6d96fd62f23c514948084480959bfd77d",
     "fc0b730e83fb7aaf3a1363cc3f8893502eeb775d", "LICENSE.frontend", "pnpm-lock.yaml"),
)


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def no_links(path):
    for part in (path, *path.parents):
        try:
            make_source_archive.no_reparse(part)
        except FileNotFoundError:
            pass


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def pinned_input(resources, filename, digest):
    path = resources / filename
    no_links(path)
    require(path.exists(), f"Missing pinned OpenList input: {filename}")
    require(stat.S_ISREG(path.lstat().st_mode), f"Pinned OpenList input must be a file: {filename}")
    require(sha256(path) == digest, f"OpenList input SHA-256 mismatch: {filename}")
    return path


def check_source(path, repo, commit, build_marker):
    prefix = f"{repo}-{VERSION}/"
    with zipfile.ZipFile(path) as archive:
        require(archive.comment == commit.encode("ascii"), f"OpenList source commit mismatch: {repo}")
        members = archive.infolist()
        names = {row.filename for row in members}
        require(len(members) == len(names), f"Duplicate entry in pinned OpenList source: {repo}")
        for name in names:
            make_source_archive.checked_name(name.rstrip("/"))
            require(name.startswith(prefix), f"Unexpected root in pinned OpenList source: {repo}")
        require({prefix + "LICENSE", prefix + build_marker} <= names, f"Missing source build metadata: {repo}")
        license_bytes = archive.read(prefix + "LICENSE")
    require(not check_private_material.scan(path), f"Private material found in pinned OpenList source: {repo}")
    return license_bytes


def stage(resources, package):
    resources = resources.absolute()
    package = package.absolute()
    no_links(resources)
    no_links(package)
    require(resources.is_dir(), "OpenList resource directory missing; pass -OpenListResourceDir or stage third_party/openlist assets")
    require(package.is_dir(), "Package output must be an existing staging directory")
    package_tools = package / "tools"
    package_source = package / "source"
    for path in (package_tools, package_source):
        no_links(path)
    destination = package_tools / "openlist"
    require(not destination.exists(), "OpenList package stage already exists")
    windows = pinned_input(resources, WINDOWS_ZIP, WINDOWS_ZIP_SHA256)
    source_inputs = []
    for repo, digest, commit, license_name, build_marker in SOURCE_RELEASES:
        filename = f"{repo}-v{VERSION}-source.zip"
        source = pinned_input(resources, filename, digest)
        license_bytes = check_source(source, repo, commit, build_marker)
        target = package_source / filename
        no_links(target)
        require(not target.exists(), f"OpenList source archive stage already exists: {filename}")
        source_inputs.append((source, target, digest, license_name, license_bytes))

    destination.mkdir(parents=True)
    package_source.mkdir(exist_ok=True)
    exe_path = destination / "openlist.exe"
    with zipfile.ZipFile(windows) as archive:
        members = archive.infolist()
        require(len(members) == 1 and members[0].filename == "openlist.exe" and
                members[0].file_size == 171_722_752, "Unexpected packaged members in pinned OpenList Windows ZIP")
        with archive.open(members[0]) as source, exe_path.open("xb") as output:
            shutil.copyfileobj(source, output)
    require(sha256(exe_path) == WINDOWS_EXE_SHA256, "Staged OpenList executable SHA-256 mismatch")
    for source, target, digest, license_name, license_bytes in source_inputs:
        with source.open("rb") as stream, target.open("xb") as output:
            shutil.copyfileobj(stream, output)
        require(sha256(target) == digest, f"OpenList source changed while staging: {target.name}")
        (destination / license_name).write_bytes(license_bytes)
    notice = destination / "UPSTREAM.txt"
    notice.write_text(
        f"OpenList v{VERSION} for Windows x64, original executable from OpenList Team.\n"
        "The executable is distributed as a separate upstream program.\n"
        f"https://github.com/OpenListTeam/OpenList/releases/tag/v{VERSION}\n"
        f"https://github.com/OpenListTeam/OpenList-Frontend/releases/tag/v{VERSION}\n\n"
        "OpenList server license: GNU Affero General Public License v3 (LICENSE).\n"
        "Embedded OpenList Frontend license: MIT (LICENSE.frontend).\n"
        "Matching upstream source archives are in ../../source/.\n"
        + "".join(f"  {repo}-v{VERSION}-source.zip  commit {commit}  SHA-256 {digest}\n"
                  for repo, digest, commit, _, _ in SOURCE_RELEASES)
        + f"\nUpstream Windows asset SHA-256: {WINDOWS_ZIP_SHA256}\n"
        + f"Distributed executable SHA-256: {WINDOWS_EXE_SHA256}\n",
        encoding="utf-8",
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--resources", required=True, type=Path)
    parser.add_argument("--package", required=True, type=Path)
    args = parser.parse_args()
    try:
        stage(args.resources, args.package)
    except (OSError, RuntimeError, ValueError, zipfile.BadZipFile, make_source_archive.ArchiveError) as error:
        print(f"OpenList package resources rejected: {error}", file=sys.stderr)
        return 1
    print(f"OpenList {VERSION} executable, licenses and matching server/frontend sources staged")
    return 0


if __name__ == "__main__":
    sys.exit(main())
