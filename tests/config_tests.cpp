#include <device_config.h>
#include <ArduinoJson.h>
#include <cstdlib>
#include <iostream>
#include <functional>

using namespace collector;
namespace {
int checks = 0;
void check(bool passed, const char *description) {
    ++checks;
    if (!passed) {
        std::cerr << "FAIL: " << description << '\n';
        std::exit(1);
    }
}

DeviceConfig validConfig() {
    DeviceConfig c;
    c.productKey = "th_collector";
    c.deviceKey = "collector-001";
    c.wifiSsid = "test-wifi";
    c.wifiPassword = "wifi-secret-123";
    c.mqttHost = "mqtt.example.com";
    c.mqttUser = "test-user";
    c.mqttPassword = "mqtt-secret-456";
    return c;
}

std::string modified(const std::function<void(JsonDocument &)> &modify) {
    JsonDocument doc;
    deserializeJson(doc, serializeConfig(validConfig()));
    modify(doc);
    std::string json;
    serializeJson(doc, json);
    return json;
}

void rejected(const std::string &json) {
    DeviceConfig output = validConfig();
    output.deviceKey = "unchanged";
    const auto before = serializeConfig(output);
    std::string error;
    check(!parseConfig(json, output, error), "invalid config rejected");
    check(!error.empty(), "invalid config explains error");
    check(serializeConfig(output) == before, "parse failure preserves caller config");
    check(error.find("secret") == std::string::npos, "error does not leak credential");
}

class MemoryStorage : public ConfigStorage {
public:
    ReadStatus state = ReadStatus::Missing;
    std::string record;
    bool failWrite = false;
    bool corruptAfterWrite = false;
    bool failReadAfterWrite = false;
    int writes = 0;
    ReadStatus read(std::string &json) override {
        if (state == ReadStatus::Found) json = record;
        return state;
    }
    bool write(const std::string &json) override {
        ++writes;
        if (failWrite) return false;
        record = corruptAfterWrite ? "corrupt" : json;
        state = failReadAfterWrite ? ReadStatus::Error : ReadStatus::Found;
        return true;
    }
};

void testValidation() {
    auto c = validConfig();
    std::string error;
    DeviceConfig result;
    check(parseConfig(serializeConfig(c), result, error), "valid config parses");
    check(serializeConfig(c) == serializeConfig(result), "all fields survive round trip");
    const auto redacted = serializeConfig(c, true);
    check(redacted.find(c.wifiPassword) == std::string::npos, "show hides Wi-Fi password");
    check(redacted.find(c.mqttPassword) == std::string::npos, "show hides MQTT password");
    check(redacted.find(c.deviceKey) != std::string::npos, "show retains non-secret configuration");

    rejected("");
    rejected("{}");
    rejected("[]");
    rejected(std::string(kMaxConfigBytes + 1, 'x'));
    rejected(serializeConfig(c) + "{}");
    rejected(serializeConfig(c) + "garbage}");
    auto duplicate = serializeConfig(c);
    duplicate.insert(1, "\"mqtt_port\":8883,");
    rejected(duplicate);
    auto trailingComma = serializeConfig(c);
    trailingComma.insert(trailingComma.size() - 1, ",");
    rejected(trailingComma);
    rejected(modified([](JsonDocument &d) { d.remove("mqtt_password"); }));
    rejected(modified([](JsonDocument &d) { d["extra"] = 1; }));
    rejected(modified([](JsonDocument &d) { d.remove("mqtt_password"); d["typo"] = "x"; }));
    rejected(modified([](JsonDocument &d) { d["schema_version"] = 2; }));
    rejected(modified([](JsonDocument &d) { d["mqtt_port"] = "8883"; }));
    rejected(modified([](JsonDocument &d) { d["mqtt_port"] = -1; }));
    rejected(modified([](JsonDocument &d) { d["mqtt_port"] = 0; }));
    rejected(modified([](JsonDocument &d) { d["mqtt_port"] = 65536; }));
    rejected(modified([](JsonDocument &d) { d["mqtt_port"] = 8883.5; }));
    rejected(modified([](JsonDocument &d) { d["dht_gpio"] = true; }));
    rejected(modified([](JsonDocument &d) { d["wifi_ssid"] = nullptr; }));
    rejected(modified([](JsonDocument &d) { d["wifi_ssid"] = std::string("abc\0def", 7); }));
    rejected(modified([](JsonDocument &d) { d["wifi_ssid"] = "network\nname"; }));
    rejected(modified([](JsonDocument &d) { d["wifi_password"] = "short"; }));
    rejected(modified([](JsonDocument &d) { d["wifi_password"] = std::string(64, 'g'); }));
    rejected(modified([](JsonDocument &d) { d["mqtt_password"] = std::string(129, 'p'); }));
    rejected(modified([](JsonDocument &d) { d["mqtt_host"] = "https://mqtt.example.com"; }));
    rejected(modified([](JsonDocument &d) { d["mqtt_host"] = "mqtt.example.com:8883"; }));
    rejected(modified([](JsonDocument &d) { d["mqtt_host"] = "bad..host"; }));
    rejected(modified([](JsonDocument &d) { d["mqtt_host"] = "-bad.host"; }));
    rejected(modified([](JsonDocument &d) { d["collect_interval_ms"] = uint64_t{4294967296ULL}; }));
    rejected(modified([](JsonDocument &d) { d["collect_interval_ms"] = 1999; }));
    rejected(modified([](JsonDocument &d) { d["status_interval_ms"] = 30001; }));
    rejected(modified([](JsonDocument &d) { d["dht_type"] = 21; }));
    for (const auto key : {"bad/key", "bad+key", "bad#key", "bad\"key", "bad key", ""})
        rejected(modified([&](JsonDocument &d) { d["device_key"] = key; }));
    rejected(modified([](JsonDocument &d) { d["product_key"] = std::string(65, 'p'); }));
    for (const unsigned pin : {8u, 9u, 11u, 12u, 13u, 18u, 19u, 20u, 21u, 255u})
        rejected(modified([&](JsonDocument &d) { d["dht_gpio"] = pin; }));

    c = validConfig();
    c.wifiPassword.clear();
    c.mqttUser.clear();
    c.mqttPassword.clear();
    check(parseConfig(serializeConfig(c), result, error), "open Wi-Fi and anonymous MQTT supported");
    c.wifiPassword = std::string(64, 'a');
    c.wifiSsid = std::string(32, 's');
    c.productKey = std::string(64, 'p');
    c.deviceKey = std::string(64, 'd');
    c.mqttPort = 65535;
    c.mqttPassword = std::string(128, 'p');
    c.collectIntervalMs = 3600000;
    c.statusIntervalMs = 30000;
    c.dhtType = 22;
    check(parseConfig(serializeConfig(c), result, error), "upper boundaries and hex PSK accepted");
    c.wifiSsid = u8"温湿度采集器";
    c.mqttHost = "192.168.1.10";
    c.mqttPort = 1;
    c.collectIntervalMs = 2000;
    c.statusIntervalMs = 1000;
    for (const unsigned pin : {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 10u}) {
        c.dhtGpio = pin;
        check(parseConfig(serializeConfig(c), result, error), "supported GPIO and UTF-8 SSID accepted");
    }
    c = validConfig();
    c.wifiPassword = "quote\"and\\backslash";
    check(parseConfig(" \n" + serializeConfig(c) + "\r\n", result, error), "escaped strings and JSON whitespace accepted");
    check(result.wifiPassword == c.wifiPassword, "escaped credential preserved exactly");
}

void testPersistence() {
    MemoryStorage storage;
    ConfigManager manager(storage);
    DeviceConfig active = validConfig();
    const auto initial = serializeConfig(active);
    std::string error;
    check(manager.load(active, error) == LoadStatus::Missing, "empty NVS enters provisioning");
    check(storage.writes == 0, "empty load never writes defaults");
    check(manager.save(initial, error), "valid configuration saves and verifies");
    check(storage.writes == 1, "save uses one complete record write");
    ConfigManager afterReboot(storage);
    DeviceConfig restored;
    check(afterReboot.load(restored, error) == LoadStatus::Loaded, "new manager restores persisted config");
    check(serializeConfig(restored) == initial, "all persisted values retained after simulated reboot");
    check(storage.writes == 1, "normal startup never overwrites settings");
    check(!manager.save("{}", error), "invalid update fails");
    check(storage.writes == 1 && storage.record == initial, "invalid update leaves existing record untouched");
    storage.failWrite = true;
    auto changed = validConfig();
    changed.deviceKey = "new-device";
    check(!manager.save(serializeConfig(changed), error), "write failure never reports success");
    check(storage.record == initial, "failed atomic storage write retains old record");
    storage.failWrite = false;
    storage.corruptAfterWrite = true;
    check(!manager.save(initial, error), "readback mismatch never reports success");
    check(manager.load(active, error) == LoadStatus::Invalid, "corrupt NVS enters provisioning");
    check(serializeConfig(active) == initial, "corrupt load preserves current object");
    check(storage.record == "corrupt", "corrupt record is not automatically erased");
    storage.corruptAfterWrite = false;
    storage.failReadAfterWrite = true;
    check(!manager.save(initial, error), "readback IO failure never reports success");
    check(manager.load(active, error) == LoadStatus::StorageError, "storage error differs from missing config");
    storage.state = ReadStatus::Found;
    storage.record = modified([](JsonDocument &d) { d["schema_version"] = 99; });
    const auto futureRecord = storage.record;
    check(manager.load(active, error) == LoadStatus::Invalid, "unknown schema enters provisioning");
    check(storage.record == futureRecord, "future schema not overwritten by old firmware defaults");
    storage.failReadAfterWrite = false;
    check(manager.save(initial, error), "explicit valid submission can recover bad config");
}

void testSerialFraming() {
    ConfigLineReader reader;
    std::string line;
    for (const char c : std::string("config\r"))
        check(reader.push(c, line) == LineResult::None, "command waits for newline");
    check(reader.push('\n', line) == LineResult::Ready && line == "config", "CRLF command accepted");
    for (std::size_t i = 0; i < kMaxConfigBytes + 100; ++i) reader.push('x', line);
    for (const char c : std::string("{\"schema_version\":1}")) reader.push(c, line);
    check(reader.push('\n', line) == LineResult::TooLong, "entire oversized line discarded including JSON suffix");
    for (const char c : std::string("show")) reader.push(c, line);
    check(reader.push('\n', line) == LineResult::Ready && line == "show", "reader recovers on next line");
    for (std::size_t i = 0; i < kMaxConfigBytes; ++i) reader.push('x', line);
    reader.push('\r', line);
    check(reader.push('\n', line) == LineResult::Ready && line.size() == kMaxConfigBytes, "exact byte limit plus CRLF accepted");
}
} // namespace

int main() {
    testValidation();
    testPersistence();
    testSerialFraming();
    std::cout << "PASS: " << checks << " configuration/persistence/framing checks\n";
}
