#!/usr/bin/env python3
"""A small read-only FTP server for testing ftp:// in WinUAE.

    python3 -I tools/test_ftp.py [port]      (default 2121, 127.0.0.1 only)

Serves tests/pages to anyone (anonymous or any user and password), in
passive mode only, with Unix-style LIST output. Enough for Walkabout's
FTP client; not for real use.
"""
import os
import socket
import socketserver
import stat
import sys
import time

ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tests', 'pages'))


def list_line(path, name):
    st = os.stat(path)
    kind = 'd' if stat.S_ISDIR(st.st_mode) else '-'
    when = time.strftime('%b %d %H:%M', time.localtime(st.st_mtime))
    return '%srw-r--r--   1 ftp      ftp  %10d %s %s\r\n' % (kind, st.st_size, when, name)


class Handler(socketserver.StreamRequestHandler):
    def reply(self, text):
        self.wfile.write((text + '\r\n').encode('latin-1'))

    def real(self, arg):
        """The file for an FTP path, kept inside ROOT, or None."""
        p = arg if arg.startswith('/') else os.path.join(self.cwd, arg)
        full = os.path.realpath(os.path.join(ROOT, p.lstrip('/')))
        if full != ROOT and not full.startswith(ROOT + os.sep):
            return None
        return full

    def data_conn(self):
        if not self.pasv:
            self.reply('425 Use PASV first')
            return None
        conn, _ = self.pasv.accept()
        self.pasv.close()
        self.pasv = None
        return conn

    def handle(self):
        self.cwd = '/'
        self.pasv = None
        self.reply('220 Walkabout test FTP server')
        for raw in self.rfile:
            line = raw.decode('latin-1').rstrip('\r\n')
            cmd, _, arg = line.partition(' ')
            cmd = cmd.upper()
            print('FTP', cmd, arg if cmd != 'PASS' else '***', flush=True)
            if cmd == 'USER':
                self.reply('331 Any password will do')
            elif cmd == 'PASS':
                self.reply('230-Welcome.\r\n230 Logged in')
            elif cmd == 'SYST':
                self.reply('215 UNIX Type: L8')
            elif cmd in ('TYPE', 'MODE', 'STRU', 'NOOP'):
                self.reply('200 OK')
            elif cmd == 'PWD':
                self.reply('257 "%s"' % self.cwd)
            elif cmd in ('CWD', 'CDUP'):
                p = self.real('..' if cmd == 'CDUP' else arg)
                if p and os.path.isdir(p):
                    self.cwd = '/' + os.path.relpath(p, ROOT).replace('.', '') if p != ROOT else '/'
                    self.reply('250 OK')
                else:
                    self.reply('550 No such directory')
            elif cmd == 'SIZE':
                p = self.real(arg)
                if p and os.path.isfile(p):
                    self.reply('213 %d' % os.path.getsize(p))
                else:
                    self.reply('550 No such file')
            elif cmd == 'PASV':
                if self.pasv:
                    self.pasv.close()
                self.pasv = socket.socket()
                self.pasv.bind(('127.0.0.1', 0))
                self.pasv.listen(1)
                port = self.pasv.getsockname()[1]
                # a router-style inside address, which the client should ignore
                self.reply('227 Entering Passive Mode (10,0,0,99,%d,%d)' % (port // 256, port % 256))
            elif cmd in ('LIST', 'NLST'):
                p = self.real(arg if arg and not arg.startswith('-') else '.')
                if not p or not os.path.isdir(p):
                    self.reply('550 No such directory')
                    continue
                self.reply('150 Here comes the listing')
                conn = self.data_conn()
                if conn:
                    for n in sorted(os.listdir(p)):
                        conn.sendall((list_line(os.path.join(p, n), n) if cmd == 'LIST' else n + '\r\n')
                                     .encode('latin-1', 'replace'))
                    conn.close()
                    self.reply('226 Done')
            elif cmd == 'RETR':
                p = self.real(arg)
                if not p or not os.path.isfile(p):
                    self.reply('550 No such file')
                    continue
                self.reply('150 Sending')
                conn = self.data_conn()
                if conn:
                    with open(p, 'rb') as f:
                        while True:
                            b = f.read(4096)
                            if not b:
                                break
                            conn.sendall(b)
                            time.sleep(0.01)     # slow enough to watch the progress
                    conn.close()
                    self.reply('226 Transfer complete')
            elif cmd == 'QUIT':
                self.reply('221 Bye')
                return
            else:
                self.reply('502 Not implemented')


if __name__ == '__main__':
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 2121
    socketserver.ThreadingTCPServer.allow_reuse_address = True
    socketserver.ThreadingTCPServer(('127.0.0.1', port), Handler).serve_forever()
