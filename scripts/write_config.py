#!/usr/bin/env python3
"""Provision an already-flashed TH-Collector v2 over a local serial port.

Windows：
    python scripts/write_config.py --config device.local.json --port COM5

Mac:
    python3 scripts/write_config.py --config device.local.json --port /dev/cu.usbserial-XXXX

Linux:
    python3 scripts/write_config.py --config device.local.json --port /dev/ttyUSB0
"""
import argparse
import json
import math
from pathlib import Path
import re
import sys
import time

MAX_WIRE_BYTES = 2048
MAX_FILE_BYTES = 65536
STRINGS = {
    "product_key", "device_key", "wifi_ssid", "wifi_password",
    "mqtt_host", "mqtt_user", "mqtt_password",
}
INTEGERS = {
    "schema_version", "mqtt_port", "dht_gpio", "dht_type",
    "collect_interval_ms", "status_interval_ms",
}
SAVED = b"CONFIG_SAVED: verified; restarting"
MODE = b"CONFIG_MODE: send one complete JSON line (max 2048 bytes)."


class ProvisionError(Exception):
    """Safe to display; never contains configuration values or raw serial output."""


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ProvisionError("JSON contains a duplicate field.")
        result[key] = value
    return result


def prepare_payload(path):
    try:
        with Path(path).open("rb") as handle:
            raw = handle.read(MAX_FILE_BYTES + 1)
        if len(raw) > MAX_FILE_BYTES:
            raise ProvisionError("Configuration file exceeds 64 KiB.")
        config = json.loads(raw.decode("utf-8-sig"), object_pairs_hook=unique_object)
    except (OSError, UnicodeError, ValueError, RecursionError):
        raise ProvisionError("Cannot read configuration: use an accessible UTF-8 JSON file.") from None
    if not isinstance(config, dict) or set(config) != STRINGS | INTEGERS:
        raise ProvisionError("Configuration fields must exactly match the schema_version=1 example.")
    for key in STRINGS:
        value = config[key]
        if not isinstance(value, str) or any(ord(c) < 32 or ord(c) == 127 for c in value):
            raise ProvisionError(f"Invalid string field: {key}.")
    for key in INTEGERS:
        if type(config[key]) is not int:  # bool is not an integer configuration value
            raise ProvisionError(f"Expected integer field: {key}.")

    def require(condition, field):
        if not condition:
            raise ProvisionError(f"Invalid field: {field}.")

    try:
        lengths = {key: len(config[key].encode("utf-8")) for key in STRINGS}
        require(config["schema_version"] == 1, "schema_version")
        for key in ("product_key", "device_key"):
            require(re.fullmatch(r"[A-Za-z0-9_.-]{1,64}", config[key]), key)
        require(1 <= lengths["wifi_ssid"] <= 32, "wifi_ssid")
        password = config["wifi_password"]
        require(not password or 8 <= lengths["wifi_password"] <= 63 or
                re.fullmatch(r"[0-9a-fA-F]{64}", password), "wifi_password")
        host = config["mqtt_host"]
        require(1 <= lengths["mqtt_host"] <= 253 and all(
            re.fullmatch(r"[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?", label)
            for label in host.split(".")), "mqtt_host")
        for key in ("mqtt_user", "mqtt_password"):
            require(lengths[key] <= 128, key)
        require(1 <= config["mqtt_port"] <= 65535, "mqtt_port")
        require(config["dht_gpio"] in (*range(8), 10), "dht_gpio")
        require(config["dht_type"] in (11, 22), "dht_type")
        require(2000 <= config["collect_interval_ms"] <= 3600000, "collect_interval_ms")
        require(1000 <= config["status_interval_ms"] <= 30000, "status_interval_ms")
        payload = json.dumps(config, ensure_ascii=False, separators=(",", ":"), allow_nan=False).encode("utf-8")
    except UnicodeError:
        raise ProvisionError("Configuration contains invalid Unicode.") from None
    if len(payload) > MAX_WIRE_BYTES:
        raise ProvisionError("Compact JSON exceeds the firmware's 2048-byte limit.")
    return payload + b"\n"


class Lines:
    """Preserve partial reads and bound unsolicited device output."""
    def __init__(self):
        self.buffer = bytearray()
        self.dropping = False

    def feed(self, chunk):
        for byte in chunk:
            if byte == 10:
                if not self.dropping:
                    yield bytes(self.buffer).rstrip(b"\r")
                self.buffer.clear()
                self.dropping = False
            elif not self.dropping:
                if len(self.buffer) >= 4096:
                    self.buffer.clear()
                    self.dropping = True
                else:
                    self.buffer.append(byte)


