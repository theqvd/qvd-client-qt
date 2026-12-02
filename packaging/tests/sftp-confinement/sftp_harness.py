#!/usr/bin/env python3
"""Validation harness for the vendored, MAC-confined sftp-server.

Reproduces EXACTLY how the QVD client launches sftp-server for the
"shared folders" feature (slavesharefolderwithvm.cpp): a real TCP socket,
fork(), chdir(shared_folder), dup2(socket -> stdin/stdout), execv(binary,
["sftp-server", "-e"]). Then it speaks the raw SFTP v3 wire protocol over
that socket from the parent (as the VM's slave server would) and reports
whether each operation succeeded or was denied.

Using a real inherited TCP socket matters: under SELinux the child domain
needs explicit permission to use the parent's tcp_socket, which a
pipe-based test (e.g. `sftp -D`) would not exercise.

stdlib only, Python >= 3.6.

Usage:
  sftp_harness.py --server /usr/lib/qvd/bin/sftp-server --share DIR \\
      read  <path>            # SSH_FXP_OPEN(READ)+READ
  ... write <path> <text>     # SSH_FXP_OPEN(WRITE|CREAT|TRUNC)+WRITE
  ... ls    <path>            # SSH_FXP_OPENDIR+READDIR

Paths may be relative (to the shared dir, like the real client) or absolute
(what a malicious/compromised VM would attempt).
Exit code: 0 = operation succeeded, 3 = server denied it (permission),
2 = other SFTP error, 1 = harness/protocol error.
"""

import argparse
import os
import socket
import struct
import sys

FXP_INIT, FXP_VERSION = 1, 2
FXP_OPEN, FXP_CLOSE, FXP_READ, FXP_WRITE = 3, 4, 5, 6
FXP_OPENDIR, FXP_READDIR = 11, 12
FXP_STATUS, FXP_HANDLE, FXP_DATA, FXP_NAME = 101, 102, 103, 104

FXF_READ, FXF_WRITE, FXF_CREAT, FXF_TRUNC = 0x1, 0x2, 0x8, 0x10

FX_OK, FX_EOF, FX_NO_SUCH_FILE, FX_PERMISSION_DENIED = 0, 1, 2, 3

STATUS_NAMES = {0: "OK", 1: "EOF", 2: "NO_SUCH_FILE", 3: "PERMISSION_DENIED",
                4: "FAILURE", 5: "BAD_MESSAGE", 6: "NO_CONNECTION",
                7: "CONNECTION_LOST", 8: "OP_UNSUPPORTED"}


def u32(v):
    return struct.pack(">I", v)


def u64(v):
    return struct.pack(">Q", v)


def s(b):
    if isinstance(b, str):
        b = b.encode()
    return u32(len(b)) + b


class Sftp:
    def __init__(self, sock):
        self.sock = sock
        self.rid = 0

    def send_pkt(self, payload):
        self.sock.sendall(u32(len(payload)) + payload)

    def recv_exact(self, n):
        buf = b""
        while len(buf) < n:
            chunk = self.sock.recv(n - len(buf))
            if not chunk:
                raise EOFError("server closed connection")
            buf += chunk
        return buf

    def recv_pkt(self):
        (length,) = struct.unpack(">I", self.recv_exact(4))
        data = self.recv_exact(length)
        return data[0], data[1:]

    def handshake(self):
        self.send_pkt(bytes([FXP_INIT]) + u32(3))
        t, body = self.recv_pkt()
        if t != FXP_VERSION:
            raise RuntimeError("bad handshake reply type %d" % t)
        (ver,) = struct.unpack(">I", body[:4])
        print("SFTP handshake OK, server protocol version %d" % ver)

    def request(self, ptype, payload):
        self.rid += 1
        self.send_pkt(bytes([ptype]) + u32(self.rid) + payload)
        t, body = self.recv_pkt()
        (rid,) = struct.unpack(">I", body[:4])
        assert rid == self.rid, "response id mismatch"
        return t, body[4:]

    def parse_status(self, body):
        (code,) = struct.unpack(">I", body[:4])
        (mlen,) = struct.unpack(">I", body[4:8])
        msg = body[8:8 + mlen].decode(errors="replace")
        return code, msg

    def open(self, path, pflags):
        t, body = self.request(FXP_OPEN, s(path) + u32(pflags) + u32(0))
        if t == FXP_HANDLE:
            (hlen,) = struct.unpack(">I", body[:4])
            return body[4:4 + hlen], None
        code, msg = self.parse_status(body)
        return None, (code, msg)

    def opendir(self, path):
        t, body = self.request(FXP_OPENDIR, s(path))
        if t == FXP_HANDLE:
            (hlen,) = struct.unpack(">I", body[:4])
            return body[4:4 + hlen], None
        code, msg = self.parse_status(body)
        return None, (code, msg)

    def close(self, handle):
        self.request(FXP_CLOSE, s(handle))


