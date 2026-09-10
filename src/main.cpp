#include <Arduino.h>
#include <DHT.h>
#include <PubSubClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_partition.h>
#include <memory>
#include <device_config.h>
#include <device_info.h>
#include "preferences_config_storage.h"
#include "model.h"
#include "utils.h"

namespace {
constexpr uint32_t kConfigWindowMs = 5000;
constexpr uint32_t kWifiRetryMs = 10000;
constexpr uint32_t kMqttRetryMs = 10000;
constexpr uint32_t kExpectedFlashSize = 0x400000;
constexpr uint32_t kOtaSlotSize = 0x180000;
collector::DeviceConfig config;
PreferencesConfigStorage configStorage;
collector::ConfigManager configManager(configStorage);
std::unique_ptr<DHT> dht;
WiFiClientSecure mqttTransport;
PubSubClient mqttClient(mqttTransport);
std::string dataTopic;
std::string statusTopic;
std::string infoTopic;
collector::InfoReportSchedule infoReport;
uint32_t lastWifiAttempt = 0;
uint32_t lastMqttAttempt = 0;
uint32_t lastCollection = 0;
uint32_t lastStatus = 0;
bool wifiWasConnected = false;
bool fatalStartupError = false;

bool checkPartition(esp_partition_type_t type, esp_partition_subtype_t subtype,
                    const char *label, uint32_t offset, uint32_t size) {
    const auto *partition = esp_partition_find_first(type, subtype, label);
    if (!partition || partition->address != offset || partition->size != size) {
        Serial.printf("Partition mismatch: %s. Upload the complete v2 image via USB.\n", label);
        return false;
    }
    return true;
}

bool checkFlashLayout() {
    Serial.printf("Flash: %lu bytes; app slot: %lu bytes\n",
                  static_cast<unsigned long>(ESP.getFlashChipSize()),
                  static_cast<unsigned long>(kOtaSlotSize));
    return ESP.getFlashChipSize() >= kExpectedFlashSize &&
        checkPartition(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS,
                       "nvs", 0x9000, 0x5000) &&
        checkPartition(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA,
                       "otadata", 0xe000, 0x2000) &&
        checkPartition(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0,
                       "ota_0", 0x10000, kOtaSlotSize) &&
        checkPartition(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1,
                       "ota_1", 0x190000, kOtaSlotSize);
}

void restartDevice() {
    Serial.flush();
    delay(200);
    ESP.restart();
}

void printConfigHelp() {
    Serial.println("CONFIG_MODE: send one complete JSON line (max 2048 bytes).");
    Serial.println("Commands: show (secrets hidden), help, reboot. Save success reboots.");
}

// Existing devices accept only the literal 'config' during this boot window.
bool configRequestedAtBoot() {
    Serial.println("Send 'config' + newline within 5 seconds to edit configuration.");
    collector::ConfigLineReader reader;
    std::string line;
    const uint32_t start = millis();
    while (millis() - start < kConfigWindowMs) {
        for (unsigned i = 0; i < 128 && Serial.available(); ++i) {
            if (reader.push(static_cast<char>(Serial.read()), line) == collector::LineResult::Ready &&
                line == "config") return true;
        }
        delay(1);
    }
    return false;
}

void runConfigConsole() {
    printConfigHelp();
    collector::ConfigLineReader reader;
    std::string line;
    for (;;) {
        for (unsigned i = 0; i < 128 && Serial.available(); ++i) {
            const auto result = reader.push(static_cast<char>(Serial.read()), line);
            if (result == collector::LineResult::TooLong) {
                Serial.println("CONFIG_ERROR: input too long; entire line discarded");
                continue;
            }
            if (result != collector::LineResult::Ready || line.empty()) continue;
            if (line == "help" || line == "config") {
                printConfigHelp();
            } else if (line == "reboot") {
                restartDevice();
            } else if (line == "show") {
                collector::DeviceConfig stored;
                std::string error;
                if (configManager.load(stored, error) == collector::LoadStatus::Loaded)
                    Serial.println(collector::serializeConfig(stored, true).c_str());
                else Serial.printf("CONFIG_ERROR: %s\n", error.c_str());
            } else {
                std::string error;
                if (configManager.save(line, error)) {
                    Serial.println("CONFIG_SAVED: verified; restarting");
                    restartDevice();
                } else Serial.printf("CONFIG_ERROR: %s\n", error.c_str());
            }
            line.clear();
        }
        delay(1);
    }
}

void beginWifiAttempt() {
    lastWifiAttempt = millis();
    WiFi.begin(config.wifiSsid.c_str(), config.wifiPassword.c_str());
    Serial.println("Connecting Wi-Fi...");
}

void publishDeviceInfo(uint32_t now) {
    if (!mqttClient.connected() || WiFi.status() != WL_CONNECTED || !infoReport.due(now)) return;
    collector::DeviceSnapshot snapshot;
    snapshot.timestamp = TimeHelper::now().timestamp();
    snapshot.uptimeMs = now;
    snapshot.chipModel = ESP.getChipModel();
    snapshot.chipRevision = ESP.getChipRevision();
    snapshot.chipCores = ESP.getChipCores();
    snapshot.cpuFrequencyMhz = getCpuFrequencyMhz();
    snapshot.flashSizeBytes = ESP.getFlashChipSize();
    snapshot.flashSpeedHz = ESP.getFlashChipSpeed();
    snapshot.heapSizeBytes = ESP.getHeapSize();
    snapshot.freeHeapBytes = ESP.getFreeHeap();
    snapshot.firmwareSizeBytes = ESP.getSketchSize();
    snapshot.sdkVersion = ESP.getSdkVersion();
    snapshot.stationMac = WiFi.macAddress().c_str();
    snapshot.ssid = WiFi.SSID().c_str();
    snapshot.bssid = WiFi.BSSIDstr().c_str();
    snapshot.ip = WiFi.localIP().toString().c_str();
    snapshot.gateway = WiFi.gatewayIP().toString().c_str();
    snapshot.subnet = WiFi.subnetMask().toString().c_str();
    snapshot.dns = WiFi.dnsIP().toString().c_str();
    snapshot.channel = WiFi.channel();
    snapshot.rssiDbm = WiFi.RSSI();
    const auto payload = collector::buildDeviceInfo(config, snapshot);
    const bool success = collector::infoFitsMqttBuffer(infoTopic, payload) &&
        mqttClient.publish(infoTopic.c_str(), payload.c_str(), false);
    infoReport.attempted(now, success);
    Serial.println(success ? "Device info published" : "Device info publish failed; retry in 5s");
}

void connectMqtt() {
    lastMqttAttempt = millis();
    bool connected;
    if (config.mqttUser.empty() && config.mqttPassword.empty())
        connected = mqttClient.connect(config.deviceKey.c_str());
    else connected = mqttClient.connect(config.deviceKey.c_str(), config.mqttUser.c_str(),
                                        config.mqttPassword.c_str());
    if (connected) {
        Serial.println("MQTT connected");
        infoReport.connected(millis());
        publishDeviceInfo(millis());
    } else Serial.printf("MQTT connection failed: %d\n", mqttClient.state());
}

void publishMeasurements(uint32_t now) {
    if (now - lastStatus >= config.statusIntervalMs) {
        lastStatus = now;
        char payload[256];
        buildDeviceStatusPayloadJson(payload, TimeHelper::now().timestamp(), config.deviceKey.c_str(), sizeof(payload));
        if (!mqttClient.publish(statusTopic.c_str(), payload)) Serial.println("Status publish failed");
    }
    if (now - lastCollection < config.collectIntervalMs) return;
    lastCollection = now;
    TempHumData sample{};
    sample.humidity = dht->readHumidity();
    sample.temperature = dht->readTemperature();
    if (isnan(sample.humidity) || isnan(sample.temperature)) {
        Serial.println("DHT read failed");
        return;
    }
    sample.heatIndex = dht->computeHeatIndex(sample.temperature, sample.humidity, false);
    sample.valid = true;
    TempHumPayload data{config.deviceKey.c_str(), static_cast<int>(TimeHelper::now().timestamp()), sample};
    char payload[512];
    buildTempHumPayloadJson(data, data.ts, payload, sizeof(payload));
    if (!mqttClient.publish(dataTopic.c_str(), payload)) Serial.println("Data publish failed");
}
} // namespace

