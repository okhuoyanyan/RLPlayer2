"""Short-lived test fixtures for Windows tools with MAX_PATH constraints."""
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
from tempfile import TemporaryDirectory


def project_workspace():
    source = Path(__file__).resolve().parents[1]
    # Development snapshots share the main Windows workspace.
    if source.parent.name == "_development" and (source.parent.parent / "CMakeLists.txt").is_file():
        return source.parent.parent
    return source


def require_safe_output(path, option):
    absolute = Path(os.path.abspath(path))
    resolved = absolute.resolve()
    workspace = project_workspace()
    for directory in (absolute, resolved):
        if directory.parent == directory.parent.parent:
            raise ValueError(f"{option} cannot use a drive root or its immediate child: {directory}")
        if directory.drive.casefold() == workspace.drive.casefold() and not directory.is_relative_to(workspace):
            raise ValueError(f"{option} cannot write outside the project on {workspace.drive}: {directory}")
    if absolute.is_relative_to(workspace) and not resolved.is_relative_to(workspace):
        raise ValueError(f"{option} resolves outside the project: {absolute} -> {resolved}")
    return resolved


def project_temp_root():
    source = project_workspace()
    if source == source.parent:
        raise ValueError("The test project cannot use a drive root for scratch files")
    scratch = source / "build-temp"
    if scratch.resolve() != scratch:
        raise ValueError(f"Test scratch directory is outside the project: {scratch}")
    scratch.mkdir(exist_ok=True)
    return scratch


def short_test_directory(prefix):
    return TemporaryDirectory(prefix=prefix, dir=project_temp_root())


def evidence_path(path):
    if os.name != "nt":
        return path
    # Win32 CopyFile2 needs an explicit prefix even when Python can create
    # the evidence directory without one.
    absolute = str(path)
    if absolute.startswith("\\\\?\\"):
        return path
    if absolute.startswith("\\\\"):
        return Path("\\\\?\\UNC\\" + absolute[2:])
    return Path("\\\\?\\" + absolute)


def is_reparse(info):
    return stat.S_ISLNK(info.st_mode) or bool(
        getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
    )


def scratch_logs(scratch):
    if is_reparse(scratch.lstat()):
        return
    for directory, folders, files in os.walk(scratch, followlinks=False):
        parent = Path(directory)
        folders[:] = [folder for folder in folders if not is_reparse((parent / folder).lstat())]
        for file in files:
            if not (file.endswith(".log") or file == "regression.json"):
                continue
            path = parent / file
            info = path.lstat()
            if stat.S_ISREG(info.st_mode) and not is_reparse(info) and info.st_nlink == 1:
                yield path


def save_scratch_logs(scratch, workdir):
    logs = list(scratch_logs(scratch))
    if not logs:
        return
    evidence_root = evidence_path(workdir / "scratch-evidence")
    evidence_root.mkdir(exist_ok=True)
    if is_reparse(evidence_root.lstat()):
        raise ValueError(f"Gate evidence directory cannot be a reparse point: {evidence_root}")
    evidence = evidence_root / scratch.name
    evidence.mkdir()
    for path in logs:
        dest = evidence / path.relative_to(scratch)
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(path, dest)


def main(command):
    workdir = require_safe_output(Path.cwd(), "Gate working directory")
    with short_test_directory("g-") as name:
        try:
            return subprocess.call(command, env={**os.environ, "TEMP": name, "TMP": name})
        finally:
            save_scratch_logs(Path(name), workdir)


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))



def historical_review(name):
    return project_workspace() / "_archive" / "2026-11-14-droot-cleanup" / name


def require_review_output(path):
    result = require_safe_output(path, "--output")
    archive = project_workspace() / "_archive"
    if Path(os.path.abspath(path)).is_relative_to(archive) or result.is_relative_to(archive.resolve()):
        raise ValueError(f"Review output cannot be written inside the archive: {result}")
    return result
