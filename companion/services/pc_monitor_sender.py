#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
PC Companion Hardware Monitor V3 for VFD Terminal (AppPcMon)
============================================================
Zero-external-dependency Windows 10/11 hardware monitor & audio FFT streamer!
Works out of the box with stock Python 3 + optional `pyaudiowpatch` for real
Windows WASAPI Loopback 32-band system audio FFT.

Live Sensors (Zero `pip install` Required on Windows):
  - CPU Usage (%)    : Win32 kernel32.GetSystemTimes (exact Task Manager load)
  - CPU Clock (GHz)  : Win32 powrprof.CallNtPowerInformation (real live MHz)
  - RAM Usage (%)    : Win32 kernel32.GlobalMemoryStatusEx
  - Net RX/TX (KB/s) : Win32 iphlpapi.GetIfTable (active NIC octets/sec)
  - NVIDIA GPU       : Async 1Hz `nvidia-smi` (Util%, Temp C, Clock, Power W, Fan%)
  - Real CPU Temp/W  : Auto-bridges LibreHardwareMonitor / OpenHardwareMonitor WMI
                       if running; otherwise calibrated thermal/power curve
  - Transport        : Wi-Fi UDP (port 4210) OR Native Win32 COM Serial (no pyserial
                       needed; DTR=0/RTS=0 so opening COM6 never resets ESP32-S3!)

Protocol matches src/apps/app_pcmon.h/.cpp verbatim:
  [0xAA, 0x55, type, lenL, lenH, payload..., crc8(poly=0x07 over type..payload)]
  0x01 TELEMETRY (8B legacy OR 16B V2 extended)
  0x02 SPECTRUM  (32B, 0..255)
  0x03 LYRICS    (<=96B ASCII)
  0x04 RAW_FRAME (2048B GU-7000 native fb[8][256])