def open_port(serial_module, port, baud):
    connection = serial_module.Serial(port=None, baudrate=baud, timeout=0.1, write_timeout=3,
                                      xonxoff=False, rtscts=False, dsrdtr=False)
    try:
        connection.dtr = False
        connection.rts = False
        connection.port = port
        connection.open()
        return connection
    except (OSError, serial_module.SerialException):
        connection.close()
        raise


def write_all(connection, data):
    offset = 0
    while offset < len(data):
        count = connection.write(data[offset:])
        if not count:
            raise ProvisionError("Serial write made no progress; write result is unconfirmed.")
        offset += count


def provision(serial_module, port, payload, *, baud=115200, timeout=30,
              reset="auto", notify=print, clock=time.monotonic, sleep=time.sleep):
    connection = None
    sent = False
    deadline = clock() + timeout
    reconnect_at = 0
    next_probe = 0
    reset_done = False
    lines = Lines()
    notify("Waiting for configuration mode. If automatic reset does not work, press RESET (not BOOT).")
    try:
        while clock() < deadline:
            try:
                if connection is None:
                    if clock() < reconnect_at:
                        sleep(0.1)
                        continue
                    connection = open_port(serial_module, port, baud)
                    lines = Lines()
                    if not reset_done:
                        reset_done = True
                        # RTS-only hard reset; never assert DTR/BOOT. Native USB
                        # or clone boards may require the physical RESET button.
                        if reset == "auto":
                            try:
                                connection.rts = True
                                sleep(0.1)
                            finally:
                                connection.rts = False
                if not sent and clock() >= next_probe:
                    write_all(connection, b"config\n")
                    next_probe = clock() + 0.5
                chunk = connection.read(256)
                for line in lines.feed(chunk):
                    if line.startswith(b"Partition mismatch:") or line.startswith(b"Startup stopped:"):
                        raise ProvisionError("Firmware startup failed. Verify the v2 firmware, Flash size and partition layout.")
                    if not sent and line == MODE:
                        notify("Configuration mode confirmed; sending JSON (contents hidden).")
                        # Discard any queued old responses; don't accept a stale
                        # CONFIG_SAVED from before this transmission as our ACK.
                        connection.reset_input_buffer()
                        lines = Lines()
                        sent = True  # a partial transmission is already ambiguous
                        deadline = clock() + timeout
                        write_all(connection, payload)
                        break
                    if sent and line == SAVED:
                        notify("CONFIG_SAVED: device verified the NVS write and will restart.")
                        return
                    if sent and line.startswith(b"CONFIG_ERROR:"):
                        raise ProvisionError("Device rejected the configuration or could not verify the NVS write. No success confirmed.")
                if not chunk:
                    sleep(0.01)
            except (OSError, serial_module.SerialException):
                if connection is not None:
                    try:
                        connection.close()
                    except (OSError, serial_module.SerialException):
                        pass
                connection = None
                if sent:
                    raise ProvisionError("Serial disconnected after transmission. Save result is unknown; do not assume failure or success. Reconnect and inspect configuration.") from None
                reconnect_at = clock() + 0.5
        if sent:
            raise ProvisionError("Timed out waiting for CONFIG_SAVED. Save result is unknown; reconnect and inspect configuration before retrying.")
        raise ProvisionError("Could not enter configuration mode. Check the port, close other serial tools, ensure v2 is flashed, and press RESET. On Linux check serial permissions.")
    finally:
        if connection is not None:
            try:
                connection.close()
            except (OSError, serial_module.SerialException):
                pass


def positive_timeout(value):
    number = float(value)
    if not math.isfinite(number) or number <= 0 or number > 300:
        raise argparse.ArgumentTypeError("timeout must be between 0 and 300 seconds")
    return number


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--config", required=True, type=Path, help="UTF-8 JSON file (multi-line or BOM allowed)")
    parser.add_argument("--port", required=True, help="COM5, /dev/cu.usbserial-..., /dev/ttyUSB0, etc.")
    parser.add_argument("--baud", type=int, default=115200, choices=[115200], help="v2 firmware baud rate")
    parser.add_argument("--timeout", type=positive_timeout, default=30, help="seconds for mode entry, then separately for save confirmation")
    parser.add_argument("--reset", choices=["auto", "none"], default="auto", help="RTS reset, or press RESET manually")
    args = parser.parse_args(argv)
    try:
        payload = prepare_payload(args.config)  # validate before touching the board
        try:
            import serial
        except ImportError:
            raise ProvisionError("pyserial is missing. Run: python -m pip install -r scripts/requirements.txt") from None
        provision(serial, args.port, payload, baud=args.baud, timeout=args.timeout, reset=args.reset)
        return 0
    except ProvisionError as error:
        print(f"ERROR: {error}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print("Cancelled. If JSON was already sent, its save result may be unknown.", file=sys.stderr)
        return 130


if __name__ == "__main__":
    sys.exit(main())
