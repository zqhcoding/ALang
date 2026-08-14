# Delayed-response HTTP fixture for SPEC validation tests (§12.3.3).
# Serves 127.0.0.1:<port>; any path /delay/<seconds> responds after that many
# seconds with body "ok-sleep-<seconds>". Paths without a delay respond
# immediately.
import socket, time, threading, sys

PORT = 19199
if len(sys.argv) > 1:
    PORT = int(sys.argv[1])


def handle(c):
    try:
        data = b""
        while b"\r\n\r\n" not in data:
            chunk = c.recv(65536)
            if not chunk:
                c.close()
                return
            data += chunk
        delay = 0.0
        line0 = data.split(b"\r\n", 1)[0].decode("latin1", "replace")
        parts = line0.split(" ")
        if len(parts) >= 2 and "/delay/" in parts[1]:
            try:
                delay = float(parts[1].split("/delay/", 1)[1].split("/", 1)[0])
            except ValueError:
                delay = 0.0
        if delay > 0.0:
            time.sleep(delay)
        body = b"ok-sleep-" + str(delay).encode()
        c.sendall(
            b"HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: "
            + str(len(body)).encode()
            + b"\r\n\r\n"
            + body
        )
    except Exception:
        pass
    finally:
        try:
            c.close()
        except Exception:
            pass


s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("127.0.0.1", PORT))
s.listen(10)
print("listening on %d" % PORT, flush=True)
while True:
    c, addr = s.accept()
    threading.Thread(target=handle, args=(c,), daemon=True).start()