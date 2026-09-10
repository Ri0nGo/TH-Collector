"""No hardware/pyserial dependency: exercise host validation and serial protocol."""
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("write_config", ROOT / "scripts" / "write_config.py")
script = importlib.util.module_from_spec(spec)
spec.loader.exec_module(script)


class Clock:
    def __init__(self):
        self.now = 0

    def time(self):
        return self.now

    def sleep(self, seconds):
        self.now += seconds


class SerialFailure(OSError):
    pass


class FakePort:
    def __init__(self, module, **kwargs):
        self.module = module
        self.pending = bytearray()
        self.input = bytearray()
        self.writes = []
        self.records = []
        self.closed = False
        self.dtr = False
        self.rts = False
        self.port = None
        self.options = kwargs

    def open(self):
        if self.module.open_failures:
            self.module.open_failures -= 1
            raise SerialFailure("occupied or disconnected")

    def close(self):
        self.closed = True

    def reset_input_buffer(self):
        self.pending.clear()

    def write(self, value):
        if self.module.zero_write:
            return 0
        count = min(len(value), self.module.write_chunk)
        data = value[:count]
        self.writes.append(data)
        self.input.extend(data)
        while b"\n" in self.input:
            line, _, rest = self.input.partition(b"\n")
            self.input = bytearray(rest)
            if line == b"config":
                self.module.probes += 1
                if self.module.mode == "startup_error":
                    self.pending.extend(b"Startup stopped: bad partitions\n")
                elif self.module.mode != "silent" and self.module.probes >= self.module.probes_before_mode:
                    self.pending.extend(script.MODE + b"\r\n")
                    if self.module.stale_ack:
                        self.pending.extend(script.SAVED + b"\n")
            elif line.startswith(b"{"):
                self.records.append(bytes(line))
                if self.module.mode == "reject":
                    # Raw device errors are not trusted: they may contain secrets.
                    self.pending.extend(b"CONFIG_ERROR: secret-password\n")
                elif self.module.mode == "ok":
                    self.pending.extend(script.SAVED + b"\r\n")
        return count

    def read(self, count):
        self.module.clock.sleep(0.05)
        if self.records and self.module.mode == "disconnect":
            raise SerialFailure("secret-password")
        if self.module.disconnect_before_mode and not self.records:
            self.module.disconnect_before_mode = False
            raise SerialFailure("USB re-enumeration")
        count = min(count, self.module.read_chunk)
        data = bytes(self.pending[:count])
        del self.pending[:count]
        return data


class FakeSerial:
    SerialException = SerialFailure

    def __init__(self, clock, mode="ok"):
        self.clock = clock
        self.mode = mode
        self.ports = []
        self.open_failures = 0
        self.disconnect_before_mode = False
        self.probes_before_mode = 1
        self.probes = 0
        self.read_chunk = 256
        self.write_chunk = 9999
        self.zero_write = False
        self.stale_ack = False

    def Serial(self, **kwargs):
        port = FakePort(self, **kwargs)
        self.ports.append(port)
        return port


class PayloadTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "device.local.json"
        self.config = json.loads((ROOT / "config.example.json").read_text(encoding="utf-8"))

    def prepare(self, config=None, encoding="utf-8"):
        self.path.write_text(json.dumps(self.config if config is None else config, ensure_ascii=False, indent=2), encoding=encoding)
        return script.prepare_payload(self.path)

    def test_multiline_utf8_bom_compacts_without_changing_values(self):
        self.config["wifi_ssid"] = "温湿度网络"
        self.config["wifi_password"] = 'quote"and\\backslash'
        data = self.prepare(encoding="utf-8-sig")
        self.assertEqual(data.count(b"\n"), 1)
        self.assertTrue(data.endswith(b"\n"))
        self.assertEqual(json.loads(data), self.config)
        self.assertLessEqual(len(data) - 1, 2048)

    def test_duplicate_field_rejected_before_serial(self):
        text = json.dumps(self.config)
        self.path.write_text(text.replace("{", '{"mqtt_port": 1,', 1), encoding="utf-8")
        with self.assertRaises(script.ProvisionError):
            script.prepare_payload(self.path)

    def test_invalid_values_and_types(self):
        cases = {
            "schema_version": [0, 2, True],
            "device_key": ["bad/key", "bad#key", "", "x" * 65],
            "wifi_ssid": ["", "中" * 11, "bad\nname", "\ud800"],
            "wifi_password": ["short", "g" * 64, None],
            "mqtt_host": ["https://host", "host:8883", "a..b", "-a.b"],
            "mqtt_port": [0, 65536, "8883", 8883.0, True],
            "mqtt_user": ["u" * 129],
            "mqtt_password": ["p" * 129, "x\0y"],
            "dht_gpio": [8, 9, 12, 20, -1],
            "dht_type": [21],
            "collect_interval_ms": [1999, 3600001],
            "status_interval_ms": [999, 30001],
        }
        for key, values in cases.items():
            for value in values:
                with self.subTest(key=key, value=repr(value)):
                    config = dict(self.config, **{key: value})
                    # ASCII escapes also cover an invalid Unicode surrogate.
                    self.path.write_text(json.dumps(config), encoding="utf-8")
                    with self.assertRaises(script.ProvisionError):
                        script.prepare_payload(self.path)

    def test_missing_extra_and_non_object(self):
        for config in [[], {}, dict(self.config, extra=1), {k: v for k, v in self.config.items() if k != "mqtt_password"}]:
            with self.assertRaises(script.ProvisionError):
                self.prepare(config)

    def test_file_failures_do_not_echo_contents(self):
        for raw in [b"secret-password invalid JSON", b"\xff", b" " * 65537]:
            self.path.write_bytes(raw)
            with self.assertRaises(script.ProvisionError) as caught:
                script.prepare_payload(self.path)
            self.assertNotIn("secret-password", str(caught.exception))

    def test_open_network_and_hex_psk(self):
        for password in ["", "a" * 64]:
            self.config["wifi_password"] = password
            self.config["mqtt_password"] = ""
            self.config["mqtt_user"] = ""
            self.assertEqual(json.loads(self.prepare()), self.config)


