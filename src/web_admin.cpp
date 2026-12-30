#include "web_admin.h"

#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Update.h>
#include <Preferences.h>

#include "web_ui.h"

namespace WebAdmin {

WebConsole console;

namespace {

constexpr const char *AP_SSID   = "ESP32-S3-Admin";
constexpr const char *AP_PASS   = "12345678";
constexpr const char *MDNS_HOST = "esp32";
constexpr unsigned long STA_CONNECT_TIMEOUT_MS = 15000;

WebServer server(80);
Preferences prefs;

const char *fwVersion = "v1.2.0";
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

CommandHook customCmdHook = nullptr;
LedHook customLedHook     = nullptr;
const char *extraHelpText = nullptr;

String escapeJson(const String &src) {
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

void loadWifiConfig() {
    prefs.begin("wifi_cfg", false);
    savedSsid = prefs.getString("ssid", "");
    savedPass = prefs.getString("pass", "");
    prefs.end();
}

void saveWifiConfig(const String &ssid, const String &pass) {
    prefs.begin("wifi_cfg", false);
    prefs.putString("ssid", ssid);
    prefs.putString("pass", pass);
    prefs.end();
    savedSsid = ssid;
    savedPass = pass;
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
            staStatusText = "连接中(上次断开码 " + String(lastDisconnectReason) + ": " +
                            disconnectReasonText(lastDisconnectReason) + ")";
        }
    }
}

void executeCommand(const String &rawCmd, const char *source) {
    String cmd = rawCmd;
    cmd.trim();
    if (cmd.length() == 0) return;

    console.printf("[%s] > %s", source, cmd.c_str());

    String lower = cmd;
    lower.toLowerCase();

    if (customCmdHook && customCmdHook(cmd, lower)) {
        return;
    }

    if (lower == "help") {
        console.println("底座通用指令：");
        console.println("  help              - 显示帮助");
        console.println("  info              - 打印芯片、内存、温度与固件信息");
        console.println("  wifi              - 打印 AP/STA 网络与访问地址");
        console.println("  rgb <r> <g> <b>   - 设置板载 RGB 自定义颜色 (0~255)");
        console.println("  bri <0-255>       - 设置板载 RGB 亮度");
        console.println("  off               - 关闭板载 RGB 彩灯");
        console.println("  reboot            - 重启 ESP32-S3");
        if (extraHelpText) {
            console.println(extraHelpText);
        }
    } else if (lower == "info") {
        console.printf("芯片: %s @ %uMHz | 温度: %.1f°C | 运行: %lu s",
                       ESP.getChipModel(), ESP.getCpuFreqMHz(),
                       temperatureRead(), millis() / 1000);
        console.printf("内存: FreeRAM=%u B | FreePSRAM=%u B | Flash=%.2f MB",
                       ESP.getFreeHeap(), ESP.getFreePsram(),
                       ESP.getFlashChipSize() / 1048576.0f);
        console.printf("固件: %s (%s %s)", fwVersion, __DATE__, __TIME__);
    } else if (lower == "wifi") {
        console.printf("AP 热点: %s | 地址: http://%s/admin",
                       AP_SSID, WiFi.softAPIP().toString().c_str());
        if (WiFi.status() == WL_CONNECTED) {
            console.printf("STA 路由: %s | 地址: http://%s/admin | RSSI=%d dBm",
                           WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(), WiFi.RSSI());
        } else {
            console.printf("STA 路由: 未连接 (%s)", staStatusText.c_str());
        }
        console.printf("mDNS 地址: http://%s.local/admin", MDNS_HOST);
    } else if (lower == "off") {
        if (customLedHook) customLedHook(false, 0, 0, 0, 0);
        console.println("[RGB] 已关灯");
    } else if (lower.startsWith("rgb ")) {
        int r, g, b;
        if (sscanf(cmd.c_str() + 4, "%d %d %d", &r, &g, &b) == 3 &&
            r >= 0 && r <= 255 && g >= 0 && g <= 255 && b >= 0 && b <= 255) {
            if (customLedHook) customLedHook(true, r, g, b, 40);
            console.printf("[RGB] 已设置自定义颜色 RGB=(%d, %d, %d)", r, g, b);
        } else {
            console.println("[错误] 用法: rgb <r> <g> <b>（范围 0~255）");
        }
    } else if (lower.startsWith("bri ")) {
        int bri;
        if (sscanf(cmd.c_str() + 4, "%d", &bri) == 1 && bri >= 0 && bri <= 255) {
            if (customLedHook) customLedHook(bri > 0, 255, 255, 255, bri);
            console.printf("[RGB] 已设置亮度=%d", bri);
        } else {
            console.println("[错误] 用法: bri <0-255>");
        }
    } else if (lower == "reboot") {
        scheduleReboot(600, "收到重启指令");
    } else {
        console.printf("[提示] 未知指令 \"%s\"，输入 help 查看支持命令", cmd.c_str());
    }
}

}  // namespace

