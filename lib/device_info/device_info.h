#pragma once

#include <device_config.h>

namespace collector {

constexpr uint16_t kMqttBufferBytes = 4096;

struct DeviceSnapshot {
    int64_t timestamp = 0;
    uint32_t uptimeMs = 0;
    std::string chipModel;
    unsigned chipRevision = 0;
    unsigned chipCores = 0;
    unsigned cpuFrequencyMhz = 0;
    uint32_t flashSizeBytes = 0;
    uint32_t flashSpeedHz = 0;
    uint32_t heapSizeBytes = 0;
    uint32_t freeHeapBytes = 0;
    uint32_t firmwareSizeBytes = 0;
    std::string sdkVersion;
    std::string stationMac;
    std::string ssid;
    std::string bssid;
    std::string ip;
    std::string gateway;
    std::string subnet;
    std::string dns;
    int channel = 0;
    int rssiDbm = 0;
};

std::string deviceInfoTopic(const DeviceConfig &config);
// RSSI-only estimate, not measured packet loss, throughput or connection reliability.
int signalPercent(int rssiDbm);
std::string buildDeviceInfo(const DeviceConfig &config, const DeviceSnapshot &snapshot);
bool infoFitsMqttBuffer(const std::string &topic, const std::string &payload);

// One successful local publish per MQTT connection; failed writes retry at 5s.
class InfoReportSchedule {
public:
    void connected(uint32_t now) { pending_ = true; lastAttempt_ = now - kRetryMs; }
    bool due(uint32_t now) const { return pending_ && uint32_t(now - lastAttempt_) >= kRetryMs; }
    void attempted(uint32_t now, bool success) { lastAttempt_ = now; pending_ = !success; }
private:
    static constexpr uint32_t kRetryMs = 5000;
    bool pending_ = false;
    uint32_t lastAttempt_ = 0;
};

} // namespace collector
