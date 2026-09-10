# v2：NVS 配置与 OTA 分区基础

## 范围

将设备身份、Wi-Fi、MQTT、DHT 引脚/型号及采集周期从程序常量中分离，通过串口录入后保存到 NVS。固定 4MiB Flash 的双应用分区，为后续 OTA 做准备。本次不包含 OTA 下载、远程配置、自动回滚或批量管理。

目标板为 `airm2m_core_esp32c3`。实际 Flash 必须至少 4MiB；固件启动时检查容量及分区。不将此构建直接作为 Super Mini 通用固件。

## 空间布局

| 分区 | 类型/子类型 | 地址 | 大小 |
|---|---|---|---|
| nvs | data/nvs | 0x9000 | 0x5000，20KiB |
| otadata | data/ota | 0xE000 | 0x2000，8KiB |
| ota_0 | app/ota_0 | 0x10000 | 0x180000，1.5MiB |
| ota_1 | app/ota_1 | 0x190000 | 0x180000，1.5MiB |
| 未分配 | — | 0x310000 | 0xF0000，960KiB |

`partitions.csv` 是实际来源，`platformio.ini` 显式引用。前部空间留给 bootloader 和分区表。不创建 factory 应用或文件系统。NVS 保存配置，otadata 保存启动选择；两者用途不同。最大应用镜像为 1,572,864 字节。

首次从 v1 迁移应使用 PlatformIO 的完整有线 upload（包含应用、bootloader 和分区表），不能只写应用。不自动擦除整片 Flash。旧布局中的应用或数据可能与新布局冲突，刷写前应备份需要的数据；v1 的源码配置不会自动迁入 NVS，需要首次录入。部署新布局后不要通过旧固件的 upload 把分区表改回去。

后续仅更新应用且保持 NVS 位置与大小不变，配置可保留。全片擦除、主动清除 NVS 或不兼容的分区/框架变化可能使配置丢失。双分区本身不代表已经具备升级或业务自检回滚功能。

## 配置格式（schema_version = 1）

```json
{
  "schema_version": 1,
  "product_key": "th_collector",
  "device_key": "collector_001",
  "wifi_ssid": "your_wifi",
  "wifi_password": "your_password",
  "mqtt_host": "mqtt.example.com",
  "mqtt_port": 8883,
  "mqtt_user": "collector_001",
  "mqtt_password": "your_mqtt_password",
  "dht_gpio": 2,
  "dht_type": 11,
  "collect_interval_ms": 5000,
  "status_interval_ms": 3000
}
```

所有字段必填；空密码/用户名也必须显式传空字符串。不支持未知字段，修改采用完整替换，不做部分更新。最大输入为 2048 字节（不含行结束符）。

| 字段 | 校验 |
|---|---|
| schema_version | 整数 1，未知版本保留记录并进入配置模式 |
| product_key / device_key | 1–64 字节，仅 ASCII 字母、数字、下划线、连字符和点 |
| wifi_ssid | 1–32 字节，无控制字符；中文按 UTF-8 字节计算 |
| wifi_password | 空（开放网络）、8–63 字节密码，或 64 位十六进制 PSK；无控制字符 |
| mqtt_host | 最长 253 字节的主机名/IPv4 文本，不含协议、路径、端口或空白 |
| mqtt_port | 整数 1–65535 |
| mqtt_user / mqtt_password | 0–128 字节，无控制字符 |
| dht_gpio | 仅 0–7、10；排除 BOOT、LED、USB、UART0 和 Flash 引脚 |
| dht_type | 整数 11 或 22 |
| collect_interval_ms | 整数 2000–3600000 |
| status_interval_ms | 整数 1000–30000，与后端约 60 秒在线判定保持余量 |

GPIO2 是启动配置引脚；允许延续现有接线，但外部电路不得破坏启动电平。白名单不意味着所有引脚组合在任意外接电路上都安全。改 GPIO 后必须调整实际接线，配置不会改变物理接线。

## 首次录入及修改

