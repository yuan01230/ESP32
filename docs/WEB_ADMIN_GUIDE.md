# ESP32-S3 无线后台管理系统文档 (`feat/web-admin`)

> **适用硬件**：源地 YD-ESP32-S3 (N16R8)（双核 Xtensa LX7 @ 240MHz · 16MB QIO Flash · 8MB Octal PSRAM）  
> **开发框架**：PlatformIO + Arduino (`espressif32 @ ^6.12.0`)  
> **固件版本**：`v1.1.0-web-admin`  
> **可视化架构图**：用浏览器打开 [`docs/architecture.html`](architecture.html) 查看交互式分层架构与数据流

---

## 1. 项目定位与解决痛点

在日常 ESP32-S3 开发与部署中，每次烧录程序或查看 `Serial` 日志都需要插拔 Type-C 数据线并占用串口工具。本分支（`feat/web-admin`）在零第三方外部库依赖的前提下，实现了一套**嵌入式单页无线后台管理系统**：

1. **双模 Wi-Fi（`WIFI_AP_STA`）永不失联**：
   - 自带管理热点 `ESP32-S3-Admin` 始终在线；
   - 支持在网页端扫描并连接家庭/办公室 2.4GHz 路由器，凭证写入 NVS 闪存断电记忆，开机自动联网（具备互联网访问能力）。
2. **Web OTA 无线固件升级**：
   - 浏览器直接拖拽/选择 `.pio/build/esp32-s3-n16r8/firmware.bin`，实时显示上传进度条，流式写入 Flash 备用 OTA 分区并自动校验重启。
3. **网页无线串口调试台**：
   - 内置 100 行环形日志队列，所有日志在硬件 USB 串口与网页终端**双向同步镜像**，支持网页直接发送控制指令与上下键翻阅历史命令。
4. **离线单文件前端（`PROGMEM`）**：
   - HTML / CSS / JS 全部内嵌于固件 Flash 中，无任何公网 CDN 依赖，即使手机直连无外网的板载热点也能秒开。

---

## 2. 工程目录与模块职责

```text
ESP32/
├── platformio.ini              # 16MB QIO Flash (default_16MB.csv 双 OTA 槽) + 8MB OPI PSRAM 配置
├── README.md                   # 工程总入口与分支导航说明
├── LEARNING_TASKS.md           # ESP32-S3 零基础任务制学习大纲与进度
├── docs/
│   ├── WEB_ADMIN_GUIDE.md      # 本无线后台系统工程文档
│   ├── architecture.html       # 离线交互式 HTML 架构图
│   └── test-results/           # 历史课程实机测试报告与串口日志
├── lessons/                    # 第 0 ~ 4 课已验收代码归档
└── src/
    ├── main.cpp                # 核心业务：AP+STA 网络管理、HTTP 路由、OTA 流式写入、指令引擎、按键手势
    ├── web_console.h           # 无线串口环形缓冲区（递增序号 seq + JSON 转义 + USB Serial 双向镜像）
    └── web_ui.h                # PROGMEM 内置暗色单页管理后台（总览 / 无线串口 / OTA / Wi-Fi 配网）
```

---

## 3. 快速上手指南

### 3.1 首次底座烧录（仅需插一次 USB）
将开发板原生 `USB` 口连接到电脑，在工程根目录执行：
```powershell
pio run -t upload
```
> 提示：若烧录后未立即搜到热点，短按一下板载 `RST` 键即可启动广播。

### 3.2 连接并进入后台
- **方式 A（板载热点直连，无路由器可用）**：
  1. 手机或电脑连接 Wi-Fi：**`ESP32-S3-Admin`**，密码：**`12345678`**
  2. 浏览器访问：**`http://192.168.4.1/admin`**
- **方式 B（家庭/办公局域网访问，推荐）**：
  1. 首次通过方式 A 进入后台 → 切到 **「Wi-Fi 配置」** 标签页；
  2. 点击「扫描周围 Wi-Fi」，点选一个 **2.4GHz** 热点（推荐路由器使用 WPA2 或 WPA2/WPA3 混合加密），填入密码点「保存并连接」；
  3. 连接成功后，手机/电脑切回日常上网 Wi-Fi，直接访问 **`http://esp32.local/admin`** 或「系统总览」里显示的局域网 STA IP（如 `http://192.168.x.x/admin`）。

### 3.3 日常无线 OTA 升级流程
1. 修改源码后在电脑本地仅执行编译（无需插板子）：
   ```powershell
   pio run
   ```
