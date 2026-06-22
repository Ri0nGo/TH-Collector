#include <Arduino.h>
#include <DHT.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <time.h>
#include "model.h"
#include "utils.h"

#define DHTTYPE DHT11 // 使用DHT11传感器
const unsigned long CHECK_INTERVAL = 5000; // 5秒检测一次WiFi状态
const unsigned long STATUS_PUBLISH_INTERVAL = 3000;
const unsigned long RECONNECT_MQTT_INTERVAL = 10000;

IPAddress primaryDNS(233, 5, 5, 5);         // 主DNS
IPAddress secondaryDNS(114, 114, 114, 114); // 备用DNS

// DHT pin is loaded from NVS, so the sensor is created after config load.
DHT *dht = nullptr;

// mqtt client
WiFiClientSecure espClient;
PubSubClient mqttClient(espClient);
Preferences preferences;
DeviceConfig config;
String serialLine;

void initializeDhtSensor();

unsigned long lastWiFiConnTime = 0;
unsigned long lastMQTTConnTime = 0;
unsigned long lastSensorRead = 0;
unsigned long lastPublishStatusTime = 0;

DeviceConfig defaultConfig()
{
  DeviceConfig c;
  c.productKey = "";
  c.deviceKey = "";
  c.deviceRole = "standalone";
  c.deviceName = "";
  c.deviceVersion = "";
  c.sensorType = "dht11";
  c.sensorPin = 2;
  c.sensorCollectIntervalMs = 5000;
  c.temperatureKey = "t";
  c.humidityKey = "h";
  c.heatIndexKey = "p_t";
  c.wifiSsid = "";
  c.wifiPassword = "";
  c.mqttHost = "";
  c.mqttPort = 1883;
  c.mqttUser = "";
  c.mqttPassword = "";
  c.espnowMasterMac = "";
  c.espnowFixedChannel = 0;
  return c;
}

bool isStandaloneRole(const DeviceConfig &c)
{
  return c.deviceRole == "standalone";
}

bool isStandaloneRole()
{
  return isStandaloneRole(config);
}

bool isConfigReady(const DeviceConfig &c)
{
  if (c.productKey.length() == 0 ||
      c.deviceKey.length() == 0 ||
      c.deviceRole.length() == 0)
  {
    return false;
  }

  if (c.espnowFixedChannel < 0 || c.espnowFixedChannel > 13)
  {
    return false;
  }

  if (c.sensorType != "dht11" ||
      c.sensorPin < 0 ||
      c.sensorCollectIntervalMs == 0 ||
      c.temperatureKey.length() == 0 ||
      c.humidityKey.length() == 0 ||
      c.heatIndexKey.length() == 0)
  {
    return false;
  }

  if (c.deviceRole == "standalone")
  {
    return c.wifiSsid.length() > 0 &&
           c.mqttHost.length() > 0 &&
           c.mqttPort > 0;
  }

  if (c.deviceRole == "espnow_slave")
  {
    return c.espnowMasterMac.length() > 0;
  }

  return false;
}

bool isConfigReady()
{
  return isConfigReady(config);
}

