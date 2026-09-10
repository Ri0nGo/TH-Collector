#include "device_info.h"
#include <ArduinoJson.h>

namespace collector {

std::string deviceInfoTopic(const DeviceConfig &c) {
    return "/sys/" + c.productKey + "/" + c.deviceKey + "/uplink/info";
}

int signalPercent(int rssiDbm) {
    if (rssiDbm <= -100) return 0;
    if (rssiDbm >= -50) return 100;
    return 2 * (rssiDbm + 100);
}

std::string buildDeviceInfo(const DeviceConfig &c, const DeviceSnapshot &s) {
    JsonDocument doc;
    doc["schema_version"] = 1;
    doc["key"] = c.deviceKey;
    doc["product_identifier"] = c.productKey;
    doc["ts"] = s.timestamp;
    doc["time_synced"] = s.timestamp > 0;
    doc["uptime_ms"] = s.uptimeMs;

    // Explicit allowlist: never reuse serializeConfig() (which includes secrets).
    auto config = doc["config"].to<JsonObject>();
    config["schema_version"] = c.schemaVersion;
    config["product_key"] = c.productKey;
    config["device_key"] = c.deviceKey;
    config["wifi_ssid"] = c.wifiSsid;
    config["mqtt_host"] = c.mqttHost;
    config["mqtt_port"] = c.mqttPort;
    config["mqtt_user"] = c.mqttUser;
    config["dht_gpio"] = c.dhtGpio;
    config["dht_type"] = c.dhtType;
    config["collect_interval_ms"] = c.collectIntervalMs;
    config["status_interval_ms"] = c.statusIntervalMs;

    auto hardware = doc["hardware"].to<JsonObject>();
    hardware["board_profile"] = "airm2m_core_esp32c3";
    hardware["chip_model"] = s.chipModel;
    hardware["chip_revision"] = s.chipRevision;
    hardware["chip_cores"] = s.chipCores;
    hardware["cpu_frequency_mhz"] = s.cpuFrequencyMhz;
    hardware["flash_size_bytes"] = s.flashSizeBytes;
    hardware["flash_speed_hz"] = s.flashSpeedHz;
    hardware["heap_size_bytes"] = s.heapSizeBytes;
    hardware["free_heap_bytes"] = s.freeHeapBytes;
    hardware["firmware_size_bytes"] = s.firmwareSizeBytes;
    hardware["partition_layout_id"] = "c3_4m_ab_v1";
    hardware["sdk_version"] = s.sdkVersion;
    hardware["station_mac"] = s.stationMac;

    auto wifi = doc["wifi"].to<JsonObject>();
    wifi["ssid"] = s.ssid;
    wifi["bssid"] = s.bssid;
    wifi["ip"] = s.ip;
    wifi["gateway"] = s.gateway;
    wifi["subnet"] = s.subnet;
    wifi["dns"] = s.dns;
    wifi["channel"] = s.channel;
    wifi["rssi_dbm"] = s.rssiDbm;
    wifi["signal_percent"] = signalPercent(s.rssiDbm);
    if (doc.overflowed()) return {};
    std::string result;
    const auto expected = measureJson(doc);
    if (serializeJson(doc, result) != expected || result.size() != expected) return {};
    return result;
}

bool infoFitsMqttBuffer(const std::string &topic, const std::string &payload) {
    // PubSubClient reserves 5 fixed-header bytes and 2 topic-length bytes.
    return !payload.empty() && topic.size() + payload.size() + 7 <= kMqttBufferBytes;
}

} // namespace collector
