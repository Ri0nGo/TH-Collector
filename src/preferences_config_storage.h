#pragma once

#include <Preferences.h>
#include <device_config.h>

// Preferences::putBytes commits a single blob. Never clear the namespace or NVS.
class PreferencesConfigStorage : public collector::ConfigStorage {
public:
    collector::ReadStatus read(std::string &json) override {
        Preferences prefs;
        // Read-write open creates only the namespace on an unprovisioned device.
        if (!prefs.begin("th_config", false)) return collector::ReadStatus::Error;
        if (!prefs.isKey("config")) {
            prefs.end();
            return collector::ReadStatus::Missing;
        }
        if (prefs.getType("config") != PT_BLOB) {
            prefs.end();
            return collector::ReadStatus::Error;
        }
        const size_t size = prefs.getBytesLength("config");
        if (size == 0 || size > collector::kMaxConfigBytes) {
            prefs.end();
            return collector::ReadStatus::Error;
        }
        json.resize(size);
        const size_t read = prefs.getBytes("config", &json[0], size);
        prefs.end();
        return read == size ? collector::ReadStatus::Found : collector::ReadStatus::Error;
    }

    bool write(const std::string &json) override {
        if (json.empty() || json.size() > collector::kMaxConfigBytes) return false;
        Preferences prefs;
        if (!prefs.begin("th_config", false)) return false;
        const size_t written = prefs.putBytes("config", json.data(), json.size());
        prefs.end();
        return written == json.size();
    }
};