void loadConfig()
{
  DeviceConfig defaults = defaultConfig();
  preferences.begin("thcfg", true);
  config.productKey = preferences.getString("product_key", defaults.productKey);
  config.deviceKey = preferences.getString("device_key", defaults.deviceKey);
  config.deviceRole = preferences.getString("role", defaults.deviceRole);
  config.deviceName = preferences.getString("device_name", defaults.deviceName);
  config.deviceVersion = preferences.getString("device_version", defaults.deviceVersion);
  config.sensorType = preferences.getString("sensor_type", defaults.sensorType);
  config.sensorPin = preferences.getInt("sensor_pin", defaults.sensorPin);
  config.sensorCollectIntervalMs = preferences.getULong("sensor_collect_ms", defaults.sensorCollectIntervalMs);
  config.temperatureKey = preferences.getString("sensor_key_t", defaults.temperatureKey);
  config.humidityKey = preferences.getString("sensor_key_h", defaults.humidityKey);
  config.heatIndexKey = preferences.getString("sensor_key_pt", defaults.heatIndexKey);
  config.wifiSsid = preferences.getString("wifi_ssid", defaults.wifiSsid);
  config.wifiPassword = preferences.getString("wifi_pass", defaults.wifiPassword);
  config.mqttHost = preferences.getString("mqtt_host", defaults.mqttHost);
  config.mqttPort = preferences.getInt("mqtt_port", defaults.mqttPort);
  config.mqttUser = preferences.getString("mqtt_user", defaults.mqttUser);
  config.mqttPassword = preferences.getString("mqtt_pass", defaults.mqttPassword);
  config.espnowMasterMac = preferences.getString("espnow_master_mac", defaults.espnowMasterMac);
  config.espnowFixedChannel = preferences.getInt("espnow_fixed_ch", defaults.espnowFixedChannel);
  preferences.end();
}

void saveConfig(const DeviceConfig &c)
{
  preferences.begin("thcfg", false);
  preferences.putString("product_key", c.productKey);
  preferences.putString("device_key", c.deviceKey);
  preferences.putString("role", c.deviceRole);
  preferences.putString("device_name", c.deviceName);
  preferences.putString("device_version", c.deviceVersion);
  preferences.putString("sensor_type", c.sensorType);
  preferences.putInt("sensor_pin", c.sensorPin);
  preferences.putULong("sensor_collect_ms", c.sensorCollectIntervalMs);
  preferences.putString("sensor_key_t", c.temperatureKey);
  preferences.putString("sensor_key_h", c.humidityKey);
  preferences.putString("sensor_key_pt", c.heatIndexKey);
  preferences.putString("wifi_ssid", c.wifiSsid);
  preferences.putString("wifi_pass", c.wifiPassword);
  preferences.putString("mqtt_host", c.mqttHost);
  preferences.putInt("mqtt_port", c.mqttPort);
  preferences.putString("mqtt_user", c.mqttUser);
  preferences.putString("mqtt_pass", c.mqttPassword);
  preferences.putString("espnow_master_mac", c.espnowMasterMac);
  preferences.putInt("espnow_fixed_ch", c.espnowFixedChannel);
  preferences.end();
}

String topicPath(const char *suffix)
{
  String topic = "/sys/";
  topic += config.productKey;
  topic += "/";
  topic += config.deviceKey;
  topic += "/";
  topic += suffix;
  return topic;
}

void writeConfigJson(JsonObject target, const DeviceConfig &c)
{
  target["product_key"] = c.productKey;
  target["device_key"] = c.deviceKey;
  target["device_role"] = c.deviceRole;

  JsonObject device = target["device"].to<JsonObject>();
  device["name"] = c.deviceName;
  device["version"] = c.deviceVersion;
  device["chip"] = ESP.getChipModel();
  device["mac"] = WiFi.macAddress();
  device["flash"] = ESP.getFlashChipSize();

  JsonObject sensor = target["sensor"].to<JsonObject>();
  sensor["type"] = c.sensorType;
  sensor["pin"] = c.sensorPin;
  sensor["collect_interval_ms"] = c.sensorCollectIntervalMs;
  JsonObject dataKeys = sensor["data_keys"].to<JsonObject>();
  dataKeys["temperature"] = c.temperatureKey;
  dataKeys["humidity"] = c.humidityKey;
  dataKeys["heat_index"] = c.heatIndexKey;

  JsonObject wifi = target["wifi"].to<JsonObject>();
  wifi["ssid"] = c.wifiSsid;
  wifi["password"] = c.wifiPassword;

  JsonObject mqtt = target["mqtt"].to<JsonObject>();
  mqtt["host"] = c.mqttHost;
  mqtt["port"] = c.mqttPort;
  mqtt["user"] = c.mqttUser;
  mqtt["password"] = c.mqttPassword;

  JsonObject espnow = target["espnow"].to<JsonObject>();
  espnow["master_mac"] = c.espnowMasterMac;
  espnow["fixed_channel"] = c.espnowFixedChannel;
}