void setup() {
    Serial.begin(115200);
    delay(1000);
    Serial.println("TH-Collector v2: NVS configuration, CORE 4MiB A/B layout");
    if (!checkFlashLayout()) {
        Serial.println("Startup stopped: Flash capacity or partition layout is incompatible.");
        fatalStartupError = true;
        return;
    }
    std::string error;
    const auto loaded = configManager.load(config, error);
    if (loaded != collector::LoadStatus::Loaded) {
        Serial.printf("Configuration unavailable: %s\n", error.c_str());
        runConfigConsole();
    } else if (configRequestedAtBoot()) {
        runConfigConsole();
    }
    const std::string prefix = "/sys/" + config.productKey + "/" + config.deviceKey;
    dataTopic = prefix + "/uplink/data";
    statusTopic = prefix + "/uplink/status";
    infoTopic = collector::deviceInfoTopic(config);
    dht.reset(new DHT(static_cast<uint8_t>(config.dhtGpio), static_cast<uint8_t>(config.dhtType)));
    dht->begin();
    lastCollection = millis();
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    // Preserve v1 transport behavior in this configuration-only change.
    // Configure CA validation before production OTA; this is NOT secure OTA.
    mqttTransport.setInsecure();
    mqttClient.setServer(config.mqttHost.c_str(), static_cast<uint16_t>(config.mqttPort));
    mqttClient.setSocketTimeout(5);
    if (!mqttClient.setBufferSize(collector::kMqttBufferBytes)) {
        Serial.println("Startup stopped: MQTT buffer allocation failed");
        fatalStartupError = true;
        return;
    }
    configTime(8 * 3600, 0, "ntp.aliyun.com", "ntp1.aliyun.com");
    beginWifiAttempt();
}

void loop() {
    if (fatalStartupError) {
        delay(1000);
        return;
    }
    const uint32_t now = millis();
    if (WiFi.status() != WL_CONNECTED) {
        if (wifiWasConnected) {
            wifiWasConnected = false;
            mqttClient.disconnect();
        }
        if (now - lastWifiAttempt >= kWifiRetryMs) beginWifiAttempt();
        delay(10);
        return;
    }
    if (!wifiWasConnected) {
        wifiWasConnected = true;
        Serial.printf("Wi-Fi connected, RSSI: %d\n", WiFi.RSSI());
        lastMqttAttempt = now - kMqttRetryMs;
    }
    if (!mqttClient.connected()) {
        if (now - lastMqttAttempt >= kMqttRetryMs) connectMqtt();
        delay(10);
        return;
    }
    mqttClient.loop();
    publishDeviceInfo(millis());
    publishMeasurements(millis());
    delay(10);
}
