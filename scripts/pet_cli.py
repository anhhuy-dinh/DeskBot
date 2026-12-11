"""DeskBot developer CLI over USB serial (talks to main/pet/pet_debug.cc).

  python scripts/pet_cli.py snap out.jpg        save a screenshot
  python scripts/pet_cli.py status              print status JSON
  python scripts/pet_cli.py cmd "expr happy"    send any console command
  python scripts/pet_cli.py log 10              print the log for N seconds
"""
import base64, os, sys, time
import serial

PORT = os.environ.get("DESKBOT_PORT", "/dev/cu.usbmodem21101")


def open_port():
    s = serial.Serial()
    s.port = PORT
    s.baudrate = 115200
    s.timeout = 0.2
    s.dtr = True  # DTR on + RTS off: opening the USB-JTAG port does not reset the board
    s.rts = False
    s.open()
    return s


def read_until(s, marker, timeout):
    end = time.time() + timeout
    while time.time() < end:
        line = s.readline().decode(errors="replace").strip()
        if line.startswith(marker):
            return line
    return None


def snap(path):
    s = open_port()
    s.reset_input_buffer()
    s.write(b"snap\n")
    if not read_until(s, "SNAP-BEGIN", 10):
        sys.exit("no snapshot received")
    chunks = []
    end = time.time() + 20
    while time.time() < end:
        line = s.readline().decode(errors="replace").strip()
        if line.startswith("SNAP-END"):
            break
        if line and not line.startswith(("I (", "W (", "E (", "D (")):
            chunks.append(line)
    data = base64.b64decode("".join(chunks))
    with open(path, "wb") as f:
        f.write(data)
    print(f"saved {path} ({len(data)} bytes)")


def status():
    s = open_port()
    s.reset_input_buffer()
    s.write(b"status\n")
    line = read_until(s, "STATUS", 5)
    print(line[7:] if line else "no status")


def cmd(text):
    s = open_port()
    s.write(text.encode() + b"\n")
    # Read until the reply stops (quiet for 0.5 s), at most 5 s.
    out, last, end = b"", time.time(), time.time() + 5
    while time.time() < end and time.time() - last < 0.5:
        chunk = s.read(s.in_waiting or 1)
        if chunk:
            out, last = out + chunk, time.time()
    print(out.decode(errors="replace"), end="")


def log(seconds):
    s = open_port()
    end = time.time() + float(seconds)
    while time.time() < end:
        line = s.readline()
        if line:
            sys.stdout.write(line.decode(errors="replace"))


if __name__ == "__main__":
    op = sys.argv[1]
    if op == "snap":
        snap(sys.argv[2])
    elif op == "status":
        status()
    elif op == "cmd":
        cmd(" ".join(sys.argv[2:]))
    elif op == "log":
        log(sys.argv[2])
