"""Drives a spike run over USB and saves the board's screen as PNGs.

  python -I tools/screenshot.py PORT OUT_DIR "magnet:?..." 30 60 90

Opens PORT, types the magnet once the board asks for one, then at each of the
given second marks (counted from the magnet) types "s" and saves the frame (368x448 RGB565, bytes
swapped, as display::capture_usb() sends it) as OUT_DIR/screen_<t>s.png.
Everything else the board prints goes to OUT_DIR/serial.log.
"""
import os, struct, sys, time, zlib

import serial


def png(path, w, h, raw):
    rows = bytearray()
    for y in range(h):
        rows.append(0)
        for x in range(w):
            i = (y * w + x) * 2
            v = (raw[i] << 8) | raw[i + 1]  # swapped RGB565: high byte first
            r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
            rows += bytes(((r * 255) // 31, (g * 255) // 63, (b * 255) // 31))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(bytes(rows), 6)) + chunk(b"IEND", b""))


def main():
    port, out, magnet, marks = sys.argv[1], sys.argv[2], sys.argv[3], [int(m) for m in sys.argv[4:]]
    os.makedirs(out, exist_ok=True)
    log = open(os.path.join(out, "serial.log"), "wb")
    s = serial.Serial(port, 115200, timeout=0.2)
    t0 = time.time()
    buf = b""
    sent_magnet = False

    def pump(until):
        nonlocal buf
        while time.time() < until:
            b = s.read(4096)
            if b:
                buf += b
                log.write(b)
                log.flush()

    # Wait for the board to ask for a magnet (after a reset), or 8 s if it already had.
    end = t0 + 60
    while time.time() < end and b"type a magnet" not in buf and (b"[aria2] t=" not in buf or time.time() < t0 + 8):
        pump(time.time() + 0.3)
    for extra in os.environ.get("BEFORE", "").split(";"):  # lines to type before the magnet
        if extra:
            s.write((extra + "\n").encode())
            pump(time.time() + 1)
    s.write((magnet + "\n").encode())
    t0 = time.time()
    sent_magnet = True
    for m in marks:
        pump(t0 + m)
        buf = b""
        s.write(b"s\n")
        end = time.time() + 15
        while time.time() < end:
            b = s.read(65536)
            if b:
                buf += b
            k = buf.find(b"FRAME ")
            if k >= 0:
                nl = buf.find(b"\n", k)
                if nl > 0:
                    w, h = map(int, buf[k + 6:nl].split())
                    need = w * h * 2
                    if len(buf) - (nl + 1) >= need:
                        log.write(buf[:k])
                        png(os.path.join(out, "screen_%03ds.png" % m), w, h, buf[nl + 1:nl + 1 + need])
                        print("saved screen_%03ds.png" % m, flush=True)
                        rest = buf[nl + 1 + need:]
                        log.write(rest)
                        buf = b""
                        break
        else:
            log.write(buf)
            print("no frame at %ds" % m, flush=True)
    s.close()


if __name__ == "__main__":
    main()