1. 运行 `pio run -e airm2m_core_esp32c3 -t upload` 有线烧录。
2. 使用 115200 波特率的串口工具，发送以换行结束的文本。避免启用本地回显、串口记录或将真实密码提交到仓库。
3. 没有有效配置时自动进入配置模式，不连接 Wi-Fi，也不初始化传感器。
4. 有有效配置时，启动后的 5 秒窗口内发送 `config` 并换行，可以进入修改模式。窗口结束后不再处理配置输入；网络连接失败时也可复位并使用此入口。
5. 配置模式中发送完整的**单行 JSON**（上方多行示例需压成一行）。固件校验、单次写入并读回验证，成功后回复 `CONFIG_SAVED` 并重启。
6. `show` 只显示当前配置的非敏感字段；密码始终隐藏。`help` 显示命令；`reboot` 不保存，直接重启。没有清空 NVS 的串口命令。

超长输入会整行丢弃，不把后半行误认为新配置。解析错误只返回字段名/错误类别，不回显输入或密码。正常运行时不提供热更新；修改统一重启生效。

## 跨平台脚本写入

脚本 `scripts/write_config.py` 使用 Python 3.8+ 和 pyserial 3.5，无 PlatformIO、编译器或系统 shell 依赖。运行前必须已经烧录 v2 程序。它仅通过固件提供的串口接口写配置，不下载或烧录固件，不直接操作 Flash/分区。

复制根目录 `config.example.json` 为 `device.local.json`，填写配置，可保持多行缩进。运行时关闭 PlatformIO Monitor、串口助手等占用串口的程序。

Windows（PowerShell，位于项目目录）：

```powershell
python -m pip install -r scripts/requirements.txt
python scripts/write_config.py --config device.local.json --port COM5
```

macOS：

```sh
python3 -m pip install -r scripts/requirements.txt
python3 scripts/write_config.py --config device.local.json --port /dev/cu.usbserial-XXXX
```

Linux：

```sh
python3 -m pip install -r scripts/requirements.txt
python3 scripts/write_config.py --config device.local.json --port /dev/ttyUSB0
```

端口名称以实际设备为准；原生 USB 可能是 `/dev/cu.usbmodemXXXX` 或 `/dev/ttyACM0`。可用 `python -m serial.tools.list_ports -v`（或 python3）列出端口。有空格的文件路径使用引号。若系统限制 pip 修改系统 Python，使用 `python3 -m venv .venv` 建立虚拟环境，直接调用 `.venv/bin/python`（Windows 为 `.venv\Scripts\python.exe`）执行安装及脚本。

脚本先在电脑上校验字段、类型、长度和 GPIO，再将 UTF-8 JSON 压成一行（支持文件 BOM）；在打开串口前拒绝非法输入。默认 115200 波特率，尝试 RTS 复位进入正常应用，不拉低 BOOT；轮询发送 `config`，等待完整 `CONFIG_MODE` 响应后才发送配置。保存阶段只发送一次 JSON，仅收到固件的 `CONFIG_SAVED: verified; restarting` 才返回退出码 0。配置内容、凭据和原始设备输出均不回显。

部分原生 USB 板、兼容板不支持 RTS 自动复位：运行脚本后在等待期间按 **RESET**，不要按 BOOT。也可以加 `--reset none` 禁止主动复位信号。进入模式前串口短暂断开时，脚本会在同一端口名上重试连接；若复位后系统分配了不同名称，应使用新的端口重新运行。

参数：`--config` 和 `--port` 必填；`--reset auto|none` 默认 auto；`--timeout 60` 可调整等待时间（默认进入模式 30 秒，发送后另计保存确认 30 秒，最大 300 秒）。

发送后如果串口断开或保存确认超时，脚本返回非零并报告**结果未知**，不会自动重复写入。此时配置可能已经保存：重新进入配置模式使用 `show` 查看非敏感字段，并验证实际连接；需要再次写入时由操作者明确重跑命令。设备明确拒绝时也返回非零。保存确认不等于 Wi-Fi/MQTT 连通性验证。

排错：端口不存在时检查 USB 数据线/驱动和设备名称；端口占用时退出其他串口程序；Linux 权限不足时按发行版为当前用户授予串口访问权限（通常是 dialout/uucp 组，重新登录），不要使用全局放开设备权限的方式。若一直无法进入模式，确认刷入的是 v2 且分区检查通过，再手动复位。

