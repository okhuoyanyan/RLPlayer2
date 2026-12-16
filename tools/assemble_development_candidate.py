"""Assemble a local Windows candidate from an audited baseline and accepted build."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import sys
import zipfile

import check_private_material
import make_source_archive
import package_openlist


BASELINE = "RLPlayer-3.5.10-win64-dev-candidate"
BASELINE_SHA256 = "a76ba18f116e218bbe2c0f6a54e3ff748b617e29aa7a87fc6c29a14b7cb1c6c9"
APP = ("RLPlayer.exe", "rtaweb.exe", "rlcloud.dll")
FIXED_FILES = {"amdhip64_7.dll", "asio_probe.exe", "ffmpeg.exe", "ffprobe.exe",
               "rtagpu.dll", "rtagpu_cuda.dll", "WebView2Loader.dll"}
FIXED_DIRECTORIES = {"CastReceiver", "WebView2Runtime", "third-party", "tools"}
CURRENT_SOURCE_FILES = {"LICENSE", "OPRA-NOTICE.txt", "THIRD-PARTY-NOTICES.txt",
                        "tools/review5_multilevel_decode.py", "data/opra_index.json"} | {
    f"data/i18n/{language}.json" for language in ("ar", "en", "es", "fr", "ja", "ru")}
PINNED_SOURCES = ("src/gpu/gpu_resample_hip.cpp", "src/gpu/gpu_resample_cuda.cu",
                  "tools/build_gpu.ps1", "tools/build_gpu_cuda.ps1", "tools/build_ffmpeg_lite.ps1",
                  "data/webview2-runtime-pin.json", "third_party/webview2/x64/WebView2Loader.dll")
FFMPEG_BUILD_LOG = "third-party/ffmpeg/configure.log"


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def file_hash(handle):
    return hashlib.file_digest(handle, "sha256").hexdigest()


def file_record(path):
    for part in (path, *path.parents):
        make_source_archive.no_reparse(part)
    info = path.lstat()
    require(stat.S_ISREG(info.st_mode), f"Expected a regular input file: {path.name}")
    with path.open("rb") as handle:
        return {"bytes": info.st_size, "sha256": file_hash(handle)}


def inventory(directory):
    entries = {}
    for path in sorted(directory.rglob("*")):
        make_source_archive.no_reparse(path)
        if not path.is_dir():
            entries[path.relative_to(directory).as_posix()] = file_record(path)
    return entries


def check_zip(archive, expected):
    members = archive.infolist()
    names = {entry.filename for entry in members}
    require(len(names) == len(members) == len({name.casefold() for name in names}) and names == set(expected),
            "ZIP membership differs from its verified inventory")
    for entry in members:
        name = entry.filename
        make_source_archive.checked_name(name)
        require(not entry.is_dir() and not any(part.endswith((" ", ".")) for part in name.split("/")),
                f"Unexpected ZIP member: {name}")
        require(entry.file_size == expected[name]["bytes"], f"ZIP member size mismatch: {name}")


def inherit(depot, package, source):
    baseline = depot / (BASELINE + ".zip")
    receipt_path = depot / (BASELINE + ".inventory.json")
    file_record(receipt_path)
    receipt = json.loads(receipt_path.read_text(encoding="utf-8-sig"))
    require(file_record(baseline)["sha256"] == receipt["zipSHA256"] == BASELINE_SHA256,
            "Baseline ZIP SHA256 mismatch")
    inherited = {}
    with zipfile.ZipFile(baseline) as archive:
        check_zip(archive, receipt["files"])
        for entry in archive.infolist():
            name = entry.filename
            record = receipt["files"][name]
            if name in (*APP, "README.txt", FFMPEG_BUILD_LOG) or name in CURRENT_SOURCE_FILES:
                with archive.open(entry) as handle:
                    require(file_hash(handle) == record["sha256"], f"Baseline CRC/SHA256 mismatch: {name}")
                continue
            first = name.split("/", 1)[0]
            history = name.startswith(("source/RLPlayer-3.5.6-source.zip", "source/RLPlayer-3.5.10-source.zip"))
            require(name in FIXED_FILES or first in FIXED_DIRECTORIES or history,
                    f"Unclassified baseline file: {name}")
            destination = package / name
            destination.parent.mkdir(parents=True, exist_ok=True)
            with archive.open(entry) as handle, destination.open("xb") as output:
                shutil.copyfileobj(handle, output)
            require(file_record(destination) == record, f"Baseline CRC/SHA256 mismatch: {name}")
            inherited[name] = record
    require(FIXED_FILES <= inherited.keys(), "Baseline omitted a required tool or runtime")
    with zipfile.ZipFile(package / "source/RLPlayer-3.5.10-source.zip") as archive:
        for name in PINNED_SOURCES:
            old_hash = hashlib.sha256(archive.read("RLPlayer-3.5.10-source/" + name)).hexdigest()
            require(file_record(source / name)["sha256"] == old_hash, f"Pinned dependency source changed: {name}")
    require(inherited["WebView2Loader.dll"] == file_record(source / PINNED_SOURCES[-1]),
            "Pinned WebView2 loader differs from its source-tree copy")
    audio_images = "third-party/audio-images/"
    for name, record in inherited.items():
        if name.startswith(audio_images):
            require(file_record(source / name.removeprefix(audio_images)) == record,
                    f"Inherited audio-image source differs from current source: {name}")
    return inherited


def copy_current(package, source):
    sources = {name: source / name for name in CURRENT_SOURCE_FILES}
    for name in ("LICENSE", "README-RLPlayer.md"):
        sources[f"third-party/OpenList/{name}"] = source / "cloudcore" / name
    sources["third-party/rclone/COPYING"] = source / "cloudcore" / "RCLONE-LICENSE.txt"
    for name, path in sources.items():
        target = package / name
        target.parent.mkdir(parents=True, exist_ok=True)
        proof = file_record(path)
        shutil.copyfile(path, target)
        require(file_record(target) == proof, f"Current resource changed during copying: {name}")


def archive_source(package, source, version):
    archive_path = package / f"source/RLPlayer-{version}-source.zip"
    receipt = make_source_archive.create_archive(source, archive_path)
    require(receipt["version"] == version, "Corresponding source version mismatch")
    root = f"RLPlayer-{version}-source/"
    with zipfile.ZipFile(archive_path) as archive:
        detached_manifest = archive.read(root + "SOURCE_MANIFEST.json")
        manifest = json.loads(detached_manifest)
        current, _ = make_source_archive.inventory(source)
        entries = {row["path"]: row for row in manifest["files"]}
        require(set(entries) == {entry.path for entry in current} | {"SOURCE_ARCHIVE_README.txt"},
                "Working source and archive membership disagree")
        for entry in current:
            expected = entries[entry.path]
            with archive.open(root + entry.path) as handle:
                actual = file_hash(handle)
            require(file_record(entry.source) == {key: expected[key] for key in ("bytes", "sha256")}
                    and actual == expected["sha256"], f"Corresponding source mismatch: {entry.path}")
    # The default audit sidecar lists excluded local filenames. Ship the public
    # manifest already in the ZIP instead of exposing those workstation details.
    Path(receipt["manifest"]).write_bytes(detached_manifest)
    return receipt["source_files"]


def write_readme(package, source, version):
    template = (source / "tools/README-template.txt").read_text(encoding="utf-8-sig")
    intro = (
        f"RLPlayer {version} Windows x64 本地开发候选\n"
        "========================================\n"
        "请解压到独立目录后双击 RLPlayer.exe。此包供本地验证使用。\n"
        "播放器、启动器和 rlcloud.dll 来自当前构建。\n"
        "ASIO 预检、命令行程序和第三方运行时沿用经过校验的 3.5.10 本地候选。\n"
        "tools/openlist 内附原版 OpenList 4.2.10。对应的上游服务端和前端源码位于 source。\n"
        "source 目录含这些组件的历史对应源码及本候选的当前源码。\n\n"
    )
    (package / "README.txt").write_text(intro + template[template.index("一、本目录有什么"):],
                                        encoding="utf-8-sig")


def check_private(path):
    hits = check_private_material.scan(path)
    require(not hits, "Private material check failed: " + json.dumps(hits, ensure_ascii=False))


def copy_accepted_build(build, package, build_receipt):
    file_record(build_receipt)
    expected = json.loads(build_receipt.read_text(encoding="utf-8-sig"))
    require(isinstance(expected, dict) and set(expected) == set(APP)
            and all(isinstance(value, str) and len(value) == 64 for value in expected.values()),
            "Build receipt must contain the SHA256 for the accepted launcher, backend and cloud DLL")
    actual = {name: file_record(build / name) for name in APP}
    require(all(actual[name]["sha256"] == expected[name].lower() for name in APP),
            "Build files disagree with the acceptance receipt")
    for name in APP:
        target = package / name
        shutil.copyfile(build / name, target)
        require(file_record(target) == actual[name], f"Accepted build changed during copying: {name}")
    return actual


def write_zip(package, path, files):
    with zipfile.ZipFile(path, "x", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as archive:
        for name in files:
            archive.write(package / name, name)
    with zipfile.ZipFile(path) as archive:
        check_zip(archive, files)
        for name, record in files.items():
            with archive.open(name) as handle:
                require(file_hash(handle) == record["sha256"], f"Candidate ZIP CRC/SHA256 mismatch: {name}")


def publish(stage, depot, names):
    require(all(not os.path.lexists(depot / name) for name in names), "Candidate output already exists")
    moved = []
    try:
        # Expose the runnable directory only once all companion ZIP files exist.
        for name in (*names[1:], names[0]):
            (stage / name).rename(depot / name)  # Windows rename rejects an existing destination.
            moved.append(name)
    except BaseException:
        for name in reversed(moved):
            (depot / name).rename(stage / name)
        raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "build", "stage", "depot", "build-receipt"):
        parser.add_argument("--" + name, type=Path, required=name != "build-receipt")
    parser.add_argument("--version", required=True)
    parser.add_argument("--openlist-resources", type=Path)
    parser.add_argument("--validate-inputs", action="store_true")
    args = parser.parse_args()
    require(os.name == "nt", "This candidate workflow requires Windows")
    source, build, stage, depot = (Path(os.path.abspath(path)) for path in (args.source, args.build, args.stage, args.depot))
    owner = depot.parent.parent
    require(source.is_relative_to(owner) and build.is_relative_to(owner) and depot == owner / "dist/development-candidates"
            and stage.parent == owner / "build-temp/_dist_stage", "Unexpected candidate path outside its workspace")
    for directory in (source, build, depot, stage):
        require(directory.is_dir(), f"Missing candidate directory: {directory}")
        for part in (directory, *directory.parents):
            make_source_archive.no_reparse(part)
    openlist_resources = Path(os.path.abspath(args.openlist_resources or source / "third_party/openlist"))
    require(openlist_resources.is_relative_to(owner), "OpenList assets must be staged inside the project workspace")
    require(args.validate_inputs != bool(args.build_receipt),
            "Select input validation or supply the accepted build SHA256 receipt")
    require(all(part.isdecimal() for part in args.version.split(".")) and args.version.count(".") == 2,
            "Unexpected candidate version")
    name = f"RLPlayer-{args.version}-win64-dev-candidate"
    names = (name, name + ".zip", name + ".inventory.json", name + ".zip.sha256")
    require(all(not os.path.lexists(depot / entry) for entry in names), "Candidate output already exists")
    package = stage / name
    package.mkdir()
    build_files = None
    if not args.validate_inputs:
        build_files = copy_accepted_build(build, package, Path(os.path.abspath(args.build_receipt)))
    inherited = inherit(depot, package, source)
    copy_current(package, source)
    package_openlist.stage(openlist_resources, package)
    write_readme(package, source, args.version)
    source_count = archive_source(package, source, args.version)
    if args.validate_inputs:
        check_private(package)
        print(f"Candidate inputs verified: {len(inherited)} inherited files, {source_count} current source files")
        return
    files = inventory(package)
    check_private(package)
    archive_path = stage / names[1]
    write_zip(package, archive_path, files)
    check_private(archive_path)
    require(inventory(package) == files, "Candidate directory changed during verification")
    require({item: file_record(build / item) for item in APP} == build_files, "Accepted build inputs changed")
    checksum = file_record(archive_path)["sha256"]
    receipt = {"version": args.version, "label": "LOCAL_DEVELOPMENT_CANDIDATE", "formalRelease": False,
               "priorPackageSHA256": BASELINE_SHA256, "zipSHA256": checksum, "zipBytes": archive_path.stat().st_size,
               "packageFiles": len(files), "packageBytes": sum(item["bytes"] for item in files.values()),
               "inheritedFileCount": len(inherited), "inheritedFiles": sorted(inherited),
               "excludedBaselineBuildLog": FFMPEG_BUILD_LOG, "frozenInputs": build_files,
               "correspondingSourceFiles": source_count, "files": files}
    (stage / names[2]).write_text(json.dumps(receipt, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    (stage / names[3]).write_text(f"{checksum}  {names[1]}\n", encoding="ascii")
    publish(stage, depot, names)
    print(f"{archive_path.name} SHA256 {checksum} ({len(files)} files)")


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, ValueError, KeyError, zipfile.BadZipFile, make_source_archive.ArchiveError) as error:
        print(f"Candidate assembly rejected: {error}", file=sys.stderr)
        sys.exit(1)
