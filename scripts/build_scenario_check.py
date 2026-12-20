"""Build the offline scenario checker from a completed Linux CMake Makefiles build.

Usage: python3 scripts/build_scenario_check.py BUILD_DIRECTORY
The temporary objects and checker are separate from the server executable.
"""
import argparse
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory


def build_checker(build, target):
    objects = Path("CMakeFiles") / (target + ".dir")
    flags = []
    for line in (build / objects / "flags.make").read_text().splitlines():
        if line.startswith(("CXX_DEFINES =", "CXX_INCLUDES =", "CXX_FLAGS =")):
            flags.extend(shlex.split(line.split("=", 1)[1]))

    link = shlex.split((build / objects / "link.txt").read_text())
    # Never overwrite the server's executable or its dependency list.
    link = [arg for arg in link if not arg.startswith("-Wl,--dependency-file=")]
    output = build / "scenario_check"
    link[link.index("-o") + 1] = str(output)
    entry = str(objects / "src/engine/server/main.cpp.o")
    index = link.index(entry)
    source = Path(__file__).resolve().with_name("check_scenario_blueprints.cpp")
    with TemporaryDirectory(dir=build) as temp:
        check = str(Path(temp) / "check.o")
        server = str(Path(temp) / "server.o")
        subprocess.run([link[0], *flags, "-include", str(objects / "cmake_pch.hxx"),
                        "-c", str(source), "-o", check], cwd=build, check=True)
        # Keep the server's signal helpers, but use the checker's main().
        subprocess.run(["objcopy", "--redefine-sym", "main=server_entry", entry, server],
                       cwd=build, check=True)
        link[index:index + 1] = [server, check]
        subprocess.run(link, cwd=build, check=True)
    print(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--target", default="mmoteeworlds_srv")
    args = parser.parse_args()
    build_checker(args.build.resolve(), args.target)
