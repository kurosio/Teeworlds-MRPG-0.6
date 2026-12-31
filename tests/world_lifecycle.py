"""Run against an isolated server with sv_show_world_when_connect set to a cold world.

python3 tests/world_lifecycle.py /path/to/server.log 3
For a stress run, add --cycles 20 --clients 4. Use a disposable server
on loopback UDP 8310 configured to accept the requested local connections.
"""

import argparse
import re
import socket
import time
from contextlib import ExitStack, contextmanager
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
            yield client
        finally:
            client.send(control + b"\x04done\0" + token)


def initialized_worlds(text):
    return [int(value) for value in re.findall(r"world init: .*?\(ID: (\d+)\)", text)]


def wait_for_map_packet(client):
    deadline = time.monotonic() + 15
    while (remaining := deadline - time.monotonic()) > 0:
        client.settimeout(remaining)
        packet = client.recv(2048)
        # MAP_DETAILS and MAP_CHANGE are flushed together. Ignore standalone capabilities.
        if len(packet) >= 3 and not (packet[0] & 16) and packet[2] >= 2:
            return
    raise TimeoutError("No map response")


def check(log, world, cycles=2, clients=2):
    if cycles < 1 or clients < 2:
        raise ValueError("Expected at least one cycle and two clients")
    baseline = log.read_text(errors="replace")
    if not {0, 1}.issubset(initialized_worlds(baseline)):
        raise RuntimeError("Tutorial and Main must already be running")
    start = log.stat().st_size
    if world in initialized_worlds(baseline) and f"Unloaded world {world}\n" not in baseline:
        raise RuntimeError("Expected a cold world")

    def counts():
        with log.open("rb") as stream:
            stream.seek(start)
            lines = stream.read().decode(errors="replace")
        if re.search(r"Unloaded world [01]$", lines, re.MULTILINE):
            raise RuntimeError("A permanent world was unloaded")
        return initialized_worlds(lines).count(world), lines.count(f"Unloaded world {world}\n")

    def wait_for(expected):
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline:
            if counts() == expected:
                return
            time.sleep(0.05)
        raise RuntimeError(f"Expected loads/unloads {expected}, observed {counts()}")

    for cycle in range(1, cycles + 1):
        with connecting() as first:
            with ExitStack() as peers:
                others = [peers.enter_context(connecting()) for _ in range(clients - 1)]
                wait_for((cycle, cycle - 1))
                for client in [first, *others]:
                    wait_for_map_packet(client)
            time.sleep(0.25)
            if counts() != (cycle, cycle - 1):
                raise RuntimeError("World released with a client still downloading")
        wait_for((cycle, cycle))
    print(f"World {world}: {cycles} shared load/unload cycles with {clients} clients passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("world", type=int)
    parser.add_argument("--cycles", type=int, default=2)
    parser.add_argument("--clients", type=int, default=2)
    args = parser.parse_args()
    check(args.log, args.world, args.cycles, args.clients)
