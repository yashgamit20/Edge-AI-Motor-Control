"""
ESP32 Serial Logger with Auto-Reconnect and Structured Timestamping.

Usage:
    python tools/serial_logger.py <output_file> [port] [baud]
Example:
    python tools/serial_logger.py data/logs/session_run.log COM8 115200
"""

from __future__ import annotations

from datetime import datetime
import os
import sys
import time
import serial


def open_port(port: str, baud: int) -> serial.Serial:
    while True:
        try:
            s = serial.Serial(port, baud, timeout=1)
            print(f"[{datetime.now().strftime('%H:%M:%S')}] Opened {port} @ {baud}")
            return s
        except serial.SerialException as e:
            print(f"[{datetime.now().strftime('%H:%M:%S')}] Cannot open {port}: {e}")
            print("  Retrying in 5 s...")
            time.sleep(5)


def main() -> None:
    log_file = sys.argv[1] if len(sys.argv) > 1 else "capture.log"
    port = sys.argv[2] if len(sys.argv) > 2 else "COM8"
    baud = int(sys.argv[3]) if len(sys.argv) > 3 else 115200

    print(f"Logging {port} @ {baud} -> {os.path.abspath(log_file)}")
    print(f"Started at {datetime.now().strftime('%Y-%m-%d %H:%M:%S')}")
    print("Press Ctrl+C to stop.\n")

    line_count = 0
    start_time = time.time()
    ser = open_port(port, baud)

    with open(log_file, "w", encoding="utf-8", errors="replace", buffering=1) as f:
        f.write(f"# Log started {datetime.now().isoformat()}\n")
        f.write(f"# Port: {port} @ {baud}\n")
        f.write("# ----------\n")

        try:
            while True:
                try:
                    raw = ser.readline()
                except (serial.SerialException, OSError) as e:
                    f.write(f"# [{datetime.now().isoformat()}] Port error: {e}\n")
                    f.flush()
                    print(f"\n[{datetime.now().strftime('%H:%M:%S')}] Port lost: {e}")
                    try:
                        ser.close()
                    except Exception:
                        pass
                    time.sleep(3)
                    ser = open_port(port, baud)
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
            print(f"Saved to: {os.path.abspath(log_file)}")

    try:
        ser.close()
    except Exception:
        pass


if __name__ == "__main__":
    main()