void sendJson(JsonDocument &doc)
{
  serializeJson(doc, Serial);
  Serial.println();
}

void sendError(const char *cmd, const char *message)
{
  JsonDocument doc;
  doc["status"] = "error";
  doc["cmd"] = cmd;
  doc["error"] = message;
  sendJson(doc);
}

void sendHello()
{
  JsonDocument doc;
  doc["status"] = "ok";
  sendJson(doc);
}

void sendCurrentConfig(const char *cmd)
{
  JsonDocument doc;
  doc["status"] = "ok";
  doc["cmd"] = cmd;
  doc["configured"] = isConfigReady();
  JsonObject cfg = doc["config"].to<JsonObject>();
  writeConfigJson(cfg, config);
  sendJson(doc);
}

bool applyConfigJson(JsonObjectConst source, DeviceConfig &target)
{
  if (source["product_key"].is<const char *>())
    target.productKey = source["product_key"].as<String>();
  if (source["device_key"].is<const char *>())
    target.deviceKey = source["device_key"].as<String>();
  if (source["device_role"].is<const char *>())
    target.deviceRole = source["device_role"].as<String>();

  JsonObjectConst device = source["device"].as<JsonObjectConst>();
  if (device["name"].is<const char *>())
    target.deviceName = device["name"].as<String>();
  if (device["version"].is<const char *>())
    target.deviceVersion = device["version"].as<String>();

  JsonObjectConst sensor = source["sensor"].as<JsonObjectConst>();
  if (sensor["type"].is<const char *>())
    target.sensorType = sensor["type"].as<String>();
  if (sensor["pin"].is<int>())
    target.sensorPin = sensor["pin"].as<int>();
  if (!sensor["collect_interval_ms"].isNull())
    target.sensorCollectIntervalMs = sensor["collect_interval_ms"].as<unsigned long>();
  JsonObjectConst dataKeys = sensor["data_keys"].as<JsonObjectConst>();
  if (dataKeys["temperature"].is<const char *>())
    target.temperatureKey = dataKeys["temperature"].as<String>();
  if (dataKeys["humidity"].is<const char *>())
    target.humidityKey = dataKeys["humidity"].as<String>();
  if (dataKeys["heat_index"].is<const char *>())
    target.heatIndexKey = dataKeys["heat_index"].as<String>();

  JsonObjectConst wifi = source["wifi"].as<JsonObjectConst>();
  if (wifi["ssid"].is<const char *>())
    target.wifiSsid = wifi["ssid"].as<String>();
  if (wifi["password"].is<const char *>())
    target.wifiPassword = wifi["password"].as<String>();

  JsonObjectConst mqtt = source["mqtt"].as<JsonObjectConst>();
  if (mqtt["host"].is<const char *>())
    target.mqttHost = mqtt["host"].as<String>();
  if (mqtt["port"].is<int>())
    target.mqttPort = mqtt["port"].as<int>();
  if (mqtt["user"].is<const char *>())
    target.mqttUser = mqtt["user"].as<String>();
  if (mqtt["password"].is<const char *>())
    target.mqttPassword = mqtt["password"].as<String>();

  JsonObjectConst espnow = source["espnow"].as<JsonObjectConst>();
  if (espnow["master_mac"].is<const char *>())
    target.espnowMasterMac = espnow["master_mac"].as<String>();
  if (espnow["fixed_channel"].is<int>())
    target.espnowFixedChannel = espnow["fixed_channel"].as<int>();

  return isConfigReady(target);
}

