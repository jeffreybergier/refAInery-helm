"""Isolated HTTPS fixture for the native media transport test."""

import http.server
import pathlib
import ssl
import subprocess
import sys
import tempfile
import threading
import time


class MediaFixture(http.server.BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def do_POST(self):
        if (self.path != '/api/rec/control' or
                self.headers.get('X-RefAInery-Request') != 'rec-control' or
                self.headers.get('Origin') != f'https://{self.headers.get("Host")}' or
                self.headers.get('Content-Type') != 'application/json' or
                self.rfile.read(2) != b'{}'):
            self.send_error(400)
            return
        self.send_response(200)
        self.send_header('Content-Length', '2')
        self.end_headers()
        self.wfile.write(b'{}')

    def do_GET(self):
        if self.headers.get('Authorization') != 'Bearer rfn_' + '0' * 64:
            self.send_error(401)
            return
        if self.path == '/api/sync?once=1':
            first = b'event: reset\ndata: {}\n\n'
            tail = b'event: snapshot\ndata: {"sessions":[]}\n\nevent: ready\ndata: {}\n\n'
            self.send_response(200)
            self.send_header('Content-Type', 'text/event-stream')
            self.send_header('Content-Length', str(len(first) + len(tail)))
            self.end_headers()
            self.wfile.write(first)
            time.sleep(2.1)
            try:
                self.wfile.write(tail)
            except (BrokenPipeError, ConnectionResetError, ssl.SSLEOFError):
                pass
            return
        if self.path == '/api/redirect':
            self.send_response(302)
            self.send_header('Location', '/api/file')
            self.send_header('Content-Length', '0')
            self.end_headers()
            return
        if self.path == '/api/file':
            if self.headers.get('Range') != 'bytes=2-4' or self.headers.get('If-Range') != '"rv_test"':
                self.send_error(416)
                return
        headers = {
            'Content-Range': 'bytes 2-4/8',
            'ETag': '"rv_test"',
            'Content-Type': 'video/mp4',
            'Content-Length': '3',
        }
        if self.path in ('/api/oversize', '/api/short'):
            headers['Content-Length'] = '4'
        if self.path == '/api/long-header':
            headers['ETag'] = 'r' * 132
        if self.path == '/api/encoded':
            headers['Content-Encoding'] = 'gzip'
        self.send_response(206)
        for k, v in headers.items():
            self.send_header(k, v)
        if self.path == '/api/conflict':
            self.send_header('etag', '"rv_other"')
        self.end_headers()
        try:
            self.wfile.write(b'abcd' if self.path == '/api/oversize' else b'abc')
        except (BrokenPipeError, ConnectionResetError, ssl.SSLEOFError):
            pass  # The transport may close before reading a rejected response.


def main(binary):
    with tempfile.TemporaryDirectory() as directory:
        cert = pathlib.Path(directory) / 'cert.pem'
        key = pathlib.Path(directory) / 'key.pem'
        subprocess.run(['openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes',
                        '-days', '1', '-subj', '/CN=localhost', '-addext',
                        'subjectAltName=DNS:localhost', '-keyout', key, '-out', cert],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        with http.server.ThreadingHTTPServer(('127.0.0.1', 0), MediaFixture) as server:
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.load_cert_chain(cert, key)
            server.socket = context.wrap_socket(server.socket, server_side=True)
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            try:
                subprocess.run([binary, f'https://localhost:{server.server_port}', cert], check=True)
            finally:
                server.shutdown()
                thread.join()


if __name__ == '__main__':
    main(sys.argv[1])
