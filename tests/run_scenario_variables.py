"""Run after building mmoteeworlds_srv with CMake Unix Makefiles on Linux."""
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

build = Path(sys.argv[1] if len(sys.argv) > 1 else 'build').resolve()
target = build / 'CMakeFiles/mmoteeworlds_srv.dir'
link = shlex.split((target / 'link.txt').read_text())
flags = []
for line in (target / 'flags.make').read_text().splitlines():
    if line.startswith(('CXX_DEFINES =', 'CXX_INCLUDES =', 'CXX_FLAGS =')):
        flags.extend(shlex.split(line.split('=', 1)[1]))

# Use the server objects and dependencies, replacing only the executable entry point.
main, = (arg for arg in link if arg.endswith('/engine/server/main.cpp.o'))
link = [arg for arg in link if not arg.startswith('-Wl,--dependency-file=')]
with tempfile.TemporaryDirectory(dir=build) as temp:
    obj = str(Path(temp) / 'scenario_variables.o')
    exe = str(Path(temp) / 'scenario_variables')
    source = Path(__file__).resolve().with_name('scenario_variables.cpp')
    subprocess.run([link[0], *flags, '-include', target / 'cmake_pch.hxx',
                    '-c', source, '-o', obj], cwd=build, check=True)
    link[link.index(main)] = obj
    link[link.index('-o') + 1] = exe
    subprocess.run(link, cwd=build, check=True)
    fixtures = source.parent / "fixtures"
    subprocess.run([exe, fixtures / "dynamic_boss.json", fixtures / "spawn_on_spawn.json",
                    fixtures / "mob_positions.json", fixtures / "pin_two_attacks.json",
                    fixtures / "mob_hp_phase.json"], cwd=temp, check=True)
