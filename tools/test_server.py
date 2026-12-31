#!/usr/bin/env python3
"""Serve tests/pages for testing in WinUAE, and echo form submissions.

    python3 -I tools/test_server.py [port]      (default 8089, 127.0.0.1 only)

GET or POST /echo shows the method and the fields that arrived, so form
sending can be checked from the Amiga.

/cookies shows the cookies the browser sent and has forms to set and
remove them; POST /login sets a cookie on a 303 redirect back to it.

/download?size=N&name=F sends N bytes as an attachment called F, slowly
enough to watch (and Stop) the download; with inline=1 it is a slow
text page instead. /map?x,y shows where an ismap
picture was clicked.

POST /upload lists the parts of a multipart/form-data upload
(tests/pages/upload.html), with each file's size and MD5.

/private needs the name amiga and password boing (Basic authentication).

/chunked?file=F sends a page with chunked transfer encoding. Replies are
HTTP/1.1 with keep-alive; each new connection is logged, so reuse can be
seen.

/packed?enc=gzip|deflate|raw&file=F sends tests/pages/F (default
tables.html) compressed that way, and the page says what the browser
offered in Accept-Encoding; with dl=1 as an attachment.
"""
import html
import http.server
import os
import sys
import urllib.parse

PAGES = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tests', 'pages')


CONNECTIONS = [0]


