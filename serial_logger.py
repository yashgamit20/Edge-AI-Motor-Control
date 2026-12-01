"""
ESP32 Serial Logger with Auto-Reconnect
Usage:  python serial_logger.py <output_file> [port] [baud]
"""

import serial
import sys
import os
import time
from datetime import datetime

PORT = sys.argv[2] if len(sys.argv) > 2 else "COM8"
BAUD = int(sys.argv[3]) if len(sys.argv) > 3 else 115200
LOG_FILE = sys.argv[1] if len(sys.argv) > 1 else "capture.log"

def open_port():
    while True:
        try:
            s = serial.Serial(PORT, BAUD, timeout=1)
            print(f"[{datetime.now().strftime('%H:%M:%S')}] Opened {PORT} @ {BAUD}")
            return s
        except serial.SerialException as e:
            print(f"[{datetime.now().strftime('%H:%M:%S')}] Cannot open {PORT}: {e}")
            print("  Retrying in 5 s...")
            time.sleep(5)

print(f"Logging {PORT} @ {BAUD} -> {os.path.abspath(LOG_FILE)}")
print(f"Started at {datetime.now().strftime('%Y-%m-%d %H:%M:%S')}")
print("Press Ctrl+C to stop.\n")

line_count = 0
start_time = time.time()
ser = open_port()

with open(LOG_FILE, "w", encoding="utf-8", errors="replace", buffering=1) as f:
    f.write(f"# Log started {datetime.now().isoformat()}\n")
    f.write(f"# Port: {PORT} @ {BAUD}\n")
    f.write("# ----------\n")

    try:
        while True:
            try:
                raw = ser.readline()
            except (serial.SerialException, OSError) as e:
                # Port disconnected — try to reconnect
                f.write(f"# [{datetime.now().isoformat()}] Port error: {e}\n")
                f.flush()
                print(f"\n[{datetime.now().strftime('%H:%M:%S')}] Port lost: {e}")
                try:
                    ser.close()
                except Exception:
                    pass
                time.sleep(3)
                ser = open_port()
                continue

            if not raw:
                continue

            text = raw.decode("utf-8", errors="replace")
            sys.stdout.write(text)
            sys.stdout.flush()
            f.write(text)
            line_count += 1

            if line_count % 60 == 0:
                elapsed = time.time() - start_time
                sys.stderr.write(f"\n[logged {line_count} lines in {elapsed:.0f}s]\n")

    except KeyboardInterrupt:
        elapsed = time.time() - start_time
        print(f"\n\nStopped. Total: {line_count} lines in {elapsed:.0f}s.")
        print(f"Saved to: {os.path.abspath(LOG_FILE)}")

try:
    ser.close()
except Exception:
    pass