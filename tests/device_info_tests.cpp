#include <device_info.h>
#include <ArduinoJson.h>
#include <cstdlib>
#include <iostream>

using namespace collector;
int checks = 0;
void check(bool value, const char *name) {
    ++checks;
    if (!value) { std::cerr << "FAIL: " << name << '\n'; std::exit(1); }
}

int main() {
    DeviceConfig c;
    c.productKey = "th";
    c.deviceKey = "sensor-001";
    c.wifiSsid = u8"房间\"WiFi";
    c.wifiPassword = "SECRET-WIFI-DO-NOT-SEND";
    c.mqttHost = "mqtt.example.com";
    c.mqttUser = "device-user";
    c.mqttPassword = "SECRET-MQTT-DO-NOT-SEND";
    DeviceSnapshot s;
    s.timestamp = 1790000000;
    s.uptimeMs = 20000;
    s.chipModel = "ESP32-C3";
    s.chipRevision = 4;
    s.chipCores = 1;
    s.cpuFrequencyMhz = 160;
    s.flashSizeBytes = 4194304;
    s.flashSpeedHz = 80000000;
    s.heapSizeBytes = 300000;
    s.freeHeapBytes = 170000;
    s.firmwareSizeBytes = 960000;
    s.sdkVersion = "sdk-test";
    s.stationMac = "AA:BB:CC:DD:EE:01";
    s.ssid = c.wifiSsid;
    s.bssid = "AA:BB:CC:DD:EE:02";
    s.ip = "192.168.1.10";
    s.gateway = "192.168.1.1";
    s.subnet = "255.255.255.0";
    s.dns = "192.168.1.1";
    s.channel = 6;
    s.rssiDbm = -65;
    auto json = buildDeviceInfo(c, s);
    JsonDocument d;
    check(!deserializeJson(d, json), "info is valid JSON");
    check(deviceInfoTopic(c) == "/sys/th/sensor-001/uplink/info", "topic matches server contract");
    check(d["key"].as<std::string>() == c.deviceKey, "device identity");
    check(d["product_identifier"].as<std::string>() == c.productKey, "product identity");
    check(d["ts"].as<int64_t>() == s.timestamp && d["time_synced"].as<bool>(), "timestamp and sync flag");
    check(d["config"]["wifi_ssid"].as<std::string>() == c.wifiSsid, "UTF-8 and quotes preserved");
    check(d["config"]["dht_gpio"].as<unsigned>() == c.dhtGpio, "sensor configuration reported");
    check(d["config"]["collect_interval_ms"].as<uint32_t>() == c.collectIntervalMs, "collection interval reported");
    check(!d["config"].as<JsonObjectConst>()["wifi_password"].is<std::string>(), "Wi-Fi password field excluded");
    check(!d["config"].as<JsonObjectConst>()["mqtt_password"].is<std::string>(), "MQTT password field excluded");
    check(json.find(c.wifiPassword) == std::string::npos && json.find(c.mqttPassword) == std::string::npos,
          "no secret value anywhere in message");
    check(d["hardware"]["chip_model"].as<std::string>() == s.chipModel, "actual chip model");
    check(d["hardware"]["flash_size_bytes"].as<uint32_t>() == s.flashSizeBytes, "flash bytes");
    check(d["hardware"]["free_heap_bytes"].as<uint32_t>() == s.freeHeapBytes, "free heap bytes");
    check(d["wifi"]["rssi_dbm"].as<int>() == -65, "negative RSSI preserved");
    check(d["wifi"]["signal_percent"].as<int>() == 70, "derived signal percent");
    check(d["wifi"]["bssid"].as<std::string>() == s.bssid, "AP identity");
    for (const int rssi : {-120, -100, -75, -50, -30}) {
        const int expected = rssi <= -100 ? 0 : rssi >= -50 ? 100 : 50;
        check(signalPercent(rssi) == expected, "signal estimate clamps at bounds");
    }
    s.timestamp = 0;
    deserializeJson(d, buildDeviceInfo(c, s));
    check(d["ts"].as<int>() == 0 && !d["time_synced"].as<bool>(), "unsynced clock explicitly reported");

    // Exercise escaping and maximum allowed configuration lengths, not just a tiny sample.
    c.productKey = std::string(64, 'p');
    c.deviceKey = std::string(64, 'd');
    c.wifiSsid = std::string(32, '"');
    c.mqttHost = std::string(63, 'a') + "." + std::string(63, 'b') + "." +
                 std::string(63, 'c') + "." + std::string(61, 'd');
    c.mqttUser = std::string(128, '\\');
    s.ssid = c.wifiSsid;
    std::string error;
    check(validateConfig(c, error), "maximum test configuration is firmware-valid");
    check(infoFitsMqttBuffer(deviceInfoTopic(c), buildDeviceInfo(c, s)), "maximum report fits full MQTT packet budget");
    check(!infoFitsMqttBuffer("topic", ""), "empty serialization rejected");
    check(!infoFitsMqttBuffer("topic", std::string(kMqttBufferBytes, 'x')), "oversize report rejected");

    InfoReportSchedule schedule;
    check(!schedule.due(10000), "no report before MQTT connect");
    schedule.connected(20000);
    check(schedule.due(20000), "immediate report on successful connect");
    schedule.attempted(20000, false);
    check(!schedule.due(24999) && schedule.due(25000), "failed publish retries after five seconds");
    schedule.attempted(25000, true);
    check(!schedule.due(100000), "no periodic report after success");
    schedule.connected(100000);
    check(schedule.due(100000), "MQTT reconnect triggers new report");
    schedule.attempted(0xfffffff0u, false);
    check(!schedule.due(100) && schedule.due(4984), "retry timer handles millis wraparound");
    std::cout << "PASS: " << checks << " device info checks\n";
}
