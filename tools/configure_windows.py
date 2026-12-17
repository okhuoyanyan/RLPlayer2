"""Configure the Windows build after checking the output path."""
import argparse
from pathlib import Path
import subprocess

from project_test_temp import require_safe_output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("-B", "--build", type=Path, required=True)
    parser.add_argument("-G", "--generator", default="Ninja")
    parser.add_argument("-D", dest="definitions", action="append", default=[])
    args = parser.parse_args()
    try:
        build = require_safe_output(args.build, "-B")
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
    source = Path(__file__).resolve().parents[1]
    command = ["cmake", "-S", str(source), "-B", str(build), "-G", args.generator]
    command.extend("-D" + definition for definition in args.definitions)
    return subprocess.call(command)


if __name__ == "__main__":
    raise SystemExit(main())