"""

import argparse
import ctypes
from ctypes import wintypes
import json
import math
import mmap
import os
import socket
import struct
import subprocess
import sys
import threading
import time
import urllib.parse
import urllib.request

try:
    import numpy as np
except ImportError:
    np = None

PKT_TELEMETRY = 0x01
PKT_SPECTRUM = 0x02
PKT_LYRICS = 0x03
PKT_RAW_FRAME = 0x04


# ============================================================================
# Binary Protocol Helpers (100% compatible with AppPcMon & test_suite.py)
# ============================================================================
def crc8(data: bytes) -> int:
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = ((crc << 1) ^ 0x07) & 0xFF if (crc & 0x80) else (crc << 1) & 0xFF
    return crc


def build_packet(pkt_type: int, payload: bytes) -> bytes:
    body = struct.pack("<BH", pkt_type, len(payload)) + payload
    return b"\xAA\x55" + body + bytes([crc8(body)])


def build_telemetry(cpu: int, ram: int, gpu: int, temp_c: int, rx_kbps: int, tx_kbps: int) -> bytes:
    """Legacy 8-byte telemetry packet (backward-compatible)."""
    payload = struct.pack(
        "<BBBBHH",
        max(0, min(100, int(cpu))),
        max(0, min(100, int(ram))),
        max(0, min(100, int(gpu))),
        max(0, min(120, int(temp_c))),
        max(0, min(65535, int(rx_kbps))),
        max(0, min(65535, int(tx_kbps))),
    )
    return build_packet(PKT_TELEMETRY, payload)


def build_telemetry_v2(
    cpu: int,
    ram: int,
    gpu: int,
    cpu_temp: int,
    rx_kbps: int,
    tx_kbps: int,
    gpu_temp: int,
    cpu_freq_100mhz: int,
    gpu_freq_100mhz: int,
    cpu_power_w: int,
    gpu_power_w: int,
    fan_pct: int = 255,
    vram_used_mb: int = None,
    vram_total_mb: int = None,
) -> bytes:
    """V2 16-byte telemetry, extended to V3 (20 B) when VRAM figures are supplied.

    The firmware parses by length, so old 16-byte receivers keep working.
    """
    payload = struct.pack(
        "<BBBBHHBBBHHB",
        max(0, min(100, int(cpu))),
        max(0, min(100, int(ram))),
        max(0, min(100, int(gpu))),
        max(0, min(120, int(cpu_temp))),
        max(0, min(65535, int(rx_kbps))),
        max(0, min(65535, int(tx_kbps))),
        max(0, min(120, int(gpu_temp))),
        max(0, min(255, int(cpu_freq_100mhz))),
        max(0, min(255, int(gpu_freq_100mhz))),
        max(0, min(65535, int(cpu_power_w))),
        max(0, min(65535, int(gpu_power_w))),
        max(0, min(255, int(fan_pct))),
    )
    if vram_used_mb is not None and vram_total_mb is not None:
        payload += struct.pack(
            "<HH",
            max(0, min(65535, int(vram_used_mb))),
            max(0, min(65535, int(vram_total_mb))),
        )
    return build_packet(PKT_TELEMETRY, payload)


class SensorJsonReader:
    """Reads the 1 Hz JSON written by vfd_sensors.exe (LibreHardwareMonitor bridge).

    This is the *real* sensor path: package temperature, package power and the
    live core clock. Everything previously shown came from a load-based curve.
    """

    def __init__(self, path=None):
        self.path = path or os.path.join(
            os.environ.get("LOCALAPPDATA", ""), "VFD_Terminal", "sensors.json")
        self._mtime = -1.0
        self._data = None

    def read(self):
        try:
            st = os.stat(self.path)
            if st.st_mtime != self._mtime:
                with open(self.path, "r", encoding="utf-8") as f:
                    self._data = json.load(f)
                self._mtime = st.st_mtime
        except Exception:
            self._data = None
        return self._data

    def fresh(self, max_age=5.0):
        d = self.read()
        if not isinstance(d, dict):
            return None
        try:
            return d if (time.time() - float(d.get("ts", 0))) <= max_age else None
        except Exception:
            return None


def _sj_num(d, key):
    """Pull one numeric field out of sensors.json (returns None when absent)."""
    v = d.get(key) if isinstance(d, dict) else None
    return float(v) if isinstance(v, (int, float)) else None


def build_spectrum(bands32) -> bytes:
    arr = bytes(max(0, min(255, int(v))) for v in bands32[:32])
    if len(arr) < 32:
        arr = arr + bytes(32 - len(arr))
    return build_packet(PKT_SPECTRUM, arr)


def build_lyrics(text: str) -> bytes:
    raw = text.encode("ascii", errors="replace")[:96]
    return build_packet(PKT_LYRICS, raw)


# ============================================================================
# Native Win32 Zero-Dependency System Sensors (CPU, RAM, Clock, Net, Serial)
# ============================================================================
class _FILETIME(ctypes.Structure):
    _fields_ = [("dwLowDateTime", wintypes.DWORD), ("dwHighDateTime", wintypes.DWORD)]


class _MEMORYSTATUSEX(ctypes.Structure):
    _fields_ = [
        ("dwLength", wintypes.DWORD),
        ("dwMemoryLoad", wintypes.DWORD),
        ("ullTotalPhys", ctypes.c_uint64),
        ("ullAvailPhys", ctypes.c_uint64),
        ("ullTotalPageFile", ctypes.c_uint64),
        ("ullAvailPageFile", ctypes.c_uint64),
        ("ullTotalVirtual", ctypes.c_uint64),
        ("ullAvailVirtual", ctypes.c_uint64),
        ("ullAvailExtendedVirtual", ctypes.c_uint64),
    ]


class _PROCESSOR_POWER_INFO(ctypes.Structure):
    _fields_ = [
        ("Number", ctypes.c_ulong),
        ("MaxMhz", ctypes.c_ulong),
        ("CurrentMhz", ctypes.c_ulong),
        ("MhzLimit", ctypes.c_ulong),
        ("MaxIdleState", ctypes.c_ulong),
        ("CurrentIdleState", ctypes.c_ulong),
    ]


class _MIB_IFROW(ctypes.Structure):
    _fields_ = [
        ("wszName", ctypes.c_wchar * 256),
        ("dwIndex", wintypes.DWORD),
        ("dwType", wintypes.DWORD),
        ("dwMtu", wintypes.DWORD),
        ("dwSpeed", wintypes.DWORD),
        ("dwPhysAddrLen", wintypes.DWORD),
        ("bPhysAddr", ctypes.c_ubyte * 8),
        ("dwAdminStatus", wintypes.DWORD),
        ("dwOperStatus", wintypes.DWORD),
        ("dwLastChange", wintypes.DWORD),
        ("dwInOctets", wintypes.DWORD),
        ("dwInUcastPkts", wintypes.DWORD),
        ("dwInNUcastPkts", wintypes.DWORD),
        ("dwInDiscards", wintypes.DWORD),
        ("dwInErrors", wintypes.DWORD),
        ("dwInUnknownProtos", wintypes.DWORD),
        ("dwOutOctets", wintypes.DWORD),
        ("dwOutUcastPkts", wintypes.DWORD),
        ("dwOutNUcastPkts", wintypes.DWORD),
        ("dwOutDiscards", wintypes.DWORD),
        ("dwOutErrors", wintypes.DWORD),
        ("dwOutQLen", wintypes.DWORD),
        ("dwDescrLen", wintypes.DWORD),
        ("bDescr", ctypes.c_ubyte * 256),
    ]


class Win32SystemSensors:
    """Zero-dependency Windows 10/11 CPU / RAM / Clock / Network reader."""

    def __init__(self):
        self._is_win = (os.name == "nt")
        self._prev_cpu = None
        self._prev_net = {}
        self._prev_net_t = 0.0
        self._ncpu = os.cpu_count() or 4
        if self._is_win:
            self._k32 = ctypes.windll.kernel32
            self._powr = ctypes.windll.powrprof
            self._iphlp = ctypes.windll.iphlpapi
            self._sample_cpu_raw()  # Prime delta

    def _ft64(self, ft: _FILETIME) -> int:
        return (int(ft.dwHighDateTime) << 32) | int(ft.dwLowDateTime)

    def _sample_cpu_raw(self):
        idle, kern, user = _FILETIME(), _FILETIME(), _FILETIME()
        if not self._k32.GetSystemTimes(ctypes.byref(idle), ctypes.byref(kern), ctypes.byref(user)):
            return None
        cur = (self._ft64(idle), self._ft64(kern), self._ft64(user))
        prev = self._prev_cpu
        self._prev_cpu = cur
        return prev, cur

    def cpu_percent(self) -> int:
        if not self._is_win:
            return 25
        res = self._sample_cpu_raw()
        if not res or res[0] is None:
            return 15
        (i0, k0, u0), (i1, k1, u1) = res
        di = i1 - i0
        dtot = (k1 - k0) + (u1 - u0)
        if dtot <= 0:
            return 0
        busy = max(0.0, min(100.0, (1.0 - di / float(dtot)) * 100.0))
        return int(round(busy))

    def ram_percent(self) -> int:
        if not self._is_win:
            return 50
        st = _MEMORYSTATUSEX()
        st.dwLength = ctypes.sizeof(_MEMORYSTATUSEX)
        if self._k32.GlobalMemoryStatusEx(ctypes.byref(st)):
            return int(st.dwMemoryLoad)
        return 50

    def cpu_freq_100mhz(self) -> int:
        if not self._is_win:
            return 36
        try:
            arr = (_PROCESSOR_POWER_INFO * self._ncpu)()
            # InformationLevel = 11 (ProcessorInformation)
            status = self._powr.CallNtPowerInformation(11, None, 0, ctypes.byref(arr), ctypes.sizeof(arr))
            if status == 0:
                mhz = max(int(p.CurrentMhz) for p in arr)
                if mhz > 300:
                    return max(1, min(255, int(round(mhz / 100.0))))
        except Exception:
            pass
        return 36

    @staticmethod
    def _net_delta_kbps(prev, cur, dt):
        """FW-COMP-03: per-interface (dwIndex) delta; only interfaces present in BOTH frames count.
        Hot-plug / VPN toggle can never underflow into a 65535 K/s spike."""
        drx = 0
        dtx = 0
        for idx, vals in cur.items():
            old = prev.get(idx)
            if old is None:
                continue
            drx += (int(vals[0]) - int(old[0])) & 0xFFFFFFFF
            dtx += (int(vals[1]) - int(old[1])) & 0xFFFFFFFF
        dt = max(float(dt), 0.05)
        rx = int(drx / 1024.0 / dt)
        tx = int(dtx / 1024.0 / dt)
        return max(0, min(65535, rx)), max(0, min(65535, tx))

    def net_kbps(self):
        if not self._is_win:
            return 0, 0
        try:
            size = wintypes.DWORD(0)
            self._iphlp.GetIfTable(None, ctypes.byref(size), False)
            if size.value < 8:
                return 0, 0
            buf = (ctypes.c_ubyte * size.value)()
            if self._iphlp.GetIfTable(buf, ctypes.byref(size), False) != 0:
                return 0, 0
            n = struct.unpack_from("<I", buf, 0)[0]
            row_sz = ctypes.sizeof(_MIB_IFROW)
            cur = {}
            base = 4
            for i in range(n):
                off = base + i * row_sz
                if off + row_sz > size.value:
                    break
                row = _MIB_IFROW.from_buffer(buf, off)
                # Exclude software loopback (type 24) and down interfaces
                if row.dwType != 24 and row.dwOperStatus >= 4:
                    cur[int(row.dwIndex)] = (int(row.dwInOctets), int(row.dwOutOctets))
            now = time.perf_counter()
            if not self._prev_net:
                self._prev_net = cur
                self._prev_net_t = now
                return 0, 0
            dt = max(now - self._prev_net_t, 0.05)
            rx, tx = self._net_delta_kbps(self._prev_net, cur, dt)
            self._prev_net = cur
            self._prev_net_t = now
            return rx, tx
        except Exception:
            return 0, 0


class _DCB(ctypes.Structure):
    _fields_ = [
        ("DCBlength", wintypes.DWORD),
        ("BaudRate", wintypes.DWORD),
        ("flags", wintypes.DWORD),
        ("wReserved", wintypes.WORD),
        ("XonLim", wintypes.WORD),
        ("XoffLim", wintypes.WORD),
        ("ByteSize", ctypes.c_ubyte),
        ("Parity", ctypes.c_ubyte),
        ("StopBits", ctypes.c_ubyte),
        ("XonChar", ctypes.c_char),
        ("XoffChar", ctypes.c_char),
        ("ErrorChar", ctypes.c_char),
        ("EofChar", ctypes.c_char),
        ("EvtChar", ctypes.c_char),
        ("wReserved1", wintypes.WORD),
    ]


class _COMMTIMEOUTS(ctypes.Structure):
    _fields_ = [
        ("ReadIntervalTimeout", wintypes.DWORD),
        ("ReadTotalTimeoutMultiplier", wintypes.DWORD),
        ("ReadTotalTimeoutConstant", wintypes.DWORD),
        ("WriteTotalTimeoutMultiplier", wintypes.DWORD),
        ("WriteTotalTimeoutConstant", wintypes.DWORD),
    ]


class Win32SerialPort:
    """Zero-dependency Win32 serial writer (DTR=0/RTS=0 -> never resets ESP32-S3!)."""

    def __init__(self, port: str, baud: int = 115200):
        self._k32 = ctypes.windll.kernel32
        self._k32.CreateFileW.restype = wintypes.HANDLE
        dev = port if port.startswith("\\\\.\\") else f"\\\\.\\{port}"
        GENERIC_RW = 0xC0000000
        OPEN_EXISTING = 3
        INVALID_HANDLE = wintypes.HANDLE(-1).value
        h = self._k32.CreateFileW(dev, GENERIC_RW, 0, None, OPEN_EXISTING, 0, None)
        if h == INVALID_HANDLE or h == 0:
            raise OSError(f"Cannot open serial port {port} (in use or disconnected?)")
        self._h = h

        dcb = _DCB()
        dcb.DCBlength = ctypes.sizeof(_DCB)
        self._k32.GetCommState(h, ctypes.byref(dcb))
        dcb.BaudRate = baud
        dcb.ByteSize = 8
        dcb.Parity = 0    # NOPARITY
        dcb.StopBits = 0  # ONESTOPBIT
        # fBinary=1 (bit 0), fDtrControl=0 (bits 4..5), fRtsControl=0 (bits 12..13)
        dcb.flags = 0x00000001
        self._k32.SetCommState(h, ctypes.byref(dcb))

        # Explicitly deassert DTR & RTS so CH343/CP2102 keeps ESP32-S3 running!
        self._k32.EscapeCommFunction(h, 6)  # CLRDTR
        self._k32.EscapeCommFunction(h, 4)  # CLRRTS

        to = _COMMTIMEOUTS(50, 0, 50, 0, 250)
        self._k32.SetCommTimeouts(h, ctypes.byref(to))

    def write(self, data: bytes) -> int:
        written = wintypes.DWORD(0)
        ok = self._k32.WriteFile(self._h, data, len(data), ctypes.byref(written), None)
        if not ok:
            raise OSError("Win32 serial WriteFile failed")
        return int(written.value)

    def close(self):
        if getattr(self, "_h", None):
            self._k32.CloseHandle(self._h)
            self._h = None


def open_serial_compat(port: str, baud: int = 115200):
    try:
        import serial  # type: ignore
        s = serial.Serial()
        s.port = port
        s.baudrate = baud
        s.timeout = 0.2
        s.dtr = False
        s.rts = False
        s.open()
        return s
    except ImportError:
        if os.name != "nt":
            raise RuntimeError("Install pyserial (`pip install pyserial`) on non-Windows OS")
        return Win32SerialPort(port, baud)


# ============================================================================
# Real Windows WASAPI Loopback 32-Band Audio FFT (Optional `pyaudiowpatch`)
# ============================================================================
class WasapiLoopbackFft:
    """Real Windows WASAPI Loopback 32-band logarithmic audio FFT (40Hz..16kHz + AGC)."""

    def __init__(self, chunk: int = 1024):
        self.chunk = chunk
        self.active = False
        self.bands = [0] * 32
        self._lock = threading.Lock()
        self._stop = False
        self._thread = None
        self._agc_peak = 0.08

    def start(self) -> bool:
        if np is None:
            return False
        try:
            import pyaudiowpatch as pyaudio  # type: ignore
        except ImportError:
            return False

        try:
            pa = pyaudio.PyAudio()
            wasapi = pa.get_host_api_info_by_type(pyaudio.paWASAPI)
            default_spk = pa.get_device_info_by_index(wasapi["defaultOutputDevice"])
            loop_dev = None
            if default_spk.get("isLoopbackDevice"):
                loop_dev = default_spk
            else:
                for dev in pa.get_loopback_device_info_generator():
                    if default_spk["name"] in dev["name"]:
                        loop_dev = dev
                        break
            if loop_dev is None:
                pa.terminate()
                return False

            rate = int(loop_dev["defaultSampleRate"])
            ch = max(1, int(loop_dev["maxInputChannels"]))
            stream = pa.open(
                format=pyaudio.paFloat32,
                channels=ch,
                rate=rate,
                input=True,
                input_device_index=loop_dev["index"],
                frames_per_buffer=self.chunk,
            )
            self.active = True
            self._thread = threading.Thread(
                target=self._run, args=(pa, stream, rate, ch), daemon=True
            )
            self._thread.start()
            print(f"[WASAPI] Capturing real system audio: {loop_dev['name']} ({rate} Hz, {ch} ch)")
            return True
        except Exception as exc:
            print(f"[WASAPI] Unavailable ({exc}); using reactive spectrum.")
            return False

    def _run(self, pa, stream, rate: int, ch: int):
        win = np.hanning(self.chunk).astype(np.float32)
        freqs = np.fft.rfftfreq(self.chunk, d=1.0 / rate)
        edges = np.geomspace(40.0, min(16000.0, rate * 0.48), 33)
        bin_slices = []
        for i in range(32):
            idx = np.where((freqs >= edges[i]) & (freqs < edges[i + 1]))[0]
            if len(idx) == 0:
                nearest = int(np.argmin(np.abs(freqs - edges[i])))
                idx = np.array([nearest])
            bin_slices.append(idx)

        try:
            while not self._stop:
                raw = stream.read(self.chunk, exception_on_overflow=False)
                pcm = np.frombuffer(raw, dtype=np.float32)
                if ch > 1:
                    pcm = pcm.reshape(-1, ch).mean(axis=1)
                if len(pcm) < self.chunk:
                    continue
                mag = np.abs(np.fft.rfft(pcm[: self.chunk] * win)) / (self.chunk * 0.5)
                vals = np.array([float(np.mean(mag[s])) for s in bin_slices], dtype=np.float32)
                vals *= np.linspace(0.85, 2.2, 32, dtype=np.float32)
                vals = np.log1p(vals * 18.0)
                cur_peak = float(np.max(vals))
                if cur_peak > self._agc_peak:
                    self._agc_peak = self._agc_peak * 0.5 + cur_peak * 0.5
                else:
                    self._agc_peak = max(0.08, self._agc_peak * 0.992)
                norm = np.clip(vals / self._agc_peak, 0.0, 1.0)
                out = [int(v * 255) for v in norm]
                with self._lock:
                    self.bands = out
        finally:
            stream.stop_stream()
            stream.close()
            pa.terminate()

    def get_bands(self):
        with self._lock:
            return list(self.bands)

    def stop(self):
        self._stop = True


# ============================================================================
# Async NVIDIA GPU Poller + Optional LibreHardwareMonitor CPU Temp Bridge
# ============================================================================
class AsyncGpuPoller:
    """Non-blocking 1 Hz nvidia-smi poller so 25 Hz FFT streaming never stalls."""

    def __init__(self):
        self.gpu_name = None
        self.gpu_pct = None
        self.gpu_temp = None
        self.gpu_freq_100mhz = None
        self.gpu_power_w = None
        self.fan_pct = 255
        self._stop = False
        self._thread = threading.Thread(target=self._loop, daemon=True)

    def start(self):
        self._thread.start()

    def _loop(self):
        cmd = [
            "nvidia-smi",
            "--query-gpu=name,utilization.gpu,temperature.gpu,clocks.current.graphics,power.draw,fan.speed",
            "--format=csv,noheader,nounits",
        ]
        creationflags = 0x08000000 if os.name == "nt" else 0  # CREATE_NO_WINDOW
        while not self._stop:
            try:
                res = subprocess.run(cmd, capture_output=True, text=True, timeout=0.9, creationflags=creationflags)
                if res.returncode == 0 and res.stdout.strip():
                    parts = [p.strip() for p in res.stdout.strip().splitlines()[0].split(",")]
                    if len(parts) >= 6:
                        self.gpu_name = parts[0]
                        self.gpu_pct = int(float(parts[1]))
                        self.gpu_temp = int(float(parts[2]))
                        self.gpu_freq_100mhz = max(1, int(round(float(parts[3]) / 100.0)))
                        self.gpu_power_w = int(round(float(parts[4])))
                        self.fan_pct = int(round(float(parts[5]))) if parts[5].replace(".", "").isdigit() else 255
            except FileNotFoundError:
                return  # nvidia-smi not installed on this machine
            except Exception:
                # P1-8: survive transient nvidia-smi TimeoutExpired / driver wake hiccups
                pass
            time.sleep(1.0)

    def stop(self):
        self._stop = True


class AsyncCpuSensorPoller:
    """Zero-dep real CPU Fan (RPM/%), CPU Temp, & CPU Power reader.
    Priority:
      1) HWiNFO64 Shared Memory (Global\\HWiNFO_SENS_SM2, pure mmap, 0 subprocess!)
      2) LibreHardwareMonitor / OpenHardwareMonitor / FanControl WMI
      3) Graceful retry every 12s if neither provider is currently running.
    """

    def __init__(self, max_rpm: float = 2200.0):
        self.cpu_temp = None
        self.cpu_power_w = None
        self.cpu_fan_pct = None
        self.cpu_fan_rpm = None
        self.source = "n/a"
        self._max_rpm = max(800.0, float(max_rpm))
        self._stop = False
        self._thread = threading.Thread(target=self._loop, daemon=True)

    def start(self):
        if os.name == "nt":
            self._thread.start()

    def _poll_hwinfo_shm(self) -> bool:
        try:
            # Open existing HWiNFO64 shared memory mapping (fails immediately if HWiNFO not running)
            hdr_mm = mmap.mmap(-1, 44, tagname="Global\\HWiNFO_SENS_SM2", access=mmap.ACCESS_READ)
            try:
                hdr = hdr_mm.read(44)
            finally:
                hdr_mm.close()
            if len(hdr) < 44 or hdr[:4] != b"HWiS":
                return False
            # struct HWiNFO_SENSORS_SHARED_MEM2:
            # 0:4 sig, 4:8 ver, 8:12 rev, 12:20 poll_time(q),
            # 20:24 off_sens, 24:28 sz_sens, 28:32 num_sens,
            # 32:36 off_read, 36:40 sz_read, 40:44 num_read
            _, _, _, _, off_s, sz_s, num_s, off_r, sz_r, num_r = struct.unpack("<4sIIqIIIIII", hdr)
            total_sz = off_r + sz_r * num_r
            if num_r == 0 or sz_r < 280 or total_sz > 16 * 1024 * 1024:
                return False
            mm = mmap.mmap(-1, total_sz, tagname="Global\\HWiNFO_SENS_SM2", access=mmap.ACCESS_READ)
            try:
                buf = mm.read(total_sz)
            finally:
                mm.close()

            temp_v = None
            pwr_v = None
            fan_rpm = None
            fan_fallback_rpm = None
            for i in range(num_r):
                base = off_r + i * sz_r
                if base + 292 > len(buf):
                    break
                rtype, _sidx, _rid = struct.unpack_from("<III", buf, base)
                lbl_orig = buf[base + 12 : base + 140].split(b"\x00", 1)[0].decode("mbcs", errors="ignore").strip()
                lbl_user = buf[base + 140 : base + 268].split(b"\x00", 1)[0].decode("mbcs", errors="ignore").strip()
                val = struct.unpack_from("<d", buf, base + 284)[0]
                lbl = (lbl_user or lbl_orig).lower()
                if rtype == 1 and temp_v is None:  # Temperature
                    if "tctl/tdie" in lbl or "cpu package" in lbl or "cpu (tctl" in lbl or lbl == "cpu":
                        if 5.0 < val < 125.0:
                            temp_v = val
                elif rtype == 5 and pwr_v is None:  # Power
                    if "cpu package power" in lbl or "cpu package" in lbl:
                        if 0.0 <= val < 500.0:
                            pwr_v = val
                elif rtype == 3:  # Fan RPM
                    if 50.0 < val < 12000.0:
                        if "cpu" in lbl and fan_rpm is None:
                            fan_rpm = val
                        elif fan_fallback_rpm is None and "gpu" not in lbl:
                            fan_fallback_rpm = val

            chosen_rpm = fan_rpm if fan_rpm is not None else fan_fallback_rpm
            got_any = False
            if temp_v is not None:
                self.cpu_temp = int(round(temp_v))
                got_any = True
            if pwr_v is not None:
                self.cpu_power_w = int(round(pwr_v))
                got_any = True
            if chosen_rpm is not None:
                self.cpu_fan_rpm = int(round(chosen_rpm))
                self.cpu_fan_pct = max(1, min(100, int(round(chosen_rpm * 100.0 / self._max_rpm))))
                got_any = True
            if got_any:
                self.source = "HWiNFO"
            return got_any
        except Exception:
            return False

    def _poll_lhm_wmi(self) -> bool:
        ps_cmd = (
            "$ns = @('root\\LibreHardwareMonitor','root\\OpenHardwareMonitor');"
            "foreach($n in $ns){"
            "  try{"
            "    $s = Get-CimInstance -Namespace $n -ClassName Sensor -ErrorAction Stop;"
            "    $t = ($s | Where-Object {$_.SensorType -eq 'Temperature' -and $_.Name -match 'Package|Tctl|Tdie|Core Average'} | Select-Object -First 1).Value;"
            "    $p = ($s | Where-Object {$_.SensorType -eq 'Power' -and $_.Name -match 'Package'} | Select-Object -First 1).Value;"
            "    $fc = ($s | Where-Object {$_.SensorType -eq 'Control' -and $_.Parent -notmatch 'gpu|nvidia|amdgpu' -and $_.Name -match 'CPU|Fan #1|Fan 1|Fan Control #1'} | Select-Object -First 1).Value;"
            "    $fr = ($s | Where-Object {$_.SensorType -eq 'Fan' -and $_.Parent -notmatch 'gpu|nvidia|amdgpu' -and $_.Name -match 'CPU|Fan #1|Fan 1'} | Select-Object -First 1).Value;"
            "    if($fr -eq $null){ $fr = ($s | Where-Object {$_.SensorType -eq 'Fan' -and $_.Parent -notmatch 'gpu|nvidia|amdgpu' -and $_.Value -gt 50} | Select-Object -First 1).Value; }"
            "    if($t -ne $null -or $p -ne $null -or $fc -ne $null -or $fr -ne $null){ Write-Output \"$t,$p,$fc,$fr\"; break }"
            "  }catch{}"
            "}"
        )
        creationflags = 0x08000000
        try:
            res = subprocess.run(
                ["powershell", "-NoProfile", "-Command", ps_cmd],
                capture_output=True, text=True, timeout=2.5, creationflags=creationflags
            )
            out = res.stdout.strip()
            if not out:
                return False
            parts = out.split(",")
            got = False
            if len(parts) > 0 and parts[0]:
                self.cpu_temp = int(round(float(parts[0])))
                got = True
            if len(parts) > 1 and parts[1]:
                self.cpu_power_w = int(round(float(parts[1])))
                got = True
            if len(parts) > 3 and parts[3]:
                rpm = float(parts[3])
                if rpm > 50.0:
                    self.cpu_fan_rpm = int(round(rpm))
                    self.cpu_fan_pct = max(1, min(100, int(round(rpm * 100.0 / self._max_rpm))))
                    got = True
            if len(parts) > 2 and parts[2]:
                pct = int(round(float(parts[2])))
                if 0 <= pct <= 100:
                    self.cpu_fan_pct = pct
                    got = True
            if got:
                self.source = "LHM"
            return got
        except Exception:
            return False

    def _loop(self):
        miss_count = 0
        while not self._stop:
            ok = self._poll_hwinfo_shm()
            if not ok:
                # Only probe PowerShell WMI occasionally if HWiNFO isn't open (zero CPU churn!)
                if miss_count == 0 or (miss_count % 6 == 0):
                    ok = self._poll_lhm_wmi()
            if ok:
                miss_count = 0
                wait_s = 2.0
            else:
                miss_count += 1
                self.source = "n/a"
                wait_s = 2.0 if miss_count < 2 else 10.0
            end_t = time.perf_counter() + wait_s
            while not self._stop and time.perf_counter() < end_t:
                time.sleep(0.25)

    def stop(self):
        self._stop = True


def switch_vfd_to_pcmon(host: str):
    """Best-effort HTTP POST /api/control?app=4 so VFD immediately jumps to CRT Monitor."""
    try:
        data = urllib.parse.urlencode({"app": 3}).encode("ascii")
        req = urllib.request.Request(f"http://{host}/api/control", data=data, method="POST")
        with urllib.request.urlopen(req, timeout=1.2):
            pass
    except Exception:
        pass


def _companion_vfd_ip():
    """Read vfd_ip from companion/config.json (auto-bootstrap from config.example.json)."""
    here = os.path.dirname(os.path.abspath(__file__))
    comp = os.path.dirname(here)
    cfg = os.environ.get("VFD_COMPANION_CONFIG") or os.path.join(comp, "config.json")
    if not os.path.exists(cfg):
        try:
            example = os.path.join(comp, "config.example.json")
            if os.path.exists(example):
                import shutil
                shutil.copyfile(example, cfg)
            else:
                with open(cfg, "w", encoding="utf-8") as f:
                    json.dump({"vfd_ip": "192.168.137.237"}, f)
        except Exception:
            pass
    try:
        with open(cfg, "r", encoding="utf-8-sig") as f:
            data = json.load(f)
        ip = str(data.get("vfd_ip", "")).strip()
        if ip:
            return ip
    except Exception:
        pass
    return "192.168.137.237"


def main():
    parser = argparse.ArgumentParser(
        description="VFD Terminal V3 Zero-Dep PC Hardware Monitor (UDP 4210 or USB Serial COMx)"
    )
    parser.add_argument("--host", default=_companion_vfd_ip(), help="ESP32-S3 IP/hostname (default: config.json vfd_ip)")
    parser.add_argument("--port", type=int, default=4210, help="UDP port (default: 4210)")
    parser.add_argument("--serial", help="Use USB Serial port directly (e.g. COM6 — zero pyserial needed!)")
    parser.add_argument("--baud", type=int, default=115200, help="Serial baud rate (default: 115200)")
    parser.add_argument("--fps", type=float, default=20.0, help="Spectrum stream rate Hz (default: 20)")
    parser.add_argument("--lyrics", default="", help="Custom scrolling banner / track text")
    parser.add_argument("--auto-switch", action="store_true", help="Switch VFD to CRT Monitor via HTTP when using UDP")
    parser.add_argument("--interactive", action="store_true", help="Show interactive Chinese menu (safe for Windows .bat)")
    parser.add_argument("--duration", type=float, default=0.0, help="Auto-stop after N seconds (0 = run forever)")
    parser.add_argument("--demo", action="store_true", help="Force synthetic demo metrics & spectrum")
    parser.add_argument("--no-audio-loopback", action="store_true", help="Disable Windows WASAPI loopback capture")
    args = parser.parse_args()

    if args.interactive:
        print("=" * 64)
        print("  VFD 桌面终端 · Windows 实时硬件性能监控推流器 (免 pip 安装)")
        print("=" * 64)
        print("  [1] USB 串口直连推送 (默认 COM6 — 插数据线即用，不占 Wi-Fi)")
        print("  [2] Wi-Fi 局域网 UDP 推送 (默认 vfd.local — 主板已连路由器)")
        print("  [3] Wi-Fi 热点直连 UDP 推送 (192.168.4.1 — 电脑连 VFD-Terminal)")
        print("=" * 64)
        mode = input("请选择模式 [1/2/3，直接回车默认 1]: ").strip() or "1"
        if mode == "1":
            args.serial = input("请输入串口号 [直接回车默认 COM6]: ").strip() or "COM6"
        elif mode == "2":
            args.host = input("请输入 VFD 地址 [直接回车默认 vfd.local]: ").strip() or "vfd.local"
            args.auto_switch = True
            args.serial = None
        else:
            args.host = "192.168.4.1"
            args.auto_switch = True
            args.serial = None
        print()

    try:
        import psutil  # type: ignore
        has_psutil = True
    except ImportError:
        has_psutil = False

    win_sensors = Win32SystemSensors()

    audio = WasapiLoopbackFft()
    if not args.demo and not args.no_audio_loopback:
        if not audio.start():
            print("[AUDIO] Using load-reactive spectrum (optional: `pip install pyaudiowpatch` for real 32-band WASAPI FFT)")

    gpu_poller = AsyncGpuPoller()
    cpu_poller = AsyncCpuSensorPoller()
    sensor_json = SensorJsonReader()   # real CPU/GPU sensors via LibreHardwareMonitor bridge
    if not args.demo:
        gpu_poller.start()
        cpu_poller.start()
        time.sleep(0.35)  # Give nvidia-smi & HWiNFO/LHM 1st sample a head start

    sock = None
    ser = None
    if args.serial:
        ser = open_serial_compat(args.serial, args.baud)
        def send_fn(data):
            try:
                ser.write(data)
            except Exception:
                pass
        link_lbl = f"SERIAL {args.serial}@{args.baud}"
        print(f"[PCMON V3] Streaming LIVE PC telemetry -> {link_lbl} @ {args.fps:.0f} Hz (Ctrl+C to stop)")
    else:
        if args.auto_switch:
            switch_vfd_to_pcmon(args.host)
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        except Exception:
            pass
        # FW-COMP-07: async non-blocking DNS. send_fn() only reads cached IPv4;
        # a daemon worker refreshes it in the background and keeps the last IP on failure.
        target_host = (args.host or "").strip()
        if target_host.lower().startswith("http://"):
            target_host = target_host[7:]
        elif target_host.lower().startswith("https://"):
            target_host = target_host[8:]
        if "/" in target_host:
            target_host = target_host.split("/", 1)[0]
        if not (target_host.startswith("[") and "]" in target_host):
            c1 = target_host.find(":")
            if c1 > 0 and c1 == target_host.rfind(":"):
                target_host = target_host[:c1]
        net_lock = threading.Lock()
        net_state = {"ip": None, "last_res": 0.0, "backoff": 0.0, "in_flight": False}
        dns_stop = threading.Event()

        def _is_ipv4_literal(h):
            try:
                socket.inet_aton(h)
                return True
            except OSError:
                return False

        def _dns_refresh_loop():
            while not dns_stop.is_set():
                with net_lock:
                    cur_ip = net_state["ip"]
                    in_flight = net_state["in_flight"]
                    last_res = net_state["last_res"]
                now_t = time.perf_counter()
                period = 2.0 if cur_ip is None else 30.0
                if not in_flight and (now_t - last_res >= period):
                    with net_lock:
                        net_state["in_flight"] = True
                        net_state["last_res"] = now_t
                    ip = None
                    try:
                        ip = socket.gethostbyname(target_host)
                    except OSError:
                        ip = None
                    with net_lock:
                        net_state["in_flight"] = False
                        if ip:
                            if ip != net_state["ip"]:
                                print(f"[NET] resolved {target_host} -> {ip}:{args.port}", flush=True)
                            net_state["ip"] = ip
                        # failure: keep previous net_state["ip"] untouched
                dns_stop.wait(0.25)

        if _is_ipv4_literal(target_host):
            net_state["ip"] = target_host  # literal IPv4: zero DNS calls
        else:
            threading.Thread(target=_dns_refresh_loop, name="pcmon-dns", daemon=True).start()
            deadline = time.perf_counter() + 1.0
            while time.perf_counter() < deadline:
                with net_lock:
                    if net_state["ip"] is not None:
                        break
                time.sleep(0.02)

        def send_fn(data):
            now_t = time.perf_counter()
            with net_lock:
                ip = net_state["ip"]
                backoff = net_state["backoff"]
            if ip is None or now_t < backoff:
                return
            try:
                sock.sendto(data, (ip, args.port))
                with net_lock:
                    net_state["backoff"] = 0.0
            except OSError:
                with net_lock:
                    net_state["backoff"] = now_t + 0.5
                    net_state["last_res"] = 0.0  # schedule a background refresh promptly
        link_lbl = f"UDP {args.host}:{args.port}"
        print(f"[PCMON V3] Streaming LIVE PC telemetry -> {link_lbl} @ {args.fps:.0f} Hz (Ctrl+C to stop)")

    banner = args.lyrics.strip() or (
        f"LIVE MONITOR: {gpu_poller.gpu_name or 'PC'} [505nm VFD LINK]"
    )

    last_net = psutil.net_io_counters() if (has_psutil and not args.demo) else None
    last_stat_t = 0.0
    last_print_t = 0.0
    t0 = time.perf_counter()
    pkts_sent = 0
    cur_cpu = 20
    cur_gpu = 20

    try:
        send_fn(build_lyrics(banner))
        pkts_sent += 1
        while True:
            now = time.perf_counter()
            t = now - t0
            if args.duration > 0 and t >= args.duration:
                break

            # V3.8.1: the AUDIO page is fed only by the real 128-band sender on UDP 4214.
            # This process no longer emits a synthetic "load-reactive" spectrum: it used
            # to be relayed to the audio page and made bars jump with no music playing.
            if audio.active:
                send_fn(build_spectrum(audio.get_bands()))
                pkts_sent += 1

            # Telemetry at 4 Hz (smooth CRT sweep scope advancement!)
            if now - last_stat_t >= 0.25:
                dt = max(now - last_stat_t, 0.01)
                last_stat_t = now
                vram_used = vram_total = None
                if not args.demo:
                    if has_psutil:
                        cpu = int(psutil.cpu_percent(interval=None))
                        ram = int(psutil.virtual_memory().percent)
                        cf = psutil.cpu_freq()
                        cpu_freq100 = int(round((cf.current if cf else 3600.0) / 100.0))
                        cur_net = psutil.net_io_counters()
                        rx_k = int((cur_net.bytes_recv - last_net.bytes_recv) / 1024.0 / dt)
                        tx_k = int((cur_net.bytes_sent - last_net.bytes_sent) / 1024.0 / dt)
                        last_net = cur_net
                    else:
                        cpu = win_sensors.cpu_percent()
                        ram = win_sensors.ram_percent()
                        cpu_freq100 = win_sensors.cpu_freq_100mhz()
                        rx_k, tx_k = win_sensors.net_kbps()

                    # #COMP-09: ZERO fake load-based estimation formulas! Real sensor probes only.
                    #   CPU Temp : sensors.json -> cpu_poller (HWiNFO/LHM/OHM) -> 0 (unknown)
                    #   GPU Temp : sensors.json <-> gpu_poller (nvidia-smi) -> 0 (unknown)
                    #   Fan %    : sensors.json (fan_rpm) -> cpu_poller.cpu_fan_pct -> gpu_poller.fan_pct -> 255 (unknown)
                    cpu_temp = int(round(cpu_poller.cpu_temp)) if cpu_poller.cpu_temp is not None else 0
                    cpu_pwr = int(round(cpu_poller.cpu_power_w)) if cpu_poller.cpu_power_w is not None else 0
                    gpu = int(round(gpu_poller.gpu_pct)) if gpu_poller.gpu_pct is not None else 0
                    gpu_temp = int(round(gpu_poller.gpu_temp)) if gpu_poller.gpu_temp is not None else 0
                    gpu_freq100 = int(round(gpu_poller.gpu_freq_100mhz)) if gpu_poller.gpu_freq_100mhz is not None else 0
                    gpu_pwr = int(round(gpu_poller.gpu_power_w)) if gpu_poller.gpu_power_w is not None else 0
                    fan = 255
                    if cpu_poller.cpu_fan_pct is not None and 0 <= cpu_poller.cpu_fan_pct <= 100:
                        fan = int(cpu_poller.cpu_fan_pct)
                    elif gpu_poller.fan_pct is not None and 0 <= gpu_poller.fan_pct <= 100:
                        fan = int(gpu_poller.fan_pct)

                    # --- real sensors (LibreHardwareMonitor bridge sensors.json) override above ---
                    vram_used = vram_total = None
                    sj = sensor_json.fresh()
                    if sj:
                        v = _sj_num(sj, "cpu_temp")
                        if v is not None and v > 0: cpu_temp = int(round(v))
                        v = _sj_num(sj, "cpu_power")
                        if v is not None and v >= 0: cpu_pwr = int(round(v))
                        v = _sj_num(sj, "cpu_clock_mhz")
                        if v: cpu_freq100 = max(1, int(round(v / 100.0)))
                        v = _sj_num(sj, "cpu_load")
                        if v is not None: cpu = int(round(v))
                        v = _sj_num(sj, "gpu_temp")
                        if v is not None and v > 0: gpu_temp = int(round(v))
                        v = _sj_num(sj, "gpu_power")
                        if v is not None and v >= 0: gpu_pwr = int(round(v))
                        v = _sj_num(sj, "gpu_clock_mhz")
                        if v: gpu_freq100 = max(1, int(round(v / 100.0)))
                        v = _sj_num(sj, "gpu_load")
                        if v is not None: gpu = int(round(v))
                        v_fpct = _sj_num(sj, "fan_pct")
                        v_frpm = _sj_num(sj, "fan_rpm")
                        if v_fpct is not None and 0 <= v_fpct <= 100:
                            fan = int(round(v_fpct))
                        elif v_frpm is not None and v_frpm > 0:
                            fan = max(1, min(100, int(round(v_frpm * 100.0 / 2400.0))))
                        vu = _sj_num(sj, "vram_used_mb")
                        vt = _sj_num(sj, "vram_total_mb")
                        if vu is not None and vt:
                            vram_used, vram_total = int(vu), int(vt)

                    # Light 1s EMA smoothing on valid real readings (eliminates single-sample spikes)
                    if not hasattr(main, "_ema_state"):
                        main._ema_state = {}
                    _es = main._ema_state
                    if cpu_temp > 0:
                        _es["ct"] = cpu_temp if "ct" not in _es else (_es["ct"] * 0.72 + cpu_temp * 0.28)
                        cpu_temp = int(round(_es["ct"]))
                    if gpu_temp > 0:
                        _es["gt"] = gpu_temp if "gt" not in _es else (_es["gt"] * 0.72 + gpu_temp * 0.28)
                        gpu_temp = int(round(_es["gt"]))
                    if 0 <= fan <= 100:
                        _es["fn"] = fan if "fn" not in _es else (_es["fn"] * 0.72 + fan * 0.28)
                        fan = int(round(_es["fn"]))
                else:
                    cpu = int(38 + 28 * math.sin(t * 0.65))
                    ram = int(60 + 5 * math.sin(t * 0.15))
                    gpu = int(46 + 30 * abs(math.sin(t * 0.48)))
                    cpu_temp = int(50 + cpu * 0.30)
                    gpu_temp = int(46 + gpu * 0.30)
                    cpu_freq100 = 45
                    gpu_freq100 = 18
                    cpu_pwr = int(28 + cpu * 0.7)
                    gpu_pwr = int(45 + gpu * 1.3)
                    fan = int(35 + gpu * 0.45)
                    rx_k = int(240 + 180 * abs(math.sin(t * 1.1)))
                    tx_k = int(42 + 30 * abs(math.cos(t * 0.9)))

                cur_cpu, cur_gpu = cpu, gpu
                send_fn(
                    build_telemetry_v2(
                        cpu, ram, gpu, cpu_temp, rx_k, tx_k,
                        gpu_temp, cpu_freq100, gpu_freq100, cpu_pwr, gpu_pwr, fan,
                        vram_used_mb=vram_used, vram_total_mb=vram_total
                    )
                )
                pkts_sent += 1

                if now - last_print_t >= 1.0:
                    last_print_t = now
                    if cpu_poller.cpu_fan_rpm is not None:
                        fan_s = f"{fan}%({cpu_poller.cpu_fan_rpm}RPM)"
                    elif fan == 255:
                        fan_s = "--(n/a)"
                    elif cpu_poller.cpu_fan_pct is not None:
                        fan_s = f"{fan}%({cpu_poller.source})"
                    elif gpu_poller.fan_pct is not None:
                        fan_s = f"{fan}%(nvidia)"
                    else:
                        fan_s = f"{fan}%(sj)"
                    print(
                        f"[LIVE] CPU {cpu:3d}% {cpu_freq100/10:.1f}G {cpu_temp:2d}C {cpu_pwr:2d}W CFAN {fan_s} | "
                        f"GPU {gpu:3d}% {gpu_freq100/10:.1f}G {gpu_temp:2d}C {gpu_pwr:3d}W | "
                        f"VRAM {vram_used if vram_used is not None else '--'}/"
                        f"{vram_total if vram_total is not None else '--'}MB | "
                        f"RAM {ram:2d}% | NET D:{rx_k}K U:{tx_k}K | {pkts_sent} pkts -> {link_lbl}",
                        flush=True,
                    )

            time.sleep(1.0 / max(args.fps, 1.0))
    except KeyboardInterrupt:
        print("\n[PCMON V3] Stopped.")
    finally:
        audio.stop()
        gpu_poller.stop()
        cpu_poller.stop()
        if sock:
            sock.close()
        if ser:
            ser.close()


if __name__ == "__main__":
    main()
