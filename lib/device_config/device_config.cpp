#include "device_config.h"

#include <ArduinoJson.h>
#include <cstring>

namespace collector {
namespace {

bool fail(std::string &error, const char *message) {
    error = message;
    return false;
}

bool asciiAlphaNumeric(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9');
}

bool hasControl(const std::string &value) {
    for (unsigned char c : value) {
        if (c < 0x20 || c == 0x7f) return true;
    }
    return false;
}

bool validKey(const std::string &value) {
    if (value.empty() || value.size() > 64) return false;
    for (unsigned char c : value) {
        if (!asciiAlphaNumeric(c) && c != '_' && c != '-' && c != '.') return false;
    }
    return true;
}

bool validHost(const std::string &value) {
    if (value.empty() || value.size() > 253) return false;
    std::size_t labelStart = 0;
    for (std::size_t i = 0; i <= value.size(); ++i) {
        if (i == value.size() || value[i] == '.') {
            const auto length = i - labelStart;
            if (length == 0 || length > 63 || value[labelStart] == '-' || value[i - 1] == '-')
                return false;
            labelStart = i + 1;
        } else if (!asciiAlphaNumeric(static_cast<unsigned char>(value[i])) && value[i] != '-') {
            return false;
        }
    }
    return true;
}

bool validWifiPassword(const std::string &value) {
    if (hasControl(value)) return false;
    if (value.empty() || (value.size() >= 8 && value.size() <= 63)) return true;
    if (value.size() != 64) return false;
    for (char c : value) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
            return false;
    }
    return true;
}

const char *const kFields[] = {
    "schema_version", "product_key", "device_key", "wifi_ssid", "wifi_password",
    "mqtt_host", "mqtt_port", "mqtt_user", "mqtt_password", "dht_gpio", "dht_type",
    "collect_interval_ms", "status_interval_ms"
};

bool knownField(const char *key) {
    for (const auto field : kFields) {
        if (std::strcmp(key, field) == 0) return true;
    }
    return false;
}

// Accept exactly one flat JSON object with quoted keys and string/integer values.
// ArduinoJson intentionally accepts some non-JSON syntax and trailing content;
// reject it here so a pasted second command can never be silently ignored.
bool hasStrictFraming(const std::string &json) {
    std::size_t pos = 0;
    auto space = [&]() {
        while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' ||
               json[pos] == '\r' || json[pos] == '\n')) ++pos;
    };
    auto quoted = [&]() {
        if (pos >= json.size() || json[pos++] != '"') return false;
        while (pos < json.size()) {
            const unsigned char byte = json[pos++];
            if (byte < 0x20) return false;
            if (byte == '"') return true;
            if (byte == '\\') {
                if (pos >= json.size()) return false;
                const char escape = json[pos++];
                if (escape == 'u') {
                    for (int i = 0; i < 4; ++i) {
                        if (pos >= json.size()) return false;
                        const char c = json[pos++];
                        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                              (c >= 'A' && c <= 'F'))) return false;
                    }
                } else if (std::strchr("\"\\/bfnrt", escape) == nullptr) return false;
            }
        }
        return false;
    };
    space();
    if (pos >= json.size() || json[pos++] != '{') return false;
    unsigned count = 0;
    for (;;) {
        space();
        if (!quoted()) return false;
        space();
        if (pos >= json.size() || json[pos++] != ':') return false;
        space();
        if (pos < json.size() && json[pos] == '"') {
            if (!quoted()) return false;
        } else {
            const auto start = pos;
            while (pos < json.size() && json[pos] >= '0' && json[pos] <= '9') ++pos;
            if (pos == start || (pos - start > 1 && json[start] == '0')) return false;
        }
        ++count;
        space();
        if (pos >= json.size()) return false;
        const char separator = json[pos++];
        if (separator == '}') break;
        if (separator != ',') return false;
    }
    space();
    return pos == json.size() && count == sizeof(kFields) / sizeof(kFields[0]);
}

} // namespace

bool validateConfig(const DeviceConfig &c, std::string &error) {
    error.clear();
    if (c.schemaVersion != kSchemaVersion) return fail(error, "unsupported schema_version");
    if (!validKey(c.productKey)) return fail(error, "invalid product_key");
    if (!validKey(c.deviceKey)) return fail(error, "invalid device_key");
    if (c.wifiSsid.empty() || c.wifiSsid.size() > 32 || hasControl(c.wifiSsid))
        return fail(error, "invalid wifi_ssid");
    if (!validWifiPassword(c.wifiPassword)) return fail(error, "invalid wifi_password");
    if (!validHost(c.mqttHost)) return fail(error, "invalid mqtt_host");
    if (c.mqttPort < 1 || c.mqttPort > 65535) return fail(error, "invalid mqtt_port");
    if (c.mqttUser.size() > 128 || hasControl(c.mqttUser)) return fail(error, "invalid mqtt_user");
    if (c.mqttPassword.size() > 128 || hasControl(c.mqttPassword)) return fail(error, "invalid mqtt_password");
    if (!(c.dhtGpio <= 7 || c.dhtGpio == 10)) return fail(error, "invalid dht_gpio for CORE board");
    if (c.dhtType != 11 && c.dhtType != 22) return fail(error, "unsupported dht_type");
    if (c.collectIntervalMs < 2000 || c.collectIntervalMs > 3600000)
        return fail(error, "invalid collect_interval_ms");
    if (c.statusIntervalMs < 1000 || c.statusIntervalMs > 30000)
        return fail(error, "invalid status_interval_ms");
    return true;
}

