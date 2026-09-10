#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace collector {

constexpr std::size_t kMaxConfigBytes = 2048;
constexpr unsigned kSchemaVersion = 1;

struct DeviceConfig {
    unsigned schemaVersion = kSchemaVersion;
    std::string productKey;
    std::string deviceKey;
    std::string wifiSsid;
    std::string wifiPassword;
    std::string mqttHost;
    unsigned mqttPort = 8883;
    std::string mqttUser;
    std::string mqttPassword;
    unsigned dhtGpio = 2;
    unsigned dhtType = 11;
    uint32_t collectIntervalMs = 5000;
    uint32_t statusIntervalMs = 3000;
};

bool validateConfig(const DeviceConfig &config, std::string &error);
// On failure, output remains unchanged. Never put input values in error messages.
bool parseConfig(const std::string &json, DeviceConfig &output, std::string &error);
std::string serializeConfig(const DeviceConfig &config, bool redactSecrets = false);

enum class ReadStatus { Found, Missing, Error };

class ConfigStorage {
public:
    virtual ~ConfigStorage() = default;
    virtual ReadStatus read(std::string &json) = 0;
    virtual bool write(const std::string &json) = 0;
};

enum class LoadStatus { Loaded, Missing, Invalid, StorageError };

class ConfigManager {
public:
    explicit ConfigManager(ConfigStorage &storage) : storage_(storage) {}
    LoadStatus load(DeviceConfig &output, std::string &error);
    bool save(const std::string &json, std::string &error);
private:
    ConfigStorage &storage_;
};

// Bounded serial line framing; an oversized line is discarded through its LF.
enum class LineResult { None, Ready, TooLong };
class ConfigLineReader {
public:
    LineResult push(char byte, std::string &line);
private:
    std::string buffer_;
    bool dropping_ = false;
};

} // namespace collector
