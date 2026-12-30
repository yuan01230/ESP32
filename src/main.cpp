/**
 * ESP32-S3 无线后台管理系统（Web Admin + OTA + 无线串口调试）
 *
 * 功能：
 *   1. Wi-Fi AP + STA 双模运行：
 *      - 板载热点始终在线：SSID = ESP32-S3-Admin，密码 = 12345678，地址 = http://192.168.4.1/admin
 *      - 支持在网页扫描并连接家里/办公室的 2.4GHz Wi-Fi（NVS 掉电记忆），联网后可通过 http://esp32.local/admin 访问
 *   2. Web OTA 无线固件升级：直接在浏览器上传 PlatformIO 生成的 firmware.bin，实时进度条 + 自动重启生效
 *   3. 网页无线串口调试台：与硬件 USB 串口双向同步，免插 USB 线即可查看日志和发送指令
 *   4. 系统状态总览 + 板载 RGB 彩灯（GPIO48）无线控制 + 远程重启
 */
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Update.h>
#include <Preferences.h>

#include "web_console.h"
#include "web_ui.h"

// ===== 固件与网络基础配置 =====
constexpr const char *FW_VERSION = "v1.1.0-web-admin";
constexpr const char *AP_SSID    = "ESP32-S3-Admin";
constexpr const char *AP_PASS    = "12345678";
constexpr const char *MDNS_HOST  = "esp32";

// ===== 硬件引脚（YD-ESP32-S3）=====
constexpr uint8_t BOOT_BTN_PIN = 0;
constexpr uint8_t RGB_LED_PIN  = 48;

// ===== 全局对象 =====
WebServer server(80);
Preferences prefs;
WebConsole console;

// ===== 灯光状态 =====
uint8_t curR = 0, curG = 255, curB = 128;
uint8_t curBri = 32;
bool ledOn = true;

// ===== Wi-Fi / 系统调度状态 =====
String savedSsid;
String savedPass;
bool lastStaConnected = false;
bool staConnecting = false;
unsigned long staConnectStartMs = 0;
unsigned long staConnectTriggerAtMs = 0;
uint8_t lastDisconnectReason = 0;
String staStatusText = "未配置";
unsigned long rebootAtMs = 0;
String otaError;
constexpr unsigned long STA_CONNECT_TIMEOUT_MS = 15000;

// ===== 按键状态（短按打印状态/开关灯，长按 5 秒清空已保存 Wi-Fi）=====
int lastRawBtn = HIGH;
int stableBtn = HIGH;
unsigned long lastDebounceMs = 0;
unsigned long btnPressStartMs = 0;
bool longPressTriggered = false;

static String escapeJson(const String &src) {
    String out;
    out.reserve(src.length() + 8);
    for (size_t i = 0; i < src.length(); ++i) {
        char c = src[i];
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (static_cast<unsigned char>(c) >= 0x20) out += c;
                break;
        }
    }
    return out;
}

void applyRgbLed() {
    if (!ledOn || curBri == 0) {
        neopixelWrite(RGB_LED_PIN, 0, 0, 0);
        return;
    }
    uint8_t r = static_cast<uint8_t>((curR * curBri) / 255);
    uint8_t g = static_cast<uint8_t>((curG * curBri) / 255);
    uint8_t b = static_cast<uint8_t>((curB * curBri) / 255);
    neopixelWrite(RGB_LED_PIN, r, g, b);
}

void scheduleReboot(unsigned long delayMs, const char *reason) {
    console.printf("[系统] %s，将在 %lu ms 后重启...", reason, delayMs);
    rebootAtMs = millis() + delayMs;
}

void loadWifiConfig() {
    prefs.begin("wifi_cfg", false);
    savedSsid = prefs.getString("ssid", "");
    savedPass = prefs.getString("pass", "");
    prefs.end();
}