class Handler(http.server.SimpleHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'          # keep-alive, so connection reuse can be tested

    def __init__(self, *a, **kw):
        super().__init__(*a, directory=PAGES, **kw)

    def setup(self):
        super().setup()
        CONNECTIONS[0] += 1
        sys.stderr.write('connection %d from port %d\n' % (CONNECTIONS[0], self.client_address[1]))

    def chunked(self, query):
        """tests/pages/F (default tables.html) sent in uneven chunks, with an
        extension and a trailer, as servers without a length do."""
        q = dict(urllib.parse.parse_qsl(query))
        name = os.path.basename(q.get('file', 'tables.html'))
        with open(os.path.join(PAGES, name), 'rb') as f:
            page = f.read()
        page = page.replace(b'</body>', b'<hr><p><b>Chunked test:</b> this page came in chunks.</p></body>')
        self.send_response(200)
        self.send_header('Content-Type', 'text/html')
        self.send_header('Transfer-Encoding', 'chunked')
        self.end_headers()
        i, sizes, k = 0, [1, 7, 300, 2, 4096, 50], 0
        while i < len(page):
            n = sizes[k % len(sizes)]
            k += 1
            part = page[i:i + n]
            i += n
            ext = b';note=x' if k == 3 else b''
            self.wfile.write(b'%X%s\r\n%s\r\n' % (len(part), ext, part))
        self.wfile.write(b'0\r\nX-Trailer: done\r\n\r\n')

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

    def cookies(self, query):
        q = dict(urllib.parse.parse_qsl(query, keep_blank_values=True))
        headers = []
        if q.get('name'):
            c = '%s=%s; Path=/' % (q['name'], urllib.parse.quote(q.get('value', '')))
            if q.get('keep'):
                c += '; Max-Age=2592000'
            headers.append(c)
        if q.get('remove'):
            headers.append('%s=; Path=/; Expires=Thu, 01 Jan 1970 00:00:00 GMT' % q['remove'])
        if headers:                   # set them, then show the plain page
            self.send_response(302)
            for c in headers:
                self.send_header('Set-Cookie', c)
            self.send_header('Location', '/cookies')
            self.send_header('Content-Length', '0')
            self.end_headers()
            return
        sent = self.headers.get('Cookie', '')
        rows = ''.join('<tr><td><b>%s</b></td><td><tt>%s</tt></td></tr>' %
                       (html.escape(k.strip()), html.escape(urllib.parse.unquote(v)))
                       for k, _, v in (c.partition('=') for c in sent.split(';') if c.strip()))
        body = ('<html><head><title>Cookies</title></head><body><h2>Cookies</h2>'
                '<p>The browser sent: <tt>%s</tt></p>'
                '<table border=1 cellpadding=3><tr><th>Name</th><th>Value</th></tr>%s</table>'
                '<form action=/cookies><p>Name <input name=name size=10> Value <input name=value size=15> '
                '<input type=checkbox name=keep value=1> Keep for 30 days <input type=submit value=Set></form>'
                '<form action=/cookies><p>Remove <input name=remove size=10> <input type=submit value=Remove></form>'
                '<form action=/login method=post><p>User <input name=user size=10> '
                '<input type=submit value="Log in"></form></body></html>'
                % (html.escape(sent) or '(nothing)', rows)).encode('utf-8')
        self.send_response(200)
        self.send_header('Content-Type', 'text/html; charset=utf-8')
        self.send_header('Cache-Control', 'no-store')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        path, _, query = self.path.partition('?')
        if path == '/echo':
            self.echo('GET', query)
        elif path == '/cookies':
            self.cookies(query)
        elif path == '/download':
            self.download(query)
        elif path == '/private':
            import base64
            want = 'Basic ' + base64.b64encode(b'amiga:boing').decode()
            if self.headers.get('Authorization') == want:
                body = (b'<html><head><title>Private</title></head><body><h2>Logged in</h2>'
                        b'<p>The name and password were accepted.</p></body></html>')
                self.send_response(200)
            else:
                body = b'<html><body><h2>401 Authorization Required</h2></body></html>'
                self.send_response(401)
                self.send_header('WWW-Authenticate', 'Basic realm="Test area"')
            self.send_header('Content-Type', 'text/html')
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        elif path == '/chunked':
            self.chunked(query)
        elif path == '/packed':
            self.packed(query)
        elif path == '/map':
            body = ('<html><head><title>Map click</title></head><body><h2>You clicked at %s</h2>'
                    '<p><a href=maps.html>Back to the map page</a></body></html>'
                    % html.escape(query or '(nowhere)')).encode('utf-8')
            self.send_response(200)
            self.send_header('Content-Type', 'text/html')
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        elif path.lower().endswith(('.gif', '.png', '.jpg')) and os.path.isfile(os.path.join(PAGES, os.path.basename(path))):
            self.picture(path, query)
        else:
            super().do_GET()

    def picture(self, path, query):
        """Pictures honour 'Range: bytes=0-N' (206 with those bytes); with
        ?slow=1 a whole picture waits 3 seconds, to see the page before it."""
        import re, time
        with open(os.path.join(PAGES, os.path.basename(path)), 'rb') as f:
            data = f.read()
        ctype = {'gif': 'image/gif', 'png': 'image/png', 'jpg': 'image/jpeg'}[path.lower().rsplit('.', 1)[1]]
        m = re.match(r'bytes=(\d+)-(\d*)$', self.headers.get('Range', ''))
        if m:
            first = int(m.group(1))
            last = min(int(m.group(2)) if m.group(2) else len(data) - 1, len(data) - 1)
            part = data[first:last + 1]
            print('RANGE %s %d-%d of %d' % (path, first, last, len(data)), flush=True)
            self.send_response(206)
            self.send_header('Content-Range', 'bytes %d-%d/%d' % (first, last, len(data)))
            self.send_header('Content-Type', ctype)
            self.send_header('Content-Length', str(len(part)))
            self.end_headers()
            self.wfile.write(part)
            return
        if 'slow=1' in query:
            time.sleep(3)
        print('WHOLE %s %d bytes' % (path, len(data)), flush=True)
        self.send_response(200)
        self.send_header('Content-Type', ctype)
        self.send_header('Cache-Control', 'no-store')
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def packed(self, query):
        import zlib
        q = dict(urllib.parse.parse_qsl(query))
        enc = q.get('enc', 'gzip')
        name = os.path.basename(q.get('file', 'tables.html'))
        with open(os.path.join(PAGES, name), 'rb') as f:
            page = f.read()
        offered = self.headers.get('Accept-Encoding', '(nothing)')
        page = page.replace(b'</body>', ('<hr><p><b>Packed test:</b> sent %s-compressed; the browser offered '
                                          '"%s".</p></body>' % (enc, html.escape(offered))).encode())
        wbits = {'gzip': 31, 'deflate': 15, 'raw': -15}[enc]
        z = zlib.compressobj(9, zlib.DEFLATED, wbits)
        body = z.compress(page) + z.flush()
        self.send_response(200)
        self.send_header('Content-Type', 'text/html')
        self.send_header('Content-Encoding', 'gzip' if enc == 'gzip' else 'deflate')
        if q.get('dl'):              # as a download (saved unpacked)
            self.send_header('Content-Disposition', 'attachment; filename="%s"' % name)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def download(self, query):
        import time
        q = dict(urllib.parse.parse_qsl(query))
        size = min(int(q.get('size', '100000')), 20 * 1024 * 1024)
        name = q.get('name', 'test.bin')
        self.send_response(200)
        if q.get('inline'):          # a slow text page instead (to try Stop)
            self.send_header('Content-Type', 'text/plain')
        else:
            self.send_header('Content-Type', 'application/octet-stream')
            self.send_header('Content-Disposition', 'attachment; filename="%s"' % name.replace('"', ''))
        self.send_header('Content-Length', str(size))
        self.end_headers()
        chunk = (b'Slow text line for testing Stop.\n' * 248) if q.get('inline') else bytes(range(256)) * 32
        sent = 0
        try:
            while sent < size:
                n = min(len(chunk), size - sent)
                self.wfile.write(chunk[:n])
                sent += n
                time.sleep(0.02)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def upload(self):
        """multipart/form-data: list the parts, with sizes and MD5s of files."""
        import hashlib
        ctype = self.headers.get('Content-Type', '')
        n = int(self.headers.get('Content-Length') or 0)
        data = self.rfile.read(n) if n else b''
        rows = []
        if 'boundary=' in ctype:
            b = b'--' + ctype.split('boundary=', 1)[1].strip().encode()
            for part in data.split(b)[1:]:
                if part.startswith(b'--'):
                    break
                head, _, body = part[2:].partition(b'\r\n\r\n')
                body = body[:-2] if body.endswith(b'\r\n') else body
                head = head.decode('utf-8', 'replace')
                if 'filename=' in head:
                    desc = '%d bytes, MD5 %s' % (len(body), hashlib.md5(body).hexdigest())
                else:
                    desc = repr(body.decode('utf-8', 'replace'))
                rows.append('<li><tt>%s</tt><br>%s' % (html.escape(head), html.escape(desc)))
        page = ('<html><head><title>Upload received</title></head><body><h2>Upload received</h2>'
                '<p>Content-Type: <tt>%s</tt>, %d bytes</p><ul>%s</ul></body></html>'
                % (html.escape(ctype), len(data), ''.join(rows))).encode('utf-8')
        self.send_response(200)
        self.send_header('Content-Type', 'text/html; charset=utf-8')
        self.send_header('Content-Length', str(len(page)))
        self.end_headers()
        self.wfile.write(page)

    def do_POST(self):
        path = self.path.partition('?')[0]
        if path == '/upload':
            return self.upload()          # reads the (binary) body itself
        n = int(self.headers.get('Content-Length') or 0)
        data = self.rfile.read(n).decode('utf-8', 'replace') if n else ''
        if path == '/echo':
            self.echo('POST', data)
        elif path == '/login':
            user = dict(urllib.parse.parse_qsl(data)).get('user', 'nobody')
            self.send_response(303)
            self.send_header('Set-Cookie', 'session=%s; Path=/; HttpOnly' % urllib.parse.quote(user))
            self.send_header('Location', '/cookies')
            self.send_header('Content-Length', '0')
            self.end_headers()
        else:
            self.send_error(404)


if __name__ == '__main__':
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8089
    http.server.ThreadingHTTPServer(('127.0.0.1', port), Handler).serve_forever()
