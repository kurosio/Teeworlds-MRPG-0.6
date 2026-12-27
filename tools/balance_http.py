"""Private HTTP transport for the server's fixed mrpg-balance evaluator."""
import argparse
import fcntl
import json
import os
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import socket
import struct
import subprocess
from threading import BoundedSemaphore
import time

MAX_INPUT = 128 * 1024
MAX_OUTPUT = 2 * 1024 * 1024


def bridge_address():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        # SIOCGIFADDR returns the IPv4 address in ifreq.ifr_addr.
        data = fcntl.ioctl(sock, 0x8915, struct.pack('256s', b'docker0'))
        return socket.inet_ntoa(data[20:24])


class Server(ThreadingHTTPServer):
    slots = BoundedSemaphore(8)

    def process_request(self, request, client_address):
        if not self.slots.acquire(blocking=False):
            self.shutdown_request(request)
            return
        try:
            super().process_request(request, client_address)
        except Exception:
            self.slots.release()
            raise

    def process_request_thread(self, request, client_address):
        try:
            super().process_request_thread(request, client_address)
        finally:
            self.slots.release()


class Handler(BaseHTTPRequestHandler):
    timeout = 3

    def log_request(self, *args):
        pass

    def reply(self, status, body=b'{"error":"invalid request"}'):
        self.send_response(status)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Connection', 'close')
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path != '/health':
            return self.reply(404)
        if not os.access(self.server.binary, os.X_OK):
            return self.reply(503, b'{"ok":false}')
        self.reply(200, b'{"ok":true}')

    def do_POST(self):
        if self.path != '/simulate':
            return self.reply(404)
        if self.headers.get_content_type() != 'application/json':
            return self.reply(415)
        sizes = self.headers.get_all('Content-Length', [])
        if 'Transfer-Encoding' in self.headers or len(sizes) != 1 or not sizes[0].isascii() or not sizes[0].isdigit():
            return self.reply(400)
        if len(sizes[0]) > 6 or int(sizes[0]) > MAX_INPUT:
            return self.reply(413)
        size = int(sizes[0])
        body = self.rfile.read(size)
        if len(body) != size:
            return self.reply(400)
        try:
            payload = json.loads(body.decode('utf-8'))
        except (ValueError, RecursionError):
            return self.reply(400)
        if not isinstance(payload, dict) or not isinstance(payload.get('request'), dict) or \
                not isinstance(payload.get('settings'), dict) or len(payload['settings']) != 53:
            return self.reply(422)
        try:
            result = subprocess.run([self.server.binary], input=body, stdout=subprocess.PIPE,
                                    stderr=subprocess.DEVNULL, env={}, timeout=2)
        except (OSError, subprocess.TimeoutExpired):
            return self.reply(503, b'{"error":"model unavailable"}')
        if result.returncode == 1:
            return self.reply(422)
        if result.returncode or not 0 < len(result.stdout) <= MAX_OUTPUT:
            return self.reply(503, b'{"error":"model unavailable"}')
        self.reply(200, result.stdout)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--binary', type=Path, default=Path(__file__).with_name('mrpg-balance'))
    parser.add_argument('--loopback', action='store_true', help='Use 127.0.0.1 for local testing')
    parser.add_argument('--port', type=int, default=8787)
    args = parser.parse_args()
    while True:
        try:
            address = '127.0.0.1' if args.loopback else bridge_address()
            break
        except OSError:
            # Docker can be installed after the game server. Never fall back to a wildcard.
            time.sleep(10)
    with Server((address, args.port), Handler) as server:
        server.binary = args.binary.resolve()
        server.serve_forever()


if __name__ == '__main__':
    main()