const char *disconnectReasonText(uint8_t reason) {
    switch (reason) {
        case 2:
        case 15:
        case 202:
        case 203:
        case 204:
            return "密码错误或路由器加密模式不兼容(请确认 WPA2)";
        case 201:
            return "找不到该 2.4GHz 热点(请检查名称或距离)";
        case 200:
        case 205:
            return "信号弱或握手超时";
        case 8:
            return "设备主动断开";
        default:
            return "连接被路由器拒绝或超时";
    }
}

void beginStaConnect() {
    if (savedSsid.length() == 0) return;
    lastDisconnectReason = 0;
    staConnecting = true;
    staConnectStartMs = millis();
    staStatusText = "正在连接 \"" + savedSsid + "\" ...";
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(false);
    delay(50);
    console.printf("[Wi-Fi] 开始连接路由: \"%s\" (超时 15 秒)...", savedSsid.c_str());
    WiFi.begin(savedSsid.c_str(), savedPass.c_str());
}

void onWifiEvent(WiFiEvent_t event, WiFiEventInfo_t info) {
    if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
        staConnecting = false;
        lastDisconnectReason = 0;
        staStatusText = "已连接 (" + WiFi.localIP().toString() + ")";
        WiFi.setAutoReconnect(true);
    } else if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
        lastDisconnectReason = info.wifi_sta_disconnected.reason;
        if (staConnecting) {
            staStatusText = "连接中(上次断开原因码 " + String(lastDisconnectReason) + ": " +
                            disconnectReasonText(lastDisconnectReason) + ")";
        }
    }
}

void saveWifiConfig(const String &ssid, const String &pass) {
    prefs.begin("wifi_cfg", false);
    prefs.putString("ssid", ssid);
    prefs.putString("pass", pass);
    prefs.end();
    savedSsid = ssid;
    savedPass = pass;
}

void clearWifiConfig() {
    prefs.begin("wifi_cfg", false);
    prefs.clear();
    prefs.end();
    savedSsid = "";
    savedPass = "";
    staConnecting = false;
    staConnectTriggerAtMs = 0;
    lastDisconnectReason = 0;
    staStatusText = "未配置";
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(false, true);
}

void startNetwork() {
    WiFi.persistent(false);
    WiFi.onEvent(onWifiEvent);
    WiFi.mode(WIFI_AP_STA);
    WiFi.setSleep(false);
    WiFi.setHostname(MDNS_HOST);

    // 1. 启动固定 IP 的板载管理热点（先启动 AP 再配置 IP，并适度控功率避免 USB 供电波动）
    WiFi.softAP(AP_SSID, AP_PASS, 6, 0, 4);
    delay(100);
    IPAddress apIp(192, 168, 4, 1);
    IPAddress apGw(192, 168, 4, 1);
    IPAddress apMask(255, 255, 255, 0);
    WiFi.softAPConfig(apIp, apGw, apMask);
    WiFi.setTxPower(WIFI_POWER_15dBm);

    console.printf("[Wi-Fi] AP 热点已启动: SSID=\"%s\", 密码=\"%s\"", AP_SSID, AP_PASS);
    console.printf("[Wi-Fi] AP 后台地址: http://%s/admin", WiFi.softAPIP().toString().c_str());

    // 2. 若 NVS 已保存路由 Wi-Fi，自动发起 STA 连接（带 15 秒超时保护，失败不拖垮 AP）
    loadWifiConfig();
    if (savedSsid.length() > 0) {
        beginStaConnect();
    } else {
        staStatusText = "未配置";
        console.println("[Wi-Fi] 尚未配置路由 Wi-Fi，可先连 AP 热点进入网页的「Wi-Fi 配置」页面设置。");
    }

    // 3. 启动 mDNS（支持 http://esp32.local/admin）
    if (MDNS.begin(MDNS_HOST)) {
        MDNS.addService("http", "tcp", 80);
        console.printf("[mDNS] 已启用: http://%s.local/admin", MDNS_HOST);
    } else {
        console.println("[mDNS] 启动失败（不影响通过 IP 地址访问）");
    }
}