脚本测试：`python -m unittest discover -s tests -p test_write_config.py -v`，不需要硬件或 pyserial。完整 `python tests/run_tests.py` 也会包含这些测试。协议测试模拟串口，包括分段响应、部分写入、掉线、超时、旧确认及错误输出脱敏；不能替代三种操作系统与实际 USB 硬件的联调。

## 保存与恢复

通过 Arduino Preferences 将序列化 JSON 作为单个 blob 保存在 `th_config/config`。先解析到候选对象，全部校验后才写。检查写入长度，并读回比较。解析/校验失败不写 Flash；写入或读回失败不自动重启、不报告成功（写入已提交而读回失败时，落盘结果可能需重启后确认）。

启动仅加载配置，不用固件默认值覆盖已有记录。首次 Preferences 读写打开可能创建空命名空间，不会写入默认配置。缺少、损坏、类型错误、格式版本未知或无法读取的配置均进入配置模式，应用不主动擦除或修复记录。完整显式提交可替换已有配置。断电时持久化原子性依赖 ESP-IDF NVS，仍需实机断电验证。

框架边界：锁定的 Arduino core 在 `setup()` 之前会初始化 NVS；如果底层初始化返回 `ESP_ERR_NVS_NO_FREE_PAGES` 或 `ESP_ERR_NVS_NEW_VERSION_FOUND`，其内部会尝试擦除重建 NVS。这与应用配置的 `schema_version` 不同。此步未修改框架，因此不承诺在底层 NVS 格式不兼容/严重损坏时仍可保留配置。正常升级应保持分区和框架兼容，并在维护前保存设备配置备份。

## 运行集成

读取配置后再生成 MQTT Topic 和创建 DHT 对象，避免对象仍绑定编译期 GPIO。沿用 `/sys/{product_key}/{device_key}/uplink/data` 和 `/uplink/status` 及原来的数据 JSON。使用 DHCP 提供的 DNS，不沿用 v1 的固定 DNS。重连尝试从发起时开始计时，避免失败后紧密重试。MQTT 缓冲区明确设置，适配最长设备标识和 Topic。

本步保留 v1 的 MQTT TLS 连接方式（包括跳过证书验证），仅迁移配置，不声称已经完成可信 TLS 或 OTA 安全。正式远程升级前需配置 CA 验证和设备级权限。NVS 默认不是加密存储，能读取 Flash 的人可能取得凭据。

## 测试

主机测试：`python tests/run_tests.py`。先安装项目依赖（`pio pkg install -e airm2m_core_esp32c3`）；测试需可用的 C++ 编译器（默认 `g++`，可用 `CXX` 指定）。覆盖真实配置解析/校验、持久化流程的存储替身、串口分帧、分区大小/边界。

固件编译：`pio run -e airm2m_core_esp32c3`。主机测试不能替代实际 Flash 掉电原子性、串口驱动、Wi-Fi、DHT 或 bootloader 验证。

实机验收：空配置录入、非法配置不覆盖、重启保留、改变 GPIO 后重启生效、错误 Wi-Fi 时通过启动窗口修复、再次上传应用后保留配置、实际分区及容量正确。测试刷写仅在人明确选择设备后执行，不由自动测试刷机。

## 已验证的构建环境

- PlatformIO Core 6.1.19，Espressif32 平台 7.1.2。
- Arduino 框架包 `4.20017.260907+sha.dcc1105b`，DHT 1.4.6，Adafruit Unified Sensor 1.1.15，PubSubClient 2.8，ArduinoJson 7.4.2，已在项目配置中固定。
- 主机测试使用 MinGW g++ 编译真实配置模块，通过 245 项断言和 3 项分区测试。
- 已完成 ESP32-C3 固件编译，并用官方分区工具解析生成的 `partitions.bin`，确认两个 1536KiB 应用槽及 NVS/otadata 地址。
- 尚未连接或刷写实物；串口录入、断电保留、网络连接和传感器接线需按上述清单实机验收。
