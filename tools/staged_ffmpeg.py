"""Track and remove only the reproducible FFmpeg files owned by a gate run."""
import json
import os
import shutil
import stat
import subprocess
import sys

from project_test_temp import is_reparse


def identity(info):
    return info.st_dev, info.st_ino


class FFmpegStaging:
    def __init__(self, root, audit):
        self.root = root
        self.audit = audit
        self.records = {}
        self.keep = False
        self.process = None
        self.root_identity = identity(root.lstat())

    def safe_parent(self, path):
        return (path.is_relative_to(self.root) and path.parent.resolve() == path.parent
                and identity(self.root.lstat()) == self.root_identity)

    def owns(self, path):
        info = path.lstat()
        return stat.S_ISREG(info.st_mode) and not is_reparse(info) and identity(info) == self.records[path]["identity"]

    def copy(self, source, destination):
        source = source.resolve(strict=True)
        info = source.lstat()
        if source.is_relative_to(self.root) or not stat.S_ISREG(info.st_mode) or is_reparse(info):
            raise ValueError(f"FFmpeg input must resolve to an external regular file: {source}")
        if not self.safe_parent(destination):
            raise ValueError(f"FFmpeg staging path leaves the gate workspace: {destination}")
        with source.open("rb") as original:
            if identity(os.fstat(original.fileno())) != identity(info):
                raise ValueError(f"FFmpeg input changed while opening: {source}")
            with destination.open("xb") as staged:
                self.records[destination] = dict(source=str(source), kind="copy", identity=identity(os.fstat(staged.fileno())))
                shutil.copyfileobj(original, staged)

    def link(self, source, destination):
        if not self.safe_parent(source) or not self.owns(source) or not self.safe_parent(destination):
            raise ValueError(f"FFmpeg link must use files in this gate workspace: {destination}")
        os.link(source, destination)
        self.records[destination] = {**self.records[source], "kind": "link"}

    def run_gate(self, command, log):
        with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              text=True, encoding="utf-8", errors="replace") as proc:
            self.process = proc
            try:
                for line in proc.stdout:
                    log.write(line)
                    log.flush()
                    print(line, end="", flush=True)
                return proc.wait()
            except BaseException:
                # Do not remove executables while CTest can still start tests.
                # Drain the output and allow the gate to finish without killing it.
                proc.communicate()
                raise

    def cleanup(self):
        active = self.process is not None and self.process.poll() is None
        for path, record in reversed(self.records.items()):
            status = "kept for prepare-only" if self.keep else "kept while gate is active"
            if not (self.keep or active):
                try:
                    if self.safe_parent(path) and self.owns(path):
                        path.unlink()
                        status = "removed"
                    else:
                        status = "kept: path or file identity changed"
                except FileNotFoundError:
                    status = "already absent"
                except (OSError, RuntimeError) as exc:
                    status = f"kept: {exc}"
            self.audit.write(json.dumps({"path": str(path), **record, "cleanup": status}) + "\n")
            self.audit.flush()
            if status.startswith("kept") and not self.keep:
                print(f"FFmpeg staging: {path}: {status}", file=sys.stderr, flush=True)