/**
 * 统一指令处理器：网页无线串口与 USB 物理串口共用同一套逻辑
 */
void executeCommand(const String &rawCmd, const char *source) {
    String cmd = rawCmd;
    cmd.trim();
    if (cmd.length() == 0) return;

    console.printf("[%s] > %s", source, cmd.c_str());

    String lower = cmd;
    lower.toLowerCase();

    if (lower == "help") {
        console.println("可用指令列表：");
        console.println("  help              - 显示帮助");
        console.println("  info              - 打印芯片、内存、温度与固件信息");
        console.println("  wifi              - 打印 AP/STA 网络与访问地址");
        console.println("  rgb <r> <g> <b>   - 设置板载 RGB 颜色 (0~255)");
        console.println("  bri <0-255>       - 设置板载 RGB 亮度");
        console.println("  off               - 关闭板载 RGB 彩灯");
        console.println("  reboot            - 重启 ESP32-S3");
    } else if (lower == "info") {
        console.printf("芯片: %s @ %uMHz | 温度: %.1f°C | 运行: %lu s",
                       ESP.getChipModel(), ESP.getCpuFreqMHz(),
                       temperatureRead(), millis() / 1000);
        console.printf("内存: FreeRAM=%u B | FreePSRAM=%u B | Flash=%.2f MB",
                       ESP.getFreeHeap(), ESP.getFreePsram(),
                       ESP.getFlashChipSize() / 1048576.0f);
        console.printf("固件: %s (%s %s)", FW_VERSION, __DATE__, __TIME__);
    } else if (lower == "wifi") {
        console.printf("AP 热点: %s | 地址: http://%s/admin",
                       AP_SSID, WiFi.softAPIP().toString().c_str());
        if (WiFi.status() == WL_CONNECTED) {
            console.printf("STA 路由: %s | 地址: http://%s/admin | RSSI=%d dBm",
                           WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(), WiFi.RSSI());
        } else {
            console.println("STA 路由: 未连接");
        }
        console.printf("mDNS 地址: http://%s.local/admin", MDNS_HOST);
    } else if (lower == "off") {
        ledOn = false;
        applyRgbLed();
        console.println("[RGB] 已关灯");
    } else if (lower.startsWith("rgb ")) {
        int r, g, b;
        if (sscanf(cmd.c_str() + 4, "%d %d %d", &r, &g, &b) == 3 &&
            r >= 0 && r <= 255 && g >= 0 && g <= 255 && b >= 0 && b <= 255) {
            curR = r; curG = g; curB = b; ledOn = true;
            applyRgbLed();
            console.printf("[RGB] 已设置颜色 RGB=(%u, %u, %u), 亮度=%u", curR, curG, curB, curBri);
        } else {
            console.println("[错误] 用法: rgb <r> <g> <b>（范围 0~255）");
        }
    } else if (lower.startsWith("bri ")) {
        int bri;
        if (sscanf(cmd.c_str() + 4, "%d", &bri) == 1 && bri >= 0 && bri <= 255) {
            curBri = bri; ledOn = (bri > 0);
            applyRgbLed();
            console.printf("[RGB] 已设置亮度=%u", curBri);
        } else {
            console.println("[错误] 用法: bri <0-255>");
        }
    } else if (lower == "reboot") {
        scheduleReboot(600, "收到重启指令");
    } else {
        console.printf("[提示] 未知指令 \"%s\"，输入 help 查看支持命令", cmd.c_str());
    }
}

// ===== HTTP 路由处理函数 =====

void handleRoot() {
    server.sendHeader("Location", "/admin", true);
    server.send(302, "text/plain", "");
}

void handleAdminPage() {
    server.send_P(200, "text/html; charset=utf-8", ADMIN_HTML);
}