class ProtocolTests(unittest.TestCase):
    def setUp(self):
        self.clock = Clock()
        self.serial = FakeSerial(self.clock)
        self.output = []
        self.payload = b'{"test":"secret-password"}\n'

    def run_protocol(self, **kwargs):
        return script.provision(self.serial, "test-port", self.payload, timeout=3,
                                clock=self.clock.time, sleep=self.clock.sleep,
                                notify=self.output.append, **kwargs)

    def test_success_requires_mode_then_verified_ack(self):
        self.run_protocol()
        port = self.serial.ports[0]
        self.assertEqual(port.records, [self.payload.rstrip(b"\n")])
        self.assertTrue(port.closed)
        self.assertFalse(port.dtr)
        self.assertFalse(port.rts)
        self.assertIn("CONFIG_SAVED", self.output[-1])
        self.assertNotIn("secret-password", " ".join(self.output))

    def test_fragmented_responses_and_partial_writes(self):
        self.serial.read_chunk = 9
        self.serial.write_chunk = 3
        self.run_protocol()
        self.assertEqual(len(self.serial.ports[0].records), 1)

    def test_wait_for_manual_reset_and_retry_open(self):
        self.serial.open_failures = 1
        self.serial.probes_before_mode = 3
        self.run_protocol(reset="none")
        self.assertEqual(len(self.serial.ports), 2)
        self.assertTrue(all(port.closed for port in self.serial.ports))

    def test_reconnect_before_transmission(self):
        self.serial.disconnect_before_mode = True
        self.run_protocol()
        self.assertEqual(sum(len(p.records) for p in self.serial.ports), 1)

    def test_stale_ack_never_confirms_new_write(self):
        self.serial.mode = "no_ack"
        self.serial.stale_ack = True
        with self.assertRaisesRegex(script.ProvisionError, "unknown"):
            self.run_protocol()
        self.assertEqual(len(self.serial.ports[0].records), 1)

    def test_no_mode_never_sends_json(self):
        self.serial.mode = "silent"
        with self.assertRaisesRegex(script.ProvisionError, "Could not enter"):
            self.run_protocol()
        self.assertFalse(self.serial.ports[0].records)

    def test_post_send_disconnect_is_ambiguous_without_resend(self):
        self.serial.mode = "disconnect"
        with self.assertRaisesRegex(script.ProvisionError, "unknown") as caught:
            self.run_protocol()
        self.assertNotIn("secret-password", str(caught.exception))
        self.assertEqual(len(self.serial.ports), 1)
        self.assertEqual(len(self.serial.ports[0].records), 1)

    def test_device_rejection_does_not_echo_raw_error(self):
        self.serial.mode = "reject"
        with self.assertRaisesRegex(script.ProvisionError, "rejected") as caught:
            self.run_protocol()
        self.assertNotIn("secret-password", str(caught.exception))

    def test_startup_failure_does_not_write_config(self):
        self.serial.mode = "startup_error"
        with self.assertRaisesRegex(script.ProvisionError, "startup failed"):
            self.run_protocol()
        self.assertFalse(self.serial.ports[0].records)

    def test_zero_write_fails_and_closes(self):
        self.serial.zero_write = True
        with self.assertRaisesRegex(script.ProvisionError, "no progress"):
            self.run_protocol()
        self.assertTrue(self.serial.ports[0].closed)

    def test_oversized_and_fragmented_lines(self):
        lines = script.Lines()
        self.assertEqual(list(lines.feed(b"x" * 6000 + b"\nCONFIG_")), [])
        self.assertEqual(list(lines.feed(b"MODE\r\n")), [b"CONFIG_MODE"])


if __name__ == "__main__":
    unittest.main()