void scheduleReboot(unsigned long delayMs, const char *reason) {
    console.printf("[系统] %s，将在 %lu ms 后重启...", reason, delayMs);
    rebootAtMs = millis() + delayMs;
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

void init(const char *versionLabel,
          CommandHook cmdHook,
          LedHook ledHook,
          const char *lessonHelp) {
    fwVersion = versionLabel;
    customCmdHook = cmdHook;
    customLedHook = ledHook;
    extraHelpText = lessonHelp;

    WiFi.persistent(false);
    WiFi.onEvent(onWifiEvent);
    WiFi.mode(WIFI_AP_STA);
    WiFi.setSleep(false);
    WiFi.setHostname(MDNS_HOST);

    WiFi.softAP(AP_SSID, AP_PASS, 6, 0, 4);
    delay(100);
    IPAddress apIp(192, 168, 4, 1);
    WiFi.softAPConfig(apIp, apIp, IPAddress(255, 255, 255, 0));
    WiFi.setTxPower(WIFI_POWER_15dBm);

    console.printf("[Wi-Fi] AP 热点已启动: SSID=\"%s\", 地址=http://%s/admin",
                   AP_SSID, WiFi.softAPIP().toString().c_str());

    loadWifiConfig();
    if (savedSsid.length() > 0) {
        beginStaConnect();
    } else {
        staStatusText = "未配置";
        console.println("[Wi-Fi] 尚未配置路由 Wi-Fi，可连 AP 热点进入后台配置。");
    }

    if (MDNS.begin(MDNS_HOST)) {
        MDNS.addService("http", "tcp", 80);
        console.printf("[mDNS] 已启用: http://%s.local/admin", MDNS_HOST);
    }

    server.on("/", HTTP_GET, []() {
        server.sendHeader("Location", "/admin", true);
        server.send(302, "text/plain", "");
    });
    server.on("/admin", HTTP_GET, []() {
        server.send_P(200, "text/html; charset=utf-8", ADMIN_HTML);
    });
    server.on("/api/status", HTTP_GET, []() {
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
        json += "\"fwVersion\":\"" + escapeJson(fwVersion) + "\",";
        json += "\"buildTime\":\"" + String(__DATE__ " " __TIME__) + "\"";
        json += "}";
        server.send(200, "application/json; charset=utf-8", json);
    });
    server.on("/api/logs", HTTP_GET, []() {
        uint32_t since = 0;
        if (server.hasArg("since")) {
            since = static_cast<uint32_t>(strtoul(server.arg("since").c_str(), nullptr, 10));
        }
        server.send(200, "application/json; charset=utf-8", console.toJsonSince(since));
    });
    server.on("/api/console/send", HTTP_POST, []() {
        if (!server.hasArg("cmd")) {
            server.send(400, "text/plain; charset=utf-8", "missing cmd");
            return;
        }
        executeCommand(server.arg("cmd"), "Web");
        server.send(200, "text/plain; charset=utf-8", "ok");
    });
    server.on("/api/console/clear", HTTP_POST, []() {
        console.clear();
        server.send(200, "text/plain; charset=utf-8", "ok");
    });
    server.on("/api/led", HTTP_POST, []() {
        if (server.hasArg("off") && server.arg("off") == "1") {
            if (customLedHook) customLedHook(false, 0, 0, 0, 0);
            console.println("[Web][RGB] 已关灯");
            server.send(200, "text/plain; charset=utf-8", "ok");
            return;
        }
        if (server.hasArg("r") && server.hasArg("g") && server.hasArg("b")) {
            uint8_t r = constrain(server.arg("r").toInt(), 0, 255);
            uint8_t g = constrain(server.arg("g").toInt(), 0, 255);
            uint8_t b = constrain(server.arg("b").toInt(), 0, 255);
            uint8_t bri = server.hasArg("bri") ? constrain(server.arg("bri").toInt(), 0, 255) : 40;
            if (customLedHook) customLedHook(true, r, g, b, bri);
            console.printf("[Web][RGB] 自定义灯光 RGB=(%u, %u, %u), 亮度=%u", r, g, b, bri);
            server.send(200, "text/plain; charset=utf-8", "ok");
            return;
        }
        server.send(400, "text/plain; charset=utf-8", "invalid args");
    });
    server.on("/api/wifi/scan", HTTP_GET, []() {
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
    });
    server.on("/api/wifi/save", HTTP_POST, []() {
        if (!server.hasArg("ssid") || server.arg("ssid").length() == 0) {
            server.send(400, "text/plain; charset=utf-8", "SSID 不能为空");
            return;
        }
        String ssid = server.arg("ssid");
        String pass = server.hasArg("pass") ? server.arg("pass") : "";
        saveWifiConfig(ssid, pass);
        server.send(200, "text/plain; charset=utf-8",
                    "已保存 \"" + ssid + "\"，即将开始连接（热点信道可能短暂切换 3~5 秒，请查看上方 STA 状态）。");
        staConnectTriggerAtMs = millis() + 400;
    });
    server.on("/api/wifi/forget", HTTP_POST, []() {
        clearWifiConfig();
        console.println("[Wi-Fi] 已清除保存的路由配置（AP 热点仍保持开启）");
        server.send(200, "text/plain; charset=utf-8", "已清除已保存的路由 Wi-Fi 配置");
    });
    server.on("/api/reboot", HTTP_POST, []() {
        server.send(200, "text/plain; charset=utf-8", "rebooting");
        scheduleReboot(500, "网页触发重启");
    });
    server.on(
        "/api/ota", HTTP_POST,
        []() {
            if (otaError.isEmpty() && !Update.hasError()) {
                server.send(200, "text/plain; charset=utf-8", "OTA OK");
                scheduleReboot(1200, "OTA 升级成功");
            } else {
                String err = otaError.length() ? otaError : String(Update.errorString());
                server.send(500, "text/plain; charset=utf-8", err);
            }
        },
        []() {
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
        });
    server.onNotFound([]() {
        server.sendHeader("Location", "/admin", true);
        server.send(302, "text/plain", "");
    });

    server.begin();
    console.println("[HTTP] 无线管理后台已启动 (http://192.168.4.1/admin | http://esp32.local/admin)");
}

void tick() {
    server.handleClient();

    unsigned long now = millis();

    if (staConnectTriggerAtMs != 0 && static_cast<long>(now - staConnectTriggerAtMs) >= 0) {
        staConnectTriggerAtMs = 0;
        beginStaConnect();
    }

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

    bool staNow = (WiFi.status() == WL_CONNECTED);
    if (staNow != lastStaConnected) {
        lastStaConnected = staNow;
        if (staNow) {
            staConnecting = false;
            console.printf("[Wi-Fi] 已连上路由 \"%s\"！后台地址: http://%s/admin (RSSI=%d dBm)",
                           WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(), WiFi.RSSI());
        } else if (!staConnecting) {
            console.println("[Wi-Fi] 路由连接已断开（AP 热点仍可正常访问）");
        }
    }

    if (Serial.available() > 0) {
        String line = Serial.readStringUntil('\n');
        executeCommand(line, "USB");
    }

    if (rebootAtMs != 0 && static_cast<long>(now - rebootAtMs) >= 0) {
        ESP.restart();
    }
}

}  // namespace WebAdmin