2. 打开后台 **「OTA 无线升级」** 标签页，将 `.pio/build/esp32-s3-n16r8/firmware.bin` 拖入上传框，点击「开始无线升级」。
3. 等待进度条达 `100%`，开发板会自动完成校验并重启，约 5 秒后页面自动刷新即运行新固件。
   > ⚠️ **注意**：新升级的固件源码中需保留本 Web Admin / OTA 服务代码，否则覆盖后下次需用 USB 线重刷。

---

## 4. 指令集与物理按键定义

### 4.1 串口指令集（网页无线串口与 USB 物理串口通用）

| 指令 | 功能说明 | 示例 |
| :--- | :--- | :--- |
| `help` | 打印所有支持的指令说明 | `help` |
| `info` | 查看芯片型号、主频、片内温度、空闲 RAM/PSRAM 与固件编译时间 | `info` |
| `wifi` | 查看 AP 热点地址、STA 路由连接状态/IP/RSSI 及 mDNS 域名 | `wifi` |
| `rgb <r> <g> <b>` | 实时设置板载 WS2812 RGB 彩灯颜色（0~255） | `rgb 0 255 128` |
| `bri <0-255>` | 调整板载 RGB 彩灯亮度（0~255） | `bri 60` |
| `off` | 关闭板载 RGB 彩灯 | `off` |
| `reboot` | 安全延迟重启 ESP32-S3 | `reboot` |

### 4.2 板载按键与引脚占用（YD-ESP32-S3）

| 硬件资源 | 引脚 | 用途与手势 |
| :--- | :---: | :--- |
| `BOOT` 按键 | `GPIO0` | **短按**：开关板载 RGB 彩灯并向控制台打印当前后台地址<br>**长按 5 秒**：清空 NVS 中保存的路由 Wi-Fi 配置（防配网异常兜底） |
| 板载 RGB 灯 | `GPIO48` | WS2812 彩灯，支持网页取色器、亮度滑块、串口指令与按键控制 |
| 原生 USB | `GPIO19 / 20` | USB-Serial/JTAG（`115200`），与无线串口实时同步 |
| OPI PSRAM | `GPIO35~37` | 8MB Octal PSRAM 内部总线占用，**禁止外接外设** |

---

## 5. HTTP API 接口一览（端口 `80`）

| 方法 | 路径 | 说明 |
| :---: | :--- | :--- |
| `GET` | `/` | `302` 重定向至 `/admin` |
| `GET` | `/admin` | 返回 `PROGMEM` 内置单页管理后台 HTML |
| `GET` | `/api/status` | 返回芯片、运行时间、温度、内存、AP/STA 状态与固件版本 JSON |
| `GET` | `/api/logs?since=<seq>` | 增量拉取序号大于 `seq` 的控制台日志 JSON |
| `POST` | `/api/console/send` | 提交串口命令（表单字段 `cmd`）交由 `executeCommand()` 执行 |
| `POST` | `/api/console/clear` | 清空服务端环形日志缓冲区 |
| `POST` | `/api/led` | 控制板载 RGB 彩灯（`r`, `g`, `b`, `bri` 或 `off=1`） |
| `GET` | `/api/wifi/scan` | 扫描周边 2.4GHz Wi-Fi 并返回 `ssid / rssi / enc` 列表 JSON |
| `POST` | `/api/wifi/save` | 将 `ssid` 与 `pass` 存入 NVS（`wifi_cfg`）并延迟 400ms 发起连接 |
| `POST` | `/api/wifi/forget` | 清除 NVS 中保存的 STA 路由凭证并断开路由连接 |
| `POST` | `/api/ota` | Multipart 固件流式上传，写入备用 OTA 分区并在校验通过后重启 |
| `POST` | `/api/reboot` | 返回响应后延迟 500ms 执行 `ESP.restart()` |

---

## 6. 关键工程稳定性设计

1. **单射频配网防失联机制**：
   - ESP32 的 AP 与 STA 共用同一套 2.4GHz 射频。保存新路由时，服务端先完整发回 HTTP `200` 响应，400ms 后再切信道调用 `WiFi.begin()`；
   - 内置 **15 秒连接超时保护**：若密码错误或目标热点不可达，15 秒后自动停止后台无限扫频（`WiFi.disconnect(false)`），确保板载热点 `ESP32-S3-Admin` 始终稳定不掉线，并精确回报底层断开原因码（如 `15` 握手/密码错、`201` 热点未找到）。
2. **OTA 带宽让渡与安全重启**：
   - 前端发起 OTA 上传期间自动暂停状态与日志轮询，将全部 TCP 带宽留给固件流；
   - `Update.end(true)` 校验通过后延迟 `1200ms` 再触发 `ESP.restart()`，确保浏览器完整收到成功响应并在 5.5 秒后自动重连刷新。
