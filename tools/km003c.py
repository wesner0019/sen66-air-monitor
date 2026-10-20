"""Read VBUS/IBUS from a ChargerLAB POWER-Z KM003C over its HID interface.

Windows only, standard library only (ctypes + hid.dll). Protocol from the
Linux kernel's drivers/hwmon/powerz.c: send GetData/ADC (0C 00 02 00), the
reply's payload has VBUS (int32, uV) at offset 8, IBUS (int32, uA, signed)
at 12, and their averages at 16 / 20.

  python km003c.py probe            one reading, raw bytes too
  python km003c.py log OUT.csv SECS [INTERVAL_S]
"""
import ctypes
import ctypes.wintypes as wt
import csv
import queue
import struct
import sys
import threading
import time
import winreg

VID, PID, IFACE = 0x5FC9, 0x0063, 3
HID_GUID = "{4d1e55b2-f16f-11cf-88cb-001111000030}"

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
hid = ctypes.WinDLL("hid")
k32.CreateFileW.restype = wt.HANDLE
k32.CreateFileW.argtypes = [wt.LPCWSTR, wt.DWORD, wt.DWORD, ctypes.c_void_p, wt.DWORD, wt.DWORD, wt.HANDLE]
INVALID = wt.HANDLE(-1).value


class HIDP_CAPS(ctypes.Structure):
    _fields_ = [("Usage", ctypes.c_ushort), ("UsagePage", ctypes.c_ushort),
                ("InputReportByteLength", ctypes.c_ushort),
                ("OutputReportByteLength", ctypes.c_ushort),
                ("FeatureReportByteLength", ctypes.c_ushort),
                ("Reserved", ctypes.c_ushort * 17),
                ("rest", ctypes.c_ushort * 10)]


def device_path():
    # HID children of the KM003C's interface 3, from the registry's device
    # enumeration; the interface path is the instance ID with '\' -> '#'.
    base = rf"SYSTEM\CurrentControlSet\Enum\HID\VID_{VID:04X}&PID_{PID:04X}&MI_{IFACE:02d}"
    with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, base) as key:
        inst = winreg.EnumKey(key, 0)
    return rf"\\?\HID#VID_{VID:04X}&PID_{PID:04X}&MI_{IFACE:02d}#{inst}#{HID_GUID}"


class Meter:
    def __init__(self):
        path = device_path()
        # Two handles: I/O on one synchronous handle is serialized, so a
        # pending read in the reader thread would block every write.
        self.hr = self._open(path)
        self.hw = self._open(path)
        pp = ctypes.c_void_p()
        hid.HidD_GetPreparsedData(self.hr, ctypes.byref(pp))
        caps = HIDP_CAPS()
        hid.HidP_GetCaps(pp, ctypes.byref(caps))
        hid.HidD_FreePreparsedData(pp)
        self.in_len, self.out_len = caps.InputReportByteLength, caps.OutputReportByteLength
        self.reports = queue.Queue()
        threading.Thread(target=self._reader, daemon=True).start()

    @staticmethod
    def _open(path):
        h = k32.CreateFileW(path, 0xC0000000, 3, None, 3, 0, None)  # R/W, share R/W, OPEN_EXISTING
        if h == INVALID:
            raise OSError(ctypes.get_last_error(), f"cannot open {path}")
        return h

    def _reader(self):
        buf = ctypes.create_string_buffer(self.in_len)
        n = wt.DWORD()
        while k32.ReadFile(self.hr, buf, self.in_len, ctypes.byref(n), None):
            self.reports.put(buf.raw[:n.value])

    def adc(self, timeout=1.0):
        while not self.reports.empty():  # drop stale replies
            self.reports.get_nowait()
        out = bytes([0]) + bytes([0x0C, 0x00, 0x02, 0x00])  # report ID 0 + GetData ADC
        out = out.ljust(self.out_len, b"\0")
        n = wt.DWORD()
        if not k32.WriteFile(self.hw, out, len(out), ctypes.byref(n), None):
            raise OSError(ctypes.get_last_error(), "write failed")
        raw = self.reports.get(timeout=timeout)
        p = raw[1:]  # strip report ID
        v, i, va, ia = struct.unpack_from("<iiii", p, 8)
        return raw, v / 1e6, i / 1e6, va / 1e6, ia / 1e6


def main():
    m = Meter()
    if sys.argv[1] == "probe":
        print(f"report lengths in/out: {m.in_len}/{m.out_len}", flush=True)
        raw, v, i, va, ia = m.adc()
        print("raw:", raw[:52].hex(" "))
        print(f"VBUS {v:.4f} V  IBUS {i * 1000:.1f} mA  avg {va:.4f} V {ia * 1000:.1f} mA  P {v * i:.3f} W")
        return
    out, secs = sys.argv[2], float(sys.argv[3])
    interval = float(sys.argv[4]) if len(sys.argv) > 4 else 0.2
    end = time.time() + secs
    with open(out, "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["time", "vbus_v", "ibus_ma", "vbus_avg_v", "ibus_avg_ma", "power_w"])
        while time.time() < end:
            t = time.time()
            try:
                _, v, i, va, ia = m.adc()
            except queue.Empty:
                print(time.strftime("%H:%M:%S"), "no reply", flush=True)
                continue
            w.writerow([time.strftime("%H:%M:%S", time.localtime(t)) + f".{int(t * 10) % 10}",
                        f"{v:.4f}", f"{abs(i) * 1000:.2f}", f"{va:.4f}", f"{abs(ia) * 1000:.2f}",
                        f"{v * abs(i):.4f}"])
            f.flush()
            time.sleep(max(0.0, interval - (time.time() - t)))


if __name__ == "__main__":
    main()
