#!/usr/bin/env python3
"""Serve tests/pages for testing in WinUAE, and echo form submissions.

    python3 -I tools/test_server.py [port]      (default 8089, 127.0.0.1 only)

GET or POST /echo shows the method and the fields that arrived, so form
sending can be checked from the Amiga.
"""
import html
import http.server
import os
import sys
import urllib.parse

PAGES = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tests', 'pages')


class Handler(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *a, **kw):
        super().__init__(*a, directory=PAGES, **kw)

    def echo(self, method, data):
        fields = urllib.parse.parse_qsl(data, keep_blank_values=True)
        rows = ''.join('<tr><td><b>%s</b></td><td><tt>%s</tt></td></tr>' %
                       (html.escape(k), html.escape(v)) for k, v in fields)
        body = ('<html><head><title>Form received</title></head><body>'
                '<h2>Form received by %s</h2><table border=1 cellpadding=3>'
                '<tr><th>Field</th><th>Value</th></tr>%s</table>'
                '<p>Raw data: <tt>%s</tt></p></body></html>'
                % (method, rows, html.escape(data))).encode('utf-8')
        self.send_response(200)
        self.send_header('Content-Type', 'text/html; charset=utf-8')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        path, _, query = self.path.partition('?')
        if path == '/echo':
            self.echo('GET', query)
        else:
            super().do_GET()

    def do_POST(self):
        if self.path.partition('?')[0] != '/echo':
            self.send_error(404)
            return
        n = int(self.headers.get('Content-Length') or 0)
        data = self.rfile.read(n).decode('utf-8', 'replace') if n else ''
        self.echo('POST', data)


if __name__ == '__main__':
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8089
    http.server.ThreadingHTTPServer(('127.0.0.1', port), Handler).serve_forever()