void handleApiStatus() {
    bool staOk = (WiFi.status() == WL_CONNECTED);
    String json;
    json.reserve(512);
    json += "{";
    json += "\"chip\":\"" + escapeJson(ESP.getChipModel()) + "\",";
    json += "\"cpuMhz\":" + String(ESP.getCpuFreqMHz()) + ",";
    json += "\"uptime\":" + String(millis() / 1000) + ",";
    json += "\"tempC\":" + String(temperatureRead(), 1) + ",";
    json += "\"freeHeap\":" + String(ESP.getFreeHeap()) + ",";
    json += "\"freePsram\":" + String(ESP.getFreePsram()) + ",";
    json += "\"flashSize\":" + String(ESP.getFlashChipSize()) + ",";
    json += "\"apSsid\":\"" + escapeJson(AP_SSID) + "\",";
    json += "\"apIp\":\"" + WiFi.softAPIP().toString() + "\",";
    json += "\"staConnected\":" + String(staOk ? "true" : "false") + ",";
    json += "\"staSsid\":\"" + escapeJson(staOk ? WiFi.SSID() : savedSsid) + "\",";
    json += "\"staIp\":\"" + (staOk ? WiFi.localIP().toString() : String("")) + "\",";
    json += "\"staStatus\":\"" + escapeJson(staOk ? ("已连接 " + WiFi.localIP().toString()) : staStatusText) + "\",";
    json += "\"rssi\":" + String(staOk ? WiFi.RSSI() : 0) + ",";
    json += "\"mdns\":\"" + escapeJson(MDNS_HOST) + "\",";
    json += "\"fwVersion\":\"" + escapeJson(FW_VERSION) + "\",";
    json += "\"buildTime\":\"" + String(__DATE__ " " __TIME__) + "\"";
    json += "}";
    server.send(200, "application/json; charset=utf-8", json);
}

void handleApiLogs() {
    uint32_t since = 0;
    if (server.hasArg("since")) {
        since = static_cast<uint32_t>(strtoul(server.arg("since").c_str(), nullptr, 10));
    }
    server.send(200, "application/json; charset=utf-8", console.toJsonSince(since));
}

void handleApiConsoleSend() {
    if (!server.hasArg("cmd")) {
        server.send(400, "text/plain; charset=utf-8", "missing cmd");
        return;
    }
    executeCommand(server.arg("cmd"), "Web");
    server.send(200, "text/plain; charset=utf-8", "ok");
}

void handleApiConsoleClear() {
    console.clear();
    server.send(200, "text/plain; charset=utf-8", "ok");
}

void handleApiLed() {
    if (server.hasArg("off") && server.arg("off") == "1") {
        ledOn = false;
        applyRgbLed();
        console.println("[Web][RGB] 已关灯");
        server.send(200, "text/plain; charset=utf-8", "ok");
        return;
    }
    if (server.hasArg("r") && server.hasArg("g") && server.hasArg("b")) {
        curR = constrain(server.arg("r").toInt(), 0, 255);
        curG = constrain(server.arg("g").toInt(), 0, 255);
        curB = constrain(server.arg("b").toInt(), 0, 255);
        if (server.hasArg("bri")) {
            curBri = constrain(server.arg("bri").toInt(), 0, 255);
        }
        ledOn = true;
        applyRgbLed();
        console.printf("[Web][RGB] RGB=(%u, %u, %u), 亮度=%u", curR, curG, curB, curBri);
        server.send(200, "text/plain; charset=utf-8", "ok");
        return;
    }
    server.send(400, "text/plain; charset=utf-8", "invalid args");
}

void handleApiWifiScan() {
    int n = WiFi.scanNetworks();
    String json = "[";
    for (int i = 0; i < n; ++i) {
        if (i > 0) json += ",";
        json += "{\"ssid\":\"" + escapeJson(WiFi.SSID(i)) + "\",";
        json += "\"rssi\":" + String(WiFi.RSSI(i)) + ",";
        json += "\"enc\":" + String(WiFi.encryptionType(i) != WIFI_AUTH_OPEN ? "true" : "false") + "}";
    }
    json += "]";
    WiFi.scanDelete();
    server.send(200, "application/json; charset=utf-8", json);
}

