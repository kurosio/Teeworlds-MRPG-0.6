"""One loopback-only transport test against the server build."""
from http.client import HTTPConnection
import json
from pathlib import Path
import subprocess
import sys
import threading
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from balance_http import Handler, MAX_INPUT, Server

BINARY = Path(sys.argv.pop(1)).resolve()


class Transport(unittest.TestCase):
    def test_contract(self):
        catalog = (ROOT / 'src/game/server/core/balance/catalog.inc').read_text()
        rows = [json.loads('[' + line[1:-2] + ']') for line in catalog.splitlines() if line.startswith('{')]
        settings = {row[1]: json.loads(row[2]) for row in rows}
        payload = json.dumps({'settings': settings, 'request': {}}).encode()
        expected = subprocess.check_output([BINARY], input=payload, timeout=3)
        self.assertEqual(len(json.loads(expected)), 432)
        with Server(('127.0.0.1', 0), Handler) as server:
            server.binary = BINARY
            threading.Thread(target=server.serve_forever, daemon=True).start()

            def request(status, method, path, body=None, mime='application/json'):
                conn = HTTPConnection(*server.server_address, timeout=3)
                try:
                    conn.request(method, path, body, {'Content-Type': mime})
                    response = conn.getresponse()
                    self.assertEqual(response.status, status)
                    return response.read()
                finally:
                    conn.close()

            try:
                self.assertEqual(json.loads(request(200, 'GET', '/health')), {'ok': True})
                self.assertEqual(request(200, 'POST', '/simulate', payload), expected)
                request(404, 'GET', '/simulate')
                request(404, 'POST', '/health')
                request(415, 'POST', '/simulate', b'{}', 'text/plain')
                request(400, 'POST', '/simulate', b'{')
                request(422, 'POST', '/simulate', b'{}')
                request(413, 'POST', '/simulate', b'x' * (MAX_INPUT + 1))
                server.binary = BINARY / 'missing'
                request(503, 'GET', '/health')
                request(503, 'POST', '/simulate', payload)
            finally:
                server.shutdown()


if __name__ == '__main__':
    unittest.main()
