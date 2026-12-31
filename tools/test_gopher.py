#!/usr/bin/env python3
"""A small read-only gopher server for testing gopher:// in WinUAE.

    python3 -I tools/test_gopher.py [port]      (default 7070, 127.0.0.1 only)

Serves tests/pages: directories are menus, files are text (0), pictures
(g/I), HTML (h) or binaries (9). The root menu also has information
lines, a search (selector /find, matching file names), a web link, a
telnet item and an error line. Enough for Walkabout's gopher client;
not for real use.
"""
import os
import socketserver
import sys

ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tests', 'pages'))
HOST = '127.0.0.1'
PORT = 7070


def item_type(name, full):
    if os.path.isdir(full):
        return '1'
    low = name.lower()
    if low.endswith('.gif'):
        return 'g'
    if low.endswith(('.jpg', '.jpeg', '.png')):
        return 'I'
    if low.endswith(('.html', '.htm')):
        return 'h'
    if low.endswith(('.txt', '.css', '.c', '.h')) or low.startswith('readme'):
        return '0'
    return '9'


def line(kind, text, selector='', host=HOST, port=None):
    return '%s%s\t%s\t%s\t%d\r\n' % (kind, text, selector, host, port or PORT)


def info(text):
    return 'i%s\t\terror.host\t1\r\n' % text


def menu_for(sel, full):
    out = []
    if sel in ('', '/'):
        out += [info('Walkabout test gopher server'),
                info('----------------------------'),
                info(''),
                line('7', 'Search file names', '/find'),
                line('h', 'The test web server', 'URL:http://127.0.0.1:8089/'),
                line('8', 'A telnet BBS (not opened by browsers)', '', 'bbs.example.org', 23),
                line('3', 'An error line, shown as text', '', 'error.host', 1),
                info('')]
    for name in sorted(os.listdir(full), key=str.lower):
        if name.startswith('.'):
            continue
        f = os.path.join(full, name)
        out.append(line(item_type(name, f), name + ('/' if os.path.isdir(f) else ''),
                        sel.rstrip('/') + '/' + name))
    return ''.join(out) + '.\r\n'


def search(words):
    words = words.lower().split()
    out = [info('Files whose names hold: ' + ' '.join(words)), info('')]
    found = 0
    for dirpath, dirs, files in os.walk(ROOT):
        for name in sorted(files):
            if all(w in name.lower() for w in words):
                rel = os.path.relpath(os.path.join(dirpath, name), ROOT).replace(os.sep, '/')
                out.append(line(item_type(name, os.path.join(dirpath, name)), rel, '/' + rel))
                found += 1
    if not found:
        out.append(info('Nothing found.'))
    return ''.join(out) + '.\r\n'


class Handler(socketserver.StreamRequestHandler):
    def handle(self):
        req = self.rfile.readline(4096).decode('latin-1').rstrip('\r\n')
        sel, _, words = req.partition('\t')
        sys.stderr.write('gopher: %r\n' % req)
        if sel == '/find':
            self.wfile.write(search(words).encode('latin-1'))
            return
        full = os.path.realpath(os.path.join(ROOT, sel.lstrip('/')))
        if (full != ROOT and not full.startswith(ROOT + os.sep)) or not os.path.exists(full):
            self.wfile.write(('3Not found: %s\terror\terror.host\t1\r\n.\r\n' % sel).encode('latin-1'))
            return
        if os.path.isdir(full):
            self.wfile.write(menu_for(sel, full).encode('latin-1'))
            return
        with open(full, 'rb') as f:
            data = f.read()
        if item_type(os.path.basename(full), full) == '0':
            # text items: lines starting "." are doubled, then a "." line ends it
            data = b''.join((b'.' + l if l.startswith(b'.') else l)
                            for l in data.splitlines(True)) + b'.\r\n'
        self.wfile.write(data)


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


if __name__ == '__main__':
    if len(sys.argv) > 1:
        PORT = int(sys.argv[1])
    with Server((HOST, PORT), Handler) as s:
        print('gopher://%s:%d/ serving %s' % (HOST, PORT, ROOT))
        s.serve_forever()
