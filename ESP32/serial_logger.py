"""
ESP32 Serial Logger
Usage:  python serial_logger.py <output_file> [port] [baud]
Example: python serial_logger.py idle_test.log COM8 115200
"""

import serial
import sys
import os
import time
from datetime import datetime

# ---- Config ----
PORT = sys.argv[2] if len(sys.argv) > 2 else "COM8"
BAUD = int(sys.argv[3]) if len(sys.argv) > 3 else 115200
LOG_FILE = sys.argv[1] if len(sys.argv) > 1 else "capture.log"

# ---- Open serial port ----
try:
    ser = serial.Serial(PORT, BAUD, timeout=1)
except serial.SerialException as e:
    print(f"ERROR: Cannot open {PORT} @ {BAUD}: {e}")
    print("  - Is the ESP32 connected?")
    print("  - Is another monitor (idf.py monitor, PuTTY) using the port?")
    print("  - Check Device Manager for the correct COM number.")
    sys.exit(1)

print(f"Logging {PORT} @ {BAUD} baud -> {os.path.abspath(LOG_FILE)}")
print(f"Started at {datetime.now().strftime('%Y-%m-%d %H:%M:%S')}")
print("Press Ctrl+C to stop.\n")

# ---- Main loop ----
line_count = 0
start_time = time.time()

with open(LOG_FILE, "w", encoding="utf-8", errors="replace", buffering=1) as f:
    f.write(f"# Log started {datetime.now().isoformat()}\n")
    f.write(f"# Port: {PORT} @ {BAUD}\n")
    f.write("# ----------\n")

    try:
        while True:
            raw = ser.readline()
            if not raw:
                continue

            # Decode safely — never crash on bad bytes
            text = raw.decode("utf-8", errors="replace")

            # Print to screen
            sys.stdout.write(text)
            sys.stdout.flush()

            # Write to file
            f.write(text)

            line_count += 1

            # Progress every 60 lines (approx 1 minute at 1 Hz)
            if line_count % 60 == 0:
                elapsed = time.time() - start_time
                sys.stderr.write(
                    f"\n[logged {line_count} lines in {elapsed:.0f}s]\n"
                )

    except KeyboardInterrupt:
        elapsed = time.time() - start_time
        print(f"\n\nStopped. Total: {line_count} lines in {elapsed:.0f}s.")
        print(f"Saved to: {os.path.abspath(LOG_FILE)}")

ser.close()