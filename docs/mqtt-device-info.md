# MQTT 连接后设备信息上报

每次 MQTT 连接成功（首次连接、仅 MQTT 重连、Wi-Fi 恢复后的 MQTT 重连）立即向以下 Topic 发布一次：

```text
/sys/{product_identifier}/{device_key}/uplink/info
```

`product_identifier` 来自 NVS 的 `product_key`。QoS 0，retain=false。只在本次连接的本地 publish 返回失败时每 5 秒重试；返回成功后停止，下一次连接成功才重新上报。PubSubClient 返回成功表示本地发送成功，不表示后端已经持久化；本功能没有业务 ACK，也没有周期性 Wi-Fi 质量采样上报。

示例（硬件和网络数值仅作说明）：

以下使用 JSONC 在字段右侧添加说明；实际 MQTT 消息是无注释的标准 JSON。

```jsonc
{
  "schema_version": 1,                         // info 消息格式版本
  "key": "collector_001",                     // 设备标识，与 Topic 中的 device_key 一致
  "product_identifier": "th_collector",       // 产品标识，取自 NVS 的 product_key
  "ts": 1790000000,                           // 上报时间，UTC Unix 秒；未同步时为 0
  "time_synced": true,                        // 上报时系统时间是否有效
  "uptime_ms": 20000,                         // 本次启动以来的毫秒数，约 49.7 天回绕
  "config": {                                // 当前生效的配置，不包含 Wi-Fi/MQTT 密码
    "schema_version": 1,                     // NVS 配置格式版本，与 info 格式版本独立
    "product_key": "th_collector",           // 配置中的产品标识
    "device_key": "collector_001",           // 配置中的设备标识，也是 MQTT Client ID
    "wifi_ssid": "your_wifi",                // 配置的 Wi-Fi 网络名称
    "mqtt_host": "mqtt.example.com",         // MQTT 服务地址，不含协议和端口
    "mqtt_port": 8883,                       // MQTT 服务端口，当前使用 TLS 连接
    "mqtt_user": "collector_001",            // MQTT 登录用户名，允许为空
    "dht_gpio": 2,                           // DHT 传感器数据线连接的 GPIO 编号
    "dht_type": 11,                          // 传感器型号：11 表示 DHT11，22 表示 DHT22
    "collect_interval_ms": 5000,             // 温湿度采集及上报间隔，毫秒
    "status_interval_ms": 3000               // 在线心跳上报间隔，毫秒
  },
  "hardware": {                              // 硬件运行信息及固件构建配置
    "board_profile": "airm2m_core_esp32c3",    // 构建所用板型，不是自动识别出的品牌
    "chip_model": "ESP32-C3",                // 运行时读取的芯片型号
    "chip_revision": 4,                      // 芯片硬件修订号，不是固件版本
    "chip_cores": 1,                         // CPU 核心数量
    "cpu_frequency_mhz": 160,                // 当前 CPU 频率，MHz
    "flash_size_bytes": 4194304,             // Flash 容量，字节；此例为 4MiB
    "flash_speed_hz": 80000000,              // Flash 时钟频率，Hz；此例为 80MHz
    "heap_size_bytes": 300000,               // 运行时堆总大小，字节，不等于全部 SRAM
    "free_heap_bytes": 170000,               // 生成报告前的空闲堆大小，字节
    "firmware_size_bytes": 960000,           // 当前应用固件大小，字节，不是分区容量
    "partition_layout_id": "c3_4m_ab_v1",     // 固件约定的分区布局标识
    "sdk_version": "<运行时 ESP-IDF 版本>",   // 底层 ESP-IDF SDK 版本
    "station_mac": "AA:BB:CC:DD:EE:01"        // 设备 Wi-Fi Station 接口的 MAC 地址
  },
  "wifi": {                                  // 上报瞬间的 Wi-Fi 连接信息
    "ssid": "your_wifi",                     // 当前实际连接的网络名称
    "bssid": "AA:BB:CC:DD:EE:02",             // 当前接入点的 MAC，可区分同名 Wi-Fi 的 AP
    "ip": "192.168.1.10",                    // 设备当前 IPv4 地址
    "gateway": "192.168.1.1",                // 当前默认网关
    "subnet": "255.255.255.0",               // IPv4 子网掩码
    "dns": "192.168.1.1",                    // 当前首选 DNS 服务器
    "channel": 6,                            // 当前 Wi-Fi 信道
    "rssi_dbm": -65,                         // 接收信号强度，dBm；通常越接近 0 越强
    "signal_percent": 70                     // RSSI 线性估算的 0–100 信号值，不代表成功率
  }
}
```

- 配置采用明确字段白名单，完全排除 `wifi_password` 和 `mqtt_password`，不发送密码占位值。此消息不是可直接重新导入的完整 NVS 配置。
- `hardware.board_profile` 和 `partition_layout_id` 是固件构建配置，不是自动识别出的开发板品牌；芯片、Flash、堆内存和 MAC 等取自运行时接口。
- `heap_size_bytes` 是运行时堆大小，不等于芯片标称的全部 SRAM；`free_heap_bytes` 是生成报告前的瞬时空闲堆。Flash/固件大小单位是字节，CPU 频率为 MHz，Flash 时钟为 Hz。
- `ts` 为 UTC Unix 秒，NTP 尚未同步时为 0，`time_synced=false`；不会为了等时间同步而阻塞上报。`uptime_ms` 为 millis()，约 49.7 天回绕。
- Wi-Fi 信息来自当前连接；`rssi_dbm` 为信号强度。`signal_percent` 只是界面用线性估算：RSSI≤−100 为 0，≥−50 为 100，中间为 `2 × (RSSI + 100)`。它不是丢包率、网络吞吐或稳定性测量。
- 信息消息可能超过原来的 1024 字节 MQTT 缓冲区，本次统一调整为 4096 字节，并检查 payload + Topic + MQTT 头的预算；正常 data/status 消息格式和定时规则不变。

代码：`lib/device_info` 负责消息构建及重试时序，`src/main.cpp` 采集实际硬件信息并在主循环线程发布。不修改 Wi-Fi 连接、MQTT 认证或 NVS schema。

后端接入：本次只增加设备端发送。EdgeLink-API 当前仅订阅 data/status 时不会自动保存此消息；可先在 MQTT 客户端订阅 `/sys/+/+/uplink/info` 验收，后续再增加后端 info 订阅和存储。

测试：`python tests/run_tests.py` 覆盖密码排除、字段/单位、UTF-8 转义、未同步时间、最大字段报文容量、首次连接/重连/失败重试及计时回绕。实机需要验证连接成功后能收到消息、MQTT 重连再收到一次，以及断开/恢复 Wi-Fi 后数据和状态消息仍正常。
