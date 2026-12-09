"""Capture the DeskBot serial log for N seconds after a reset: python scripts/serial_log.py PORT SECONDS"""
import sys, time, serial
port, secs = sys.argv[1], float(sys.argv[2])
s = serial.Serial(port, 115200, timeout=0.2)
s.dtr = False; s.rts = True; time.sleep(0.1); s.rts = False  # reset into app
end = time.time() + secs
while time.time() < end:
    line = s.readline()
    if line:
        sys.stdout.write(line.decode(errors="replace"))
