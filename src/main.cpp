#include <Arduino.h>
#include <DHT.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <WiFiClientSecure.h>
#include <time.h>
#include "model.h"
#include "utils.h"

// 定义DHT11连接的引脚和类型
#define DHTPIN 2      // 数据引脚连接到数字引脚2
#define DHTTYPE DHT11 // 使用DHT11传感器
#define PRODUCT_KEY "xxx"
#define DEVICE_KEY "xxx"
#define TOPIC_PREFIX "/sys/" PRODUCT_KEY "/" DEVICE_KEY
#define TOPIC_DATA_PUBLISH TOPIC_PREFIX "/uplink/data"
#define TOPIC_STATUS_PUBLISH TOPIC_PREFIX "/uplink/status"

const unsigned long CHECK_INTERVAL = 5000; // 5秒检测一次WiFi状态
const unsigned long COLLECT_INTERVAL = 5000;
const unsigned long STATUS_PUBLISH_INTERVAL = 3000;
const unsigned long RECONNECT_MQTT_INTERVAL = 10000;

// Wi-Fi配置
const char *WIFI_SSID = "xxx";
const char *WIFI_PASSWORD = "xxx";
IPAddress primaryDNS(233, 5, 5, 5);         // 主DNS
IPAddress secondaryDNS(114, 114, 114, 114); // 备用DNS

// MQTT服务器信息
const char *MQTT_SERVER = "127.0.0.1"; // MQTT服务器地址
const int MQTT_PORT = 1234;            // MQTTS默认端口，请确认
const char *MQTT_USER = "admin";       // 用户名
const char *MQTT_PASSWORD = "xxxxxx";  // 密码

// 设备配置信息
const int DATA_INTERVAL = 15;  // 15秒推送一次温湿度数据
const int STATUS_INTERVAL = 3; // 3秒推送一次状态信息

// 初始化DHT传感器
DHT dht(DHTPIN, DHTTYPE);

// mqtt client
WiFiClientSecure espClient;
PubSubClient mqttClient(espClient);

unsigned long lastWiFiConnTime = 0;
unsigned long lastMQTTConnTime = 0;
unsigned long lastSensorRead = 0;
unsigned long lastPublishStatusTime = 0;

TempHumData collectTempHumData()
{
  TempHumData data;
  data.valid = false;

  float humidity = dht.readHumidity();
  float temperature = dht.readTemperature();

  if (isnan(humidity) || isnan(temperature))
  {
    Serial.println("无法从DHT传感器读取数据！");
    return data;
  }

  data.humidity = humidity;
  data.temperature = temperature;
  data.heatIndex = dht.computeHeatIndex(temperature, humidity, false);
  data.valid = true;

  return data;
}

// 连接WiFi
OperationResult connectWiFi()
{
  Serial.println("\nstart to connnect WiFi");
  Serial.printf("SSID: %s\n", WIFI_SSID);
  Serial.printf("MAC: %s\n", WiFi.macAddress().c_str());
  delay(100);

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  Serial.print("  connecting");
  unsigned long startTime = millis();
  int timeout = 5000;

  // 添加超时机制
  while (WiFi.status() != WL_CONNECTED)
  {
    delay(500);
    Serial.print(".");

    // 检查超时
    if (millis() - startTime > timeout)
    {
      return {RES_FAIL, "connect wifi timeout"};
    }
  }
  lastWiFiConnTime = millis();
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
  Serial.println("\nconnect to mqtt");
  Serial.print(MQTT_SERVER);
  Serial.print(":");
  Serial.println(MQTT_PORT);
  Serial.printf("client id: %s\n", DEVICE_KEY);

  // 连接成功，直接返回
  if (mqttClient.connect(DEVICE_KEY, MQTT_USER, MQTT_PASSWORD))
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

  // 初始化DHT传感器
  Serial.println("init DHT11 sensor");
  dht.begin();
  delay(2000); // 给传感器初始化时间

  // 初始化wifi和mqtt
  WiFi.mode(WIFI_STA);
  WiFi.config(INADDR_NONE, INADDR_NONE, INADDR_NONE, primaryDNS, secondaryDNS);

  espClient.setInsecure();
  mqttClient.setServer(MQTT_SERVER, MQTT_PORT);

  initializeEsp32Device();

  // 初始化时区
  configTime(8 * 3600, 0,
             "ntp.aliyun.com",
             "ntp1.aliyun.com");

  // parseDomainName();
}

void loop()
{
  unsigned long currentTime = millis();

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

    char jsonBuffer[64];
    buildDeviceStatusPayloadJson(jsonBuffer, TimeHelper::now().timestamp(), DEVICE_KEY, sizeof(jsonBuffer));
    mqttClient.publish(TOPIC_STATUS_PUBLISH, jsonBuffer);
    Serial.println(jsonBuffer);
  }

  // 采集温湿度数据
  if (currentTime - lastSensorRead > COLLECT_INTERVAL)
  {
    lastSensorRead = currentTime;
    // Serial.printf("start collect data, currentTime: %d, lastSensorRead: %d\n", currentTime, lastSensorRead);
    TempHumData sensorData = collectTempHumData();
    if (sensorData.valid && isWifiConnected() && isMQTTConneced())
    {
      TempHumPayload payload = {DEVICE_KEY, TimeHelper::now().timestamp(), sensorData};
      char jsonBuffer[256];
      buildTempHumPayloadJson(payload, TimeHelper::now().timestamp(), jsonBuffer, sizeof(jsonBuffer));
      mqttClient.publish(TOPIC_DATA_PUBLISH, jsonBuffer);
      Serial.println(jsonBuffer);
    }
  }

  delay(500); // 短延迟，避免阻塞
}