void handleApiWifiSave() {
    if (!server.hasArg("ssid") || server.arg("ssid").length() == 0) {
        server.send(400, "text/plain; charset=utf-8", "SSID 不能为空");
        return;
    }
    String ssid = server.arg("ssid");
    String pass = server.hasArg("pass") ? server.arg("pass") : "";
    saveWifiConfig(ssid, pass);

    // 先把 HTTP 响应完整发回浏览器，再延迟 400ms 切信道连路由（避免瞬间断连收不到响应）
    server.send(200, "text/plain; charset=utf-8",
                "已保存 \"" + ssid + "\"，即将开始连接（连路由时热点信道会短暂切换约 3~5 秒，若断开请稍等重连并查看 STA 状态）。");
    staConnectTriggerAtMs = millis() + 400;
}

void handleApiWifiForget() {
    clearWifiConfig();
    console.println("[Wi-Fi] 已清除保存的路由配置（AP 热点仍保持开启）");
    server.send(200, "text/plain; charset=utf-8", "已清除已保存的路由 Wi-Fi 配置");
}

void handleApiReboot() {
    server.send(200, "text/plain; charset=utf-8", "rebooting");
    scheduleReboot(500, "网页触发重启");
}

// ===== Web OTA 上传处理 =====

void handleOtaUpload() {
    HTTPUpload &upload = server.upload();

    if (upload.status == UPLOAD_FILE_START) {
        otaError = "";
        console.printf("[OTA] 开始接收固件: %s", upload.filename.c_str());
        if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) {
            otaError = Update.errorString();
            console.printf("[OTA] 初始化失败: %s", otaError.c_str());
        }
    } else if (upload.status == UPLOAD_FILE_WRITE) {
        if (otaError.isEmpty()) {
            if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
                otaError = Update.errorString();
                console.printf("[OTA] 写入失败: %s", otaError.c_str());
            }
        }
    } else if (upload.status == UPLOAD_FILE_END) {
        if (otaError.isEmpty()) {
            if (Update.end(true)) {
                console.printf("[OTA] 固件写入并校验成功，共 %u 字节！", upload.totalSize);
            } else {
                otaError = Update.errorString();
                console.printf("[OTA] 结束校验失败: %s", otaError.c_str());
            }
        }
    } else if (upload.status == UPLOAD_FILE_ABORTED) {
        Update.abort();
        otaError = "上传已中止";
        console.println("[OTA] 上传被中止");
    }
}

void handleOtaFinish() {
    if (otaError.isEmpty() && !Update.hasError()) {
        server.send(200, "text/plain; charset=utf-8", "OTA OK");
        scheduleReboot(1200, "OTA 升级成功");
    } else {
        String err = otaError.length() ? otaError : String(Update.errorString());
        server.send(500, "text/plain; charset=utf-8", err);
    }
}

void setupWebServer() {
    server.on("/", HTTP_GET, handleRoot);
    server.on("/admin", HTTP_GET, handleAdminPage);
    server.on("/api/status", HTTP_GET, handleApiStatus);
    server.on("/api/logs", HTTP_GET, handleApiLogs);
    server.on("/api/console/send", HTTP_POST, handleApiConsoleSend);
    server.on("/api/console/clear", HTTP_POST, handleApiConsoleClear);
    server.on("/api/led", HTTP_POST, handleApiLed);
    server.on("/api/wifi/scan", HTTP_GET, handleApiWifiScan);
    server.on("/api/wifi/save", HTTP_POST, handleApiWifiSave);
    server.on("/api/wifi/forget", HTTP_POST, handleApiWifiForget);
    server.on("/api/reboot", HTTP_POST, handleApiReboot);
    server.on("/api/ota", HTTP_POST, handleOtaFinish, handleOtaUpload);
    server.onNotFound(handleRoot);

    server.begin();
    console.println("[HTTP] 网页后台服务器已启动（端口 80）");
}

