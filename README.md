# TH-Collector

温湿度采集器。

## 项目说明

1. 使用 ESP32-C3 + DHT11 实现温湿度数据采集。
2. 程序连接 WiFi 后，将温湿度数据传输至 MQTT 服务器。
3. 设备身份、硬件名称、版本号、DHT11 GPIO、采集间隔、上传字段名、WiFi、MQTT 等参数通过串口写入配置。

## 串口配置协议

串口参数：`115200`，通信格式：JSON Lines，每条命令以换行符结束。

### 扫描设备

请求：

```json
{"cmd":"hello"}
```

也兼容纯文本：

```text
hello
```

响应：

```json
{"status":"ok"}
```

### 读取配置

请求：

```json
{"cmd":"get_config"}
```

响应示例：

```json
{
  "status": "ok",
  "cmd": "get_config",
  "configured": true,
  "config": {
    "product_key": "pk_demo",
    "device_key": "dk_001",
    "device_role": "standalone",
    "device": {
      "name": "ESP32-C3 TH Collector",
      "version": "1.0.0",
      "chip": "ESP32-C3",
      "mac": "A0:B7:65:12:34:56",
      "flash": 4194304
    },
    "sensor": {
      "type": "dht11",
      "pin": 2,
      "collect_interval_ms": 5000,
      "data_keys": {
        "temperature": "t",
        "humidity": "h",
        "heat_index": "p_t"
      }
    },
    "wifi": {
      "ssid": "HomeWiFi",
      "password": "password"
    },
    "mqtt": {
      "host": "192.168.1.10",
      "port": 1883,
      "user": "iot",
      "password": "secret"
    },
    "espnow": {
      "master_mac": "",
      "fixed_channel": 6
    }
  }
}
```

### 写入配置

请求：

```json
{
  "cmd": "set_config",
  "config": {
    "product_key": "pk_demo",
    "device_key": "dk_001",
    "device_role": "standalone",
    "device": {
      "name": "ESP32-C3 TH Collector",
      "version": "1.0.0"
    },
    "sensor": {
      "type": "dht11",
      "pin": 2,
      "collect_interval_ms": 5000,
      "data_keys": {
        "temperature": "t",
        "humidity": "h",
        "heat_index": "p_t"
      }
    },
    "wifi": {
      "ssid": "HomeWiFi",
      "password": "password"
    },
    "mqtt": {
      "host": "192.168.1.10",
      "port": 1883,
      "user": "iot",
      "password": "secret"
    }
  }
}
```

也兼容：`write_config`。默认写入 NVS 后重启；如需不重启，可增加 `"restart":false`。

写入成功响应示例：

```json
{"status":"ok","cmd":"set_config","configured":true,"restart":true}
```

### 字段说明

- `device_key` 是设备唯一标识，MQTT client id 和上报 payload 的 `key` 都使用它。
- `device.name` 和 `device.version` 通过配置写入。
- `device.chip`、`device.mac`、`device.flash` 由设备运行时读取，只在 `get_config` 返回。
- `sensor.type` 当前固定为 `dht11`。
- `sensor.pin` 是 DHT11 数据引脚，默认 `2`，即 `GPIO2`。
- `sensor.collect_interval_ms` 是采集间隔，默认 `5000`。
- `sensor.data_keys.temperature`、`sensor.data_keys.humidity`、`sensor.data_keys.heat_index` 控制上传 `data` 中的字段名，默认分别为 `t`、`h`、`p_t`。
- 不再使用 `device_id`、`mqtt_topic_prefix`、`type`、`usb`、`firmware`、`hardware` 字段。
