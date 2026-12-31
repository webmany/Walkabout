#!/usr/bin/env python3
"""Run AmigaDOS commands on the test machine's serial Shell (AUX:).

    amiga_shell.py "version" "list WA:"     run commands, print their output
    amiga_shell.py --wait                   wait until the Shell answers

The machine's S:User-Startup starts "NewShell AUX:" with the prompt
"AUX n> "; WinUAE exposes the serial port on TCP (default 127.0.0.1:2323).
"""

import argparse
import re
import socket
import sys
import time

PROMPT = re.compile(rb"AUX \d+> $")


def read_until_prompt(sock, timeout):
    buf = b""
    end = time.time() + timeout
    while time.time() < end:
        sock.settimeout(max(0.05, end - time.time()))
        try:
            chunk = sock.recv(4096)
        except socket.timeout:
            break
        if not chunk:
            break
        buf += chunk
        if PROMPT.search(buf):
            return buf, True
    return buf, False


def drain(sock, quiet=0.7):
    """Discard output until the line has been quiet for a moment (left-over
    prompts from the wake-up nudges)."""
    while True:
        sock.settimeout(quiet)
        try:
            if not sock.recv(4096):
                return
        except socket.timeout:
            return


def clean(data, command):
    text = data.decode("latin-1").replace("\n\r", "\n").replace("\r\n", "\n").replace("\r", "\n")
    text = re.sub(r"(\x1b\[|\x9b)[0-9;?]*[ -/]*[@-~]", "", text)   # ESC[ and Amiga CSI codes
    lines = text.split("\n")
    if lines and lines[0].strip() == command.strip():
        lines = lines[1:]                                     # echoed command
    while lines and (not lines[-1].strip() or re.match(r"^AUX \d+>\s*$", lines[-1])):
        lines = lines[:-1]                                    # trailing prompt
    return "\n".join(lines).rstrip()


def connect(host, port, wait):
    end = time.time() + wait
    while True:
        try:
            return socket.create_connection((host, port), timeout=5)
        except OSError:
            if time.time() > end:
                raise
            time.sleep(1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("commands", nargs="*")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=2323)
    ap.add_argument("--timeout", type=float, default=15, help="seconds to wait for each command")
    ap.add_argument("--wait", action="store_true", help="wait up to 90 s for the Shell to answer")
    args = ap.parse_args()

    sock = connect(args.host, args.port, 90 if args.wait else 5)
    # Nudge the Shell so it prints a fresh prompt, and drain anything pending.
    deadline = time.time() + (90 if args.wait else args.timeout)
    ready = False
    while time.time() < deadline and not ready:
        sock.sendall(b"\r")
        _, ready = read_until_prompt(sock, 3)
    if not ready:
        print("No answer from the Amiga's serial Shell.", file=sys.stderr)
        return 1
    drain(sock)
    if args.wait and not args.commands:
        print("Shell is ready.")

    status = 0
    for cmd in args.commands:
        sock.sendall(cmd.encode("latin-1") + b"\r")
        out, ok = read_until_prompt(sock, args.timeout)
        print(clean(out, cmd))
        if not ok:
            print(f"(no prompt after {args.timeout:.0f} s; the command may still be running)", file=sys.stderr)
            status = 1
            break
    sock.close()
    return status


if __name__ == "__main__":
    sys.exit(main())