void handleSerialCommand(const String &line)
{
  if (line == "hello")
  {
    sendHello();
    return;
  }

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, line);
  if (err)
  {
    sendError("unknown", "invalid json");
    return;
  }

  const char *cmd = doc["cmd"] | "";
  if (strcmp(cmd, "hello") == 0)
  {
    sendHello();
    return;
  }

  if (strcmp(cmd, "get_config") == 0)
  {
    sendCurrentConfig(cmd);
    return;
  }

  if (strcmp(cmd, "set_config") == 0 || strcmp(cmd, "write_config") == 0)
  {
    JsonObjectConst cfg = doc["config"].as<JsonObjectConst>();
    if (cfg.isNull())
    {
      sendError(cmd, "missing config");
      return;
    }

    DeviceConfig next = config;
    if (!applyConfigJson(cfg, next))
    {
      sendError(cmd, "invalid config");
      return;
    }

    saveConfig(next);
    config = next;
    if (isConfigReady() && isStandaloneRole())
    {
      mqttClient.setServer(config.mqttHost.c_str(), config.mqttPort);
    }

    bool shouldRestart = doc["restart"] | true;
    JsonDocument res;
    res["status"] = "ok";
    res["cmd"] = cmd;
    res["configured"] = isConfigReady();
    res["restart"] = shouldRestart;
    sendJson(res);

    if (shouldRestart)
    {
      delay(300);
      ESP.restart();
    }
    else
    {
      if (dht != nullptr)
      {
        delete dht;
        dht = nullptr;
      }
      initializeDhtSensor();
      mqttClient.disconnect();
      WiFi.disconnect();
      lastWiFiConnTime = 0;
      lastMQTTConnTime = 0;
    }
    return;
  }

  sendError(cmd, "unknown cmd");
}

void processSerialCommands()
{
  while (Serial.available() > 0)
  {
    char ch = Serial.read();
    if (ch == '\r')
    {
      continue;
    }
    if (ch == '\n')
    {
      serialLine.trim();
      if (serialLine.length() > 0)
      {
        handleSerialCommand(serialLine);
      }
      serialLine = "";
      continue;
    }

    if (serialLine.length() < 1024)
    {
      serialLine += ch;
    }
  }
}

TempHumData collectTempHumData()
{
  TempHumData data;
  data.valid = false;

  if (dht == nullptr)
  {
    Serial.println("DHT sensor is not initialized");
    return data;
  }

  float humidity = dht->readHumidity();
  float temperature = dht->readTemperature();

  if (isnan(humidity) || isnan(temperature))
  {
    Serial.println("无法从DHT传感器读取数据！");
    return data;
  }

  data.humidity = humidity;
  data.temperature = temperature;
  data.heatIndex = dht->computeHeatIndex(temperature, humidity, false);
  data.valid = true;

  return data;
}

void initializeDhtSensor()
{
  if (dht != nullptr)
  {
    delete dht;
    dht = nullptr;
  }

  dht = new DHT(config.sensorPin, DHTTYPE);
  dht->begin();
}

// 连接WiFi
OperationResult connectWiFi()
{
  if (!isConfigReady() || !isStandaloneRole())
  {
    return {RES_FAIL, "device is not configured"};
  }

  Serial.println("\nstart to connnect WiFi");
  Serial.printf("SSID: %s\n", config.wifiSsid.c_str());
  Serial.printf("MAC: %s\n", WiFi.macAddress().c_str());
  delay(100);

  lastWiFiConnTime = millis();
  WiFi.begin(config.wifiSsid.c_str(), config.wifiPassword.c_str());

  Serial.print("  connecting");
  unsigned long startTime = millis();
  int timeout = 5000;

  // 添加超时机制
  while (WiFi.status() != WL_CONNECTED)
  {
    processSerialCommands();
    delay(500);
    Serial.print(".");

    // 检查超时
    if (millis() - startTime > timeout)
    {
      return {RES_FAIL, "connect wifi timeout"};
    }
  }
  Serial.println();
  return {RES_OK, "success"};
}

