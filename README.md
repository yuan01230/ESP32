# YD-ESP32-S3 (N16R8) 开发与无线后台管理工程

本工程基于 **PlatformIO + Arduino 框架** 配置，已针对 **源地 YD-ESP32-S3 (N16R8)**（16MB QIO Flash + 8MB Octal PSRAM + 双 Type-C + GPIO48 RGB）完成硬件参数适配。

## 分支说明

| 分支名称 | 用途说明 |
| :--- | :--- |
| **`main`**（主分支） | **学习主线 + 无线后台底座**：已合并第 0 ~ 5 课成果，并内置模块化无线后台（Wi-Fi AP+STA、Web OTA、无线串口）供后续所有课程复用 |
| `feat/web-admin` | 独立无线后台管理系统原型存档分支 |

## 核心文档与入口

- [`docs/WEB_ADMIN_GUIDE.md`](docs/WEB_ADMIN_GUIDE.md)：**无线后台管理系统完整工程与使用文档**（配网、无线串口、Web OTA、API 说明）
- [`docs/architecture.html`](docs/architecture.html)：**离线交互式 HTML 工程架构图**（浏览器双击直接打开）
- [`LEARNING_TASKS.md`](LEARNING_TASKS.md)：**ESP32-S3-N16R8 零基础任务制学习课程与进度表**
- [`platformio.ini`](platformio.ini)：工程配置（板型、16MB Flash 双 OTA 分区、8MB OPI PSRAM、串口参数）
- [`src/web_admin.h`](src/web_admin.h) / [`src/web_admin.cpp`](src/web_admin.cpp) / [`src/web_ui.h`](src/web_ui.h) / [`src/web_console.h`](src/web_console.h)：可复用无线后台底座源码
- [`src/main.cpp`](src/main.cpp)：当前课程业务源码（第 5 课：双核 FreeRTOS + 8MB PSRAM）

## 无线后台快速使用

1. **首次 USB 烧录**：执行 `pio run -t upload`（若未搜到热点，短按板载 `RST` 键）。
2. **连接后台**：
   - 直连板载热点 **`ESP32-S3-Admin`**（密码 `12345678`），浏览器打开 **`http://192.168.4.1/admin`**；
   - 在「Wi-Fi 配置」页绑定 2.4GHz 路由器后，日常可直接在局域网访问 **`http://esp32.local/admin`**。
3. **后续无线升级**：执行 `pio run` 编译后，在后台「OTA 无线升级」上传 `.pio/build/esp32-s3-n16r8/firmware.bin` 即可免插线更新固件。

## 常用 PlatformIO 命令

```powershell
# 1. 仅编译工程（生成 OTA 所需的 firmware.bin）
pio run

# 2. 通过 USB 编译并烧录到开发板
pio run -t upload

# 3. 打开串口监视器查看输出（按 Ctrl+C 退出）
pio device monitor

# 4. 查看当前识别到的串口设备
pio device list
```

## Type-C 接口小贴士

1. **必须使用带数据传输功能的 Type-C 线**（纯充电线只有供电，电脑设备管理器不会出现串口）。
2. 板载**两个 Type-C 口**：
   - 标有 **COM / UART** 的口连接板载 CH343 串口芯片（GPIO43/44）。
   - 标有 **USB** 的口直连 ESP32-S3 芯片原生 USB（GPIO19/20），免驱，支持 USB 设备模拟。
3. **手动进入下载模式**（如遇到烧录连不上时）：
   - 按住板子上的 `BOOT`（GPIO0）键不放 → 短按一下 `RST` 键 → 松开 `BOOT` 键，再重新烧录。

## 历史测试归档

- [第 4 课测试交接说明](TEST_HANDOFF.md)：汇总 NVS + LittleFS 掉电记忆验收报告与完整串口日志。
