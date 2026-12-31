"""Run against an isolated server with sv_show_world_when_connect set to a cold world.

python3 tests/world_lifecycle.py /path/to/server.log 3
The server must use UDP 8310 on loopback and allow two local clients.
"""

import argparse
import socket
import time
from contextlib import contextmanager
from pathlib import Path


@contextmanager
def connecting():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as client:
        client.settimeout(5)
        client.connect(("127.0.0.1", 8310))
        control = bytes([16, 0, 0])
        client.send(control + b"\x01TKEN" + bytes(4))
        reply = client.recv(2048)
        if reply[3:8] != b"\x02TKEN":
            raise RuntimeError("Expected CONNECTACCEPT")
        token = reply[-4:]
        client.send(control + b"\x03" + token)
        try:
            info = b"\x030.6\0\0\0"
            client.send(bytes([0, 0, 1, 64, len(info), 1]) + info + token)
            yield
        finally:
            client.send(control + b"\x04done\0" + token)


def check(log, world):
    baseline = log.read_text(errors="replace")
    if any(f"(ID: {wid})" not in baseline for wid in (0, 1)):
        raise RuntimeError("Tutorial and Main must already be running")
    start = log.stat().st_size

    def counts():
        with log.open("rb") as stream:
            stream.seek(start)
            lines = stream.read().decode(errors="replace")
        return lines.count(f"(ID: {world})"), lines.count(f"Unloaded world {world}\n")

    def wait_for(expected):
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline:
            if counts() == expected:
                return
            time.sleep(0.05)
        raise RuntimeError(f"Expected loads/unloads {expected}, observed {counts()}")

    for cycle in (1, 2):
        with connecting():
            with connecting():
                wait_for((cycle, cycle - 1))
            time.sleep(0.25)
            if counts() != (cycle, cycle - 1):
                raise RuntimeError("World released with a client still downloading")
        wait_for((cycle, cycle))
    print("Two shared load, last disconnect and unload cycles passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("world", type=int)
    args = parser.parse_args()
    check(args.log, args.world)