def spawn_like_qvd_client(server_bin, share_dir):
    """fork + chdir + dup2(tcp socket -> 0/1) + execv, like the QVD client."""
    lsock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    lsock.bind(("127.0.0.1", 0))
    lsock.listen(1)
    client_side = socket.create_connection(lsock.getsockname())
    server_side, _ = lsock.accept()
    lsock.close()

    pid = os.fork()
    if pid == 0:
        try:
            os.chdir(share_dir)              # QDir::setCurrent(m_folder)
            os.dup2(server_side.fileno(), 0)  # close(0); dup(socket_fd)
            os.dup2(server_side.fileno(), 1)  # close(1); dup(socket_fd)
            os.execv(server_bin, [server_bin, "-e"])
        except Exception as e:
            sys.stderr.write("child failed: %s\n" % e)
        os._exit(100)
    server_side.close()
    return client_side, pid


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--server", default="/usr/lib/qvd/bin/sftp-server")
    ap.add_argument("--share", required=True, help="shared folder (cwd of sftp-server)")
    ap.add_argument("op", choices=["read", "write", "ls"])
    ap.add_argument("path")
    ap.add_argument("content", nargs="?", default="hello from qvd harness\n")
    args = ap.parse_args()

    sock, pid = spawn_like_qvd_client(args.server, args.share)
    print("sftp-server started, pid %d (parent will speak SFTP over TCP socket)" % pid)
    c = Sftp(sock)
    try:
        c.handshake()
    except EOFError:
        print("RESULT: server exited before handshake (killed by MAC policy?)")
        _, status = os.waitpid(pid, 0)
        print("child wait status: %d" % status)
        return 1

    rc = 1
    if args.op == "read":
        handle, err = c.open(args.path, FXF_READ)
        if handle is None:
            code, msg = err
            print("OPEN(%s) -> STATUS %s (%s)" % (args.path, STATUS_NAMES.get(code, code), msg))
            rc = 3 if code == FX_PERMISSION_DENIED else 2
        else:
            t, body = c.request(FXP_READ, s(handle) + u64(0) + u32(4096))
            if t == FXP_DATA:
                (dlen,) = struct.unpack(">I", body[:4])
                data = body[4:4 + dlen]
                print("READ(%s) -> %d bytes: %r" % (args.path, dlen, data[:80]))
                rc = 0
            else:
                code, msg = c.parse_status(body)
                print("READ(%s) -> STATUS %s (%s)" % (args.path, STATUS_NAMES.get(code, code), msg))
                rc = 3 if code == FX_PERMISSION_DENIED else 2
            c.close(handle)
    elif args.op == "write":
        handle, err = c.open(args.path, FXF_WRITE | FXF_CREAT | FXF_TRUNC)
        if handle is None:
            code, msg = err
            print("OPEN-W(%s) -> STATUS %s (%s)" % (args.path, STATUS_NAMES.get(code, code), msg))
            rc = 3 if code == FX_PERMISSION_DENIED else 2
        else:
            t, body = c.request(FXP_WRITE, s(handle) + u64(0) + s(args.content))
            code, msg = c.parse_status(body)
            print("WRITE(%s) -> STATUS %s (%s)" % (args.path, STATUS_NAMES.get(code, code), msg))
            rc = 0 if code == FX_OK else (3 if code == FX_PERMISSION_DENIED else 2)
            c.close(handle)
    elif args.op == "ls":
        handle, err = c.opendir(args.path)
        if handle is None:
            code, msg = err
            print("OPENDIR(%s) -> STATUS %s (%s)" % (args.path, STATUS_NAMES.get(code, code), msg))
            rc = 3 if code == FX_PERMISSION_DENIED else 2
        else:
            t, body = c.request(FXP_READDIR, s(handle))
            if t == FXP_NAME:
                (count,) = struct.unpack(">I", body[:4])
                print("READDIR(%s) -> %d entries" % (args.path, count))
                rc = 0
            else:
                code, msg = c.parse_status(body)
                print("READDIR(%s) -> STATUS %s (%s)" % (args.path, STATUS_NAMES.get(code, code), msg))
                rc = 3 if code == FX_PERMISSION_DENIED else 2
            c.close(handle)

    sock.close()
    try:
        os.waitpid(pid, 0)
    except ChildProcessError:
        pass
    return rc


if __name__ == "__main__":
    sys.exit(main())