void handleBootButton(unsigned long now) {
    int raw = digitalRead(BOOT_BTN_PIN);
    if (raw != lastRawBtn) {
        lastDebounceMs = now;
        lastRawBtn = raw;
    }
    if ((now - lastDebounceMs >= 30) && raw != stableBtn) {
        stableBtn = raw;
        if (stableBtn == LOW) {
            btnPressStartMs = now;
            longPressTriggered = false;
        } else if (!longPressTriggered) {
            // 短按：开关板载 RGB 并在日志中打印当前地址
            ledOn = !ledOn;
            applyRgbLed();
            console.printf("[按键] 短按 BOOT -> 灯光%s | AP: http://%s/admin",
                           ledOn ? "开启" : "关闭",
                           WiFi.softAPIP().toString().c_str());
        }
    }
    // 长按 5 秒：清除已保存的 STA Wi-Fi 配置
    if (stableBtn == LOW && !longPressTriggered && (now - btnPressStartMs >= 5000)) {
        longPressTriggered = true;
        clearWifiConfig();
        console.println("[按键] 长按 5 秒 -> 已清除保存的路由 Wi-Fi 配置！");
    }
}

void setup() {
    Serial.begin(115200);
    Serial.setTimeout(20);

    unsigned long start = millis();
    while (!Serial && (millis() - start < 2000)) {
        delay(10);
    }

    pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
    applyRgbLed();

    console.println("=======================================================");
    console.printf("  ESP32-S3 无线后台管理系统 %s 启动", FW_VERSION);
    console.println("=======================================================");

    startNetwork();
    setupWebServer();

    console.println("[就绪] 连接 Wi-Fi 后访问 http://192.168.4.1/admin 或 http://esp32.local/admin");
}

void loop() {
    server.handleClient();

    unsigned long now = millis();

    // 延迟发起 STA 连接（确保网页先收到 HTTP 200 响应）
    if (staConnectTriggerAtMs != 0 && static_cast<long>(now - staConnectTriggerAtMs) >= 0) {
        staConnectTriggerAtMs = 0;
        beginStaConnect();
    }

    // STA 连接 15 秒超时保护：停止后台无限扫频，保住 AP 热点稳定不掉线
    if (staConnecting && WiFi.status() != WL_CONNECTED && (now - staConnectStartMs >= STA_CONNECT_TIMEOUT_MS)) {
        staConnecting = false;
        WiFi.setAutoReconnect(false);
        WiFi.disconnect(false);
        if (lastDisconnectReason != 0) {
            staStatusText = "连接失败(码 " + String(lastDisconnectReason) + "): " +
                            disconnectReasonText(lastDisconnectReason);
        } else {
            staStatusText = "连接超时，请检查密码及是否为 2.4GHz";
        }
        console.printf("[Wi-Fi] 路由 \"%s\" %s（已停止重试以保持 AP 稳定）",
                       savedSsid.c_str(), staStatusText.c_str());
    }

    // 监听 STA 连接状态变化并主动记录到日志
    bool staNow = (WiFi.status() == WL_CONNECTED);
    if (staNow != lastStaConnected) {
        lastStaConnected = staNow;
        if (staNow) {
            staConnecting = false;
            console.printf("[Wi-Fi] 已连上路由 \"%s\"！局域网后台地址: http://%s/admin (RSSI=%d dBm)",
                           WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(), WiFi.RSSI());
        } else if (!staConnecting) {
            console.println("[Wi-Fi] 路由连接已断开（AP 热点仍可正常访问）");
        }
    }

    // 处理 USB 物理串口输入（与网页无线串口共用指令引擎）
    if (Serial.available() > 0) {
        String line = Serial.readStringUntil('\n');
        executeCommand(line, "USB");
    }

    // 处理板载 BOOT 按键
    handleBootButton(now);

    // 延迟重启执行点（确保 HTTP 响应已发完给浏览器）
    if (rebootAtMs != 0 && static_cast<long>(now - rebootAtMs) >= 0) {
        ESP.restart();
    }
}
