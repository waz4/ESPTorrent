# listen.py PORT SECONDS [line]: prints what the board says on the serial port for SECONDS, after sending line if given.
# Board commands: h heap, f frame benchmark, k sign-in link, B power chip, 0-9/a/b/c/p screens.
import serial, sys, time
s = serial.Serial(sys.argv[1], 115200, timeout=0.2)
end = time.time() + float(sys.argv[2])
if len(sys.argv) > 3:
    time.sleep(0.3); s.write((sys.argv[3] + "\n").encode())
buf = b""
while time.time() < end:
    buf += s.read(4096)
sys.stdout.write(buf.decode("utf-8", "replace"))
