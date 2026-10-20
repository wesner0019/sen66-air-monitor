"""Print the board's serial log with a wall-clock time on every line.

Opens the port without toggling DTR/RTS (which would reset the ESP32-S3)
and reopens it after a reset, so a log started before a flash or restart
keeps going. Needs pyserial (PlatformIO's Python has it).

  python serial_log.py COM8 SECONDS > board.log
"""
import sys
import time

import serial

port, secs = sys.argv[1], float(sys.argv[2])
end = time.time() + secs
buf = b""
while time.time() < end:
    try:
        s = serial.Serial()
        s.port, s.baudrate, s.timeout = port, 115200, 0.5
        s.dtr = False
        s.rts = False
        s.open()
    except serial.SerialException:
        time.sleep(0.3)
        continue
    try:
        while time.time() < end:
            buf += s.read(4096)
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                print(time.strftime("%H:%M:%S"), line.decode("utf-8", "replace").rstrip(), flush=True)
    except serial.SerialException:
        pass
    finally:
        try:
            s.close()
        except Exception:
            pass