void printWifiInfo()
{
  Serial.printf("  SSID: %s\n", WiFi.SSID().c_str());
  Serial.printf("  IP地址: %s\n", WiFi.localIP().toString().c_str());
  Serial.printf("  信号强度: %d dBm\n", WiFi.RSSI());
  Serial.printf("  子网掩码: %s\n", WiFi.subnetMask().toString().c_str());
  Serial.printf("  网关: %s\n", WiFi.gatewayIP().toString().c_str());
  Serial.println();
}

// WiFi重新连接
OperationResult reconnectWiFi()
{
  WiFi.disconnect();
  return connectWiFi();
}

// 连接MQTT服务器
OperationResult connectMQTT()
{
  if (!isConfigReady() || !isStandaloneRole())
  {
    return {RES_FAIL, "device is not configured"};
  }

  Serial.println("\nconnect to mqtt");
  Serial.print(config.mqttHost);
  Serial.print(":");
  Serial.println(config.mqttPort);
  Serial.printf("client id: %s\n", config.deviceKey.c_str());

  // 连接成功，直接返回
  const char *mqttUser = config.mqttUser.length() > 0 ? config.mqttUser.c_str() : nullptr;
  const char *mqttPassword = config.mqttPassword.length() > 0 ? config.mqttPassword.c_str() : nullptr;
  if (mqttClient.connect(config.deviceKey.c_str(), mqttUser, mqttPassword))
  {
    return {RES_OK, "MQTT connected"};
  }

  // 连接失败
  int state = mqttClient.state();
  int code = RES_FAIL;
  const char *msg;

  switch (state)
  {
  case -4:
    msg = "连接超时";
    code = RES_TIMEOUT;
    break;
  case -3:
    msg = "连接丢失";
    break;
  case -2:
    msg = "连接失败";
    break;
  case -1:
    msg = "连接被拒绝";
    break;
  case 1:
    msg = "不支持的协议版本";
    break;
  case 2:
    msg = "客户端标识符被拒绝";
    break;
  case 3:
    msg = "服务器不可用";
    break;
  case 4:
    msg = "用户名或密码错误";
    break;
  case 5:
    msg = "未授权";
    break;
  default:
    msg = "未知错误";
    break;
  }

  lastMQTTConnTime = millis();

  Serial.println();

  return {code, msg};
}

void initializeEsp32Device()
{
  if (!isConfigReady() || !isStandaloneRole())
  {
    Serial.println("device is not configured, waiting for serial config");
    return;
  }

  OperationResult r;

  r = connectWiFi();
  if (r.code != RES_OK)
  {
    Serial.printf("connect wifi failed, code: %d, err: %s\n", r.code, r.msg);
    return;
  }
  Serial.println("wifi connect successfully");

  printWifiInfo();

  r = connectMQTT();
  if (r.code != RES_OK)
  {
    Serial.printf("connect mqtt failed, code: %d, err: %s\n", r.code, r.msg);
    return;
  }
  Serial.println("MQTT connected successfully");
}

void parseDomainName()
{
  IPAddress ip;
  if (WiFi.hostByName("rion.top", ip))
  {
    Serial.print("IP: ");
    Serial.println(ip);
  }
  else
  {
    Serial.println("DNS Failed");
  }
}

bool isWifiConnected()
{
  return WiFi.status() == WL_CONNECTED;
}

bool isMQTTConneced()
{
  return mqttClient.connected();
}

