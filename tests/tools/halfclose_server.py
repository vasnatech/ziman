#!/usr/bin/env python3
"""An HTTP server that answers, then half-closes and never closes.

This is the one peer behaviour ziman's own `net` cannot produce, and the reason this helper is not
written in ziman: there is no half-close in the net API, and two ziman programs agreeing on a
mistake looks exactly like two ziman programs being right.

`shutdown(SHUT_WR)` sends a FIN and leaves the socket open. The peer therefore sees EOF when it
reads, but a *write* from the peer still succeeds, because a socket that is still open never
answers with an RST. That is precisely the state a parked keep-alive connection is in once the
server has finished with it -- and it is the state in which the client used to write a whole POST
before discovering the connection was gone.

Prints its port on the first line of stdout, then serves until killed.
"""
import socket
import threading

srv = socket.socket()
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(("127.0.0.1", 0))
srv.listen(16)
print(srv.getsockname()[1], flush=True)

# Every answered connection is kept, so no socket is ever closed and no RST is ever generated.
held = []


def serve(conn):
    conn.settimeout(5)
    try:
        data = b""
        while b"\r\n\r\n" not in data:
            chunk = conn.recv(4096)
            if not chunk:
                return
            data += chunk
        head, _, rest = data.partition(b"\r\n\r\n")
        want = 0
        for line in head.split(b"\r\n"):
            if line.lower().startswith(b"content-length:"):
                want = int(line.split(b":", 1)[1].strip())
        while len(rest) < want:
            chunk = conn.recv(4096)
            if not chunk:
                break
            rest += chunk
        body = rest[:want]
        conn.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % len(body) + body)
        conn.shutdown(socket.SHUT_WR)
        held.append(conn)
    except OSError:
        pass


while True:
    client, _ = srv.accept()
    threading.Thread(target=serve, args=(client,), daemon=True).start()