bool parseConfig(const std::string &json, DeviceConfig &output, std::string &error) {
    if (json.empty() || json.size() > kMaxConfigBytes) return fail(error, "invalid config size");
    if (json.find('\0') != std::string::npos || !hasStrictFraming(json))
        return fail(error, "config must be one JSON object");
    JsonDocument doc;
    if (deserializeJson(doc, json, DeserializationOption::NestingLimit(2)) || !doc.is<JsonObject>())
        return fail(error, "invalid config JSON");
    const auto object = doc.as<JsonObjectConst>();
    if (object.size() != sizeof(kFields) / sizeof(kFields[0]))
        return fail(error, "missing or unknown config field");
    for (JsonPairConst pair : object) {
        if (pair.key().size() != std::strlen(pair.key().c_str()) || !knownField(pair.key().c_str()))
            return fail(error, "unknown config field");
    }
    const char *const strings[] = {"product_key", "device_key", "wifi_ssid", "wifi_password",
                                  "mqtt_host", "mqtt_user", "mqtt_password"};
    for (const auto field : strings) {
        if (!object[field].is<const char *>()) return fail(error, "config string field has wrong type");
    }
    const char *const numbers[] = {"schema_version", "mqtt_port", "dht_gpio", "dht_type",
                                  "collect_interval_ms", "status_interval_ms"};
    for (const auto field : numbers) {
        if (!object[field].is<uint32_t>()) return fail(error, "config integer field has wrong type");
    }
    DeviceConfig candidate;
    candidate.schemaVersion = object["schema_version"].as<unsigned>();
    candidate.productKey = object["product_key"].as<std::string>();
    candidate.deviceKey = object["device_key"].as<std::string>();
    candidate.wifiSsid = object["wifi_ssid"].as<std::string>();
    candidate.wifiPassword = object["wifi_password"].as<std::string>();
    candidate.mqttHost = object["mqtt_host"].as<std::string>();
    candidate.mqttPort = object["mqtt_port"].as<unsigned>();
    candidate.mqttUser = object["mqtt_user"].as<std::string>();
    candidate.mqttPassword = object["mqtt_password"].as<std::string>();
    candidate.dhtGpio = object["dht_gpio"].as<unsigned>();
    candidate.dhtType = object["dht_type"].as<unsigned>();
    candidate.collectIntervalMs = object["collect_interval_ms"].as<uint32_t>();
    candidate.statusIntervalMs = object["status_interval_ms"].as<uint32_t>();
    if (!validateConfig(candidate, error)) return false;
    output = candidate;
    return true;
}

std::string serializeConfig(const DeviceConfig &c, bool redactSecrets) {
    JsonDocument doc;
    doc["schema_version"] = c.schemaVersion;
    doc["product_key"] = c.productKey;
    doc["device_key"] = c.deviceKey;
    doc["wifi_ssid"] = c.wifiSsid;
    doc["wifi_password"] = redactSecrets ? "<hidden>" : c.wifiPassword;
    doc["mqtt_host"] = c.mqttHost;
    doc["mqtt_port"] = c.mqttPort;
    doc["mqtt_user"] = c.mqttUser;
    doc["mqtt_password"] = redactSecrets ? "<hidden>" : c.mqttPassword;
    doc["dht_gpio"] = c.dhtGpio;
    doc["dht_type"] = c.dhtType;
    doc["collect_interval_ms"] = c.collectIntervalMs;
    doc["status_interval_ms"] = c.statusIntervalMs;
    if (doc.overflowed()) return {};
    std::string json;
    serializeJson(doc, json);
    return json;
}

LoadStatus ConfigManager::load(DeviceConfig &output, std::string &error) {
    error.clear();
    std::string json;
    switch (storage_.read(json)) {
    case ReadStatus::Missing:
        error = "configuration missing";
        return LoadStatus::Missing;
    case ReadStatus::Error:
        error = "NVS read failed; existing record was not erased";
        return LoadStatus::StorageError;
    case ReadStatus::Found:
        return parseConfig(json, output, error) ? LoadStatus::Loaded : LoadStatus::Invalid;
    }
    return LoadStatus::StorageError;
}

bool ConfigManager::save(const std::string &json, std::string &error) {
    DeviceConfig candidate;
    if (!parseConfig(json, candidate, error)) return false;
    const auto encoded = serializeConfig(candidate);
    if (encoded.empty() || encoded.size() > kMaxConfigBytes)
        return fail(error, "config serialization failed or too large");
    if (!storage_.write(encoded)) return fail(error, "NVS write failed; not restarting");
    std::string readback;
    if (storage_.read(readback) != ReadStatus::Found || readback != encoded)
        return fail(error, "NVS verification failed; not restarting");
    error.clear();
    return true;
}

LineResult ConfigLineReader::push(char byte, std::string &line) {
    if (byte == '\n') {
        const bool wasDropping = dropping_;
        dropping_ = false;
        if (!wasDropping) {
            if (!buffer_.empty() && buffer_.back() == '\r') buffer_.pop_back();
            line = buffer_;
        }
        buffer_.clear();
        return wasDropping ? LineResult::TooLong : LineResult::Ready;
    }
    if (!dropping_) {
        // Permit one extra CR for a maximal-length CRLF line.
        if (buffer_.size() == kMaxConfigBytes && byte == '\r') buffer_ += byte;
        else if (buffer_.size() >= kMaxConfigBytes) {
            dropping_ = true;
            buffer_.clear();
        } else buffer_ += byte;
    }
    return LineResult::None;
}

} // namespace collector
