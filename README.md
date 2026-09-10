# TH-Collector
温湿度采集器

# 项目说明
1. 使用ESP32C3 + DHT11 实现温湿度数据采集
2. 程序连接WIFI后，将温湿度数据传输至MQTT服务器

## v2：设备配置与分区

Wi-Fi、MQTT、设备身份及 DHT 配置通过 USB 串口 JSON 录入 NVS，不再编译进固件。
首次启动自动进入配置模式；已有配置时，复位后在 5 秒内发送 `config` 并换行可修改。
配置成功写入并验证后自动重启。`show` 隐藏密码，正常运行期间不接收配置更新。

4MiB Flash 显式划分 NVS、otadata 和两个 1.5MiB 应用分区；本阶段尚未实现 OTA 下载和自动回滚。

- [配置字段、操作说明和分区迁移](docs/nvs-config-and-partitions.md)
- [MQTT 连接后设备信息上报](docs/mqtt-device-info.md)：每次连接后发布配置（不含密码）、硬件及 Wi-Fi 信息到 `uplink/info`。
- 构建：`pio run -e airm2m_core_esp32c3`
- 主机测试：`python tests/run_tests.py`（先安装 PlatformIO 项目依赖，且需 C++ 编译器）
- 有线部署：`pio run -e airm2m_core_esp32c3 -t upload`

真实配置文件可命名为 `*.local.json`（已忽略），不要提交网络密码。首次从 v1 迁移前先查看上述分区迁移说明。

## 一键写入配置（Windows / macOS / Linux）

开发板需先烧录本项目 v2。复制 `config.example.json` 为 `device.local.json` 并填写实际配置，关闭占用串口的监视器。

```sh
python -m pip install -r scripts/requirements.txt
python scripts/write_config.py --config device.local.json --port COM5
```

macOS / Linux 通常使用 `python3`，端口分别类似 `/dev/cu.usbserial-XXXX`、`/dev/ttyUSB0` 或 `/dev/ttyACM0`。
脚本自动压缩多行 JSON，尝试 RTS 复位并进入配置模式，收到 `CONFIG_SAVED` 才返回成功。
不支持自动复位的板子，在脚本等待时按 RESET；也可传入 `--reset none` 完全使用手动复位。
脚本不烧录固件、不擦除 Flash、不输出配置内容；保存后设备自行重启，网络连通性需另行确认。

详见[脚本操作与排错说明](docs/nvs-config-and-partitions.md#跨平台脚本写入)。
