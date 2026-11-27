r"""Read the device log from a serial port without toggling DTR/RTS.

    python tools\flash\readlog.py COM7 25 [out.log] [filter words...]

Use this instead of .NET System.IO.Ports: opening the port there resets
the chip and the stream stalls after about 5 KB. pyserial does not reset
it; the reader reopens the port when it vanishes (chip reset or standby).
To catch the boot log, run it right after tools\flash\flash.ps1 (which
resets the chip). --reset (RTS pulse) did not reset the chip in testing.
"""
import sys
import time

import serial

port, secs = sys.argv[1], float(sys.argv[2])
out = sys.argv[3] if len(sys.argv) > 3 else None
def connect():
    s = serial.Serial()
    s.port = port
    s.baudrate = 115200
    s.timeout = 0.2
    s.dtr = False
    s.rts = False
    s.open()
    return s


data = bytearray()
s = None
if "--reset" in sys.argv:
    # esptool's hard reset for USB Serial/JTAG: pulse RTS with DTR low.
    sys.argv.remove("--reset")
    s = connect()
    s.rts = True
    time.sleep(0.1)
    s.rts = False
end = time.time() + secs
# The log file is written as the lines arrive (tail it while the device runs);
# secs 0 keeps reading until stopped.
live = open(out, "a", encoding="utf-8") if out else None
while secs == 0 or time.time() < end:
    try:
        if s is None:
            s = connect()
        chunk = s.read(4096)
        data += chunk
        if live and chunk:
            live.write(chunk.decode("utf-8", "replace"))
            live.flush()
    except (serial.SerialException, OSError):
        # The port vanishes while the chip resets or sleeps: reopen it.
        try:
            s.close()
        except Exception:
            pass
        s = None
        time.sleep(0.3)
if s is not None:
    s.close()
text = data.decode("utf-8", "replace")
if live:
    live.close()
print(f"len={len(data)}")
for line in text.splitlines():
    if any(k in line for k in sys.argv[4:] or ["rst:", "MetalioBsp: ready", "Reader: page", "inkdesk: battery", "PanelVcom"]):
        print(line)