void setup()
{
  // 初始化串口
  Serial.begin(115200);
  delay(1000);

  Serial.println("🔧 ESP32 DHT11 temperature and humidity collect program.");
  Serial.println("===============================");

  loadConfig();
  Serial.printf("config status: %s\n", isConfigReady() ? "configured" : "pending");

  // 初始化DHT传感器
  Serial.printf("init DHT11 sensor, GPIO: %d\n", config.sensorPin);
  initializeDhtSensor();
  delay(2000); // 给传感器初始化时间

  // 初始化wifi和mqtt
  WiFi.mode(WIFI_STA);
  WiFi.config(INADDR_NONE, INADDR_NONE, INADDR_NONE, primaryDNS, secondaryDNS);

  espClient.setInsecure();
  mqttClient.setSocketTimeout(3);
  if (isConfigReady() && isStandaloneRole())
  {
    mqttClient.setServer(config.mqttHost.c_str(), config.mqttPort);
    lastWiFiConnTime = millis() - CHECK_INTERVAL - 1;
    lastMQTTConnTime = millis() - RECONNECT_MQTT_INTERVAL - 1;
  }

  if (!isConfigReady())
  {
    Serial.println("device is not configured, waiting for serial config");
  }

  // 初始化时区
  configTime(8 * 3600, 0,
             "ntp.aliyun.com",
             "ntp1.aliyun.com");

  // parseDomainName();
}

void loop()
{
  processSerialCommands();

  unsigned long currentTime = millis();

  if (!isConfigReady())
  {
    delay(100);
    return;
  }

  if (!isStandaloneRole())
  {
    delay(500);
    return;
  }

  // 检查WiFi状态
  // 如果WiFi断开，尝试重连
  if (!isWifiConnected() && currentTime - lastWiFiConnTime > CHECK_INTERVAL)
  {
    Serial.println("try to reconnect WiFi...");
    OperationResult r = reconnectWiFi();
    Serial.printf("reconnect wifi result, code: %d, msg: %s\n", r.code, r.msg);
  }

  // wifi连接，mqtt没连接, 且超过了重连间隔
  if (isWifiConnected() && !isMQTTConneced() && currentTime - lastMQTTConnTime > RECONNECT_MQTT_INTERVAL)
  {
    Serial.println("try to connect MQTT...");
    OperationResult res = connectMQTT();
    Serial.printf("wifi connected, reconnect mqtt result, code: %d, msg: %s\n", res.code, res.msg);
    return;
  }

  if (!isWifiConnected() || !isMQTTConneced())
  {
    Serial.printf("wifi or mqtt disconnected, wifi status: %d, mqtt status: %d\n",
                  isWifiConnected(), isMQTTConneced());
    delay(1000);
    return;
  }

  mqttClient.loop(); // 保持 MQTT 心跳

  if (isWifiConnected() && isMQTTConneced() && currentTime - lastPublishStatusTime > STATUS_PUBLISH_INTERVAL)
  {
    lastPublishStatusTime = currentTime;

    char jsonBuffer[128];
    buildDeviceStatusPayloadJson(jsonBuffer, TimeHelper::now().timestamp(), config.deviceKey.c_str(), sizeof(jsonBuffer));
    String topic = topicPath("uplink/status");
    mqttClient.publish(topic.c_str(), jsonBuffer);
    Serial.println(jsonBuffer);
  }

  // 采集温湿度数据
  if (currentTime - lastSensorRead > config.sensorCollectIntervalMs)
  {
    lastSensorRead = currentTime;
    // Serial.printf("start collect data, currentTime: %d, lastSensorRead: %d\n", currentTime, lastSensorRead);
    TempHumData sensorData = collectTempHumData();
    if (sensorData.valid && isWifiConnected() && isMQTTConneced())
    {
      TempHumPayload payload = {config.deviceKey.c_str(), TimeHelper::now().timestamp(), sensorData};
      char jsonBuffer[512];
      buildTempHumPayloadJson(payload, TimeHelper::now().timestamp(), config, jsonBuffer, sizeof(jsonBuffer));
      String topic = topicPath("uplink/data");
      mqttClient.publish(topic.c_str(), jsonBuffer);
      Serial.println(jsonBuffer);
    }
  }

  delay(500); // 短延迟，避免阻塞
}
