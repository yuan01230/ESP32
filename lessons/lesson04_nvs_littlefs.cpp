/**
 * 第 4 课：掉电记忆（NVS 键值对 + 16MB Flash LittleFS 文件系统）
 *
 * 目标：
 *   1. 使用 Preferences (NVS) 记录「累计开机次数」，每次重启自动 +1
 *   2. 将当前 RGB 颜色和亮度保存到 NVS，拔线断电再插回自动恢复上次灯光
 *   3. 挂载 LittleFS 文件系统，每次开机向 /log.txt 追加一条启动日志，支持串口命令读取与清空
 *   4. 养成保护 Flash 寿命的好习惯：只在配置真正变化时写入，绝不在 loop() 里高频反复写！
 */
#include <Arduino.h>
#include <Preferences.h>
#include <LittleFS.h>

// ===== 硬件引脚定义（YD-ESP32-S3）=====
constexpr uint8_t BOOT_BTN_PIN = 0;   // 板载 BOOT/USR 按键
constexpr uint8_t RGB_LED_PIN  = 48;  // 板载 WS2812 RGB 彩灯
constexpr unsigned long DEBOUNCE_MS = 30;

// ===== NVS 与文件系统常量 =====
const char *NVS_NAMESPACE = "led_cfg";
const char *LOG_FILE_PATH = "/log.txt";

// ===== 当前灯光与开机状态 =====
Preferences prefs;
uint32_t bootCount = 0;
uint8_t curR = 255, curG = 100, curB = 0;  // 默认暖橙色
uint8_t curBri = 40;                       // 默认亮度 (0 ~ 255，柔和不刺眼)
bool fsReady = false;

// 预设色表（按 BOOT 键循环切换并自动保存）
struct ColorPreset {
    const char *name;
    uint8_t r, g, b;
};
constexpr ColorPreset PRESETS[] = {
    {"红色", 255, 0,   0},
    {"绿色", 0,   255, 0},
    {"蓝色", 0,   0,   255},
    {"紫色", 180, 0,   255},
    {"青色", 0,   255, 220},
    {"暖白", 255, 200, 120},
};
constexpr size_t PRESET_COUNT = sizeof(PRESETS) / sizeof(PRESETS[0]);
size_t presetIndex = 0;

// ===== 按键消抖状态 =====
int lastRawBtnState = HIGH;
int stableBtnState  = HIGH;
unsigned long lastDebounceTime = 0;

bool checkButtonPressed(unsigned long now) {
    int raw = digitalRead(BOOT_BTN_PIN);
    if (raw != lastRawBtnState) {
        lastDebounceTime = now;
        lastRawBtnState = raw;
    }
    if ((now - lastDebounceTime >= DEBOUNCE_MS) && raw != stableBtnState) {
        stableBtnState = raw;
        if (stableBtnState == LOW) return true;
    }
    return false;
}

/**
 * 按当前亮度缩放并刷新板载 RGB 灯
 */
void applyRgbLed() {
    uint8_t r = static_cast<uint8_t>((curR * curBri) / 255);
    uint8_t g = static_cast<uint8_t>((curG * curBri) / 255);
    uint8_t b = static_cast<uint8_t>((curB * curBri) / 255);
    neopixelWrite(RGB_LED_PIN, r, g, b);
}

/**
 * 开机时从 NVS 读取开机次数（+1 后写回）以及上次保存的 RGB 颜色和亮度
 */
void loadAndIncrementNvs() {
    prefs.begin(NVS_NAMESPACE, false);

    bootCount = prefs.getUInt("boot_cnt", 0) + 1;
    prefs.putUInt("boot_cnt", bootCount);

    curR = prefs.getUChar("r", 255);
    curG = prefs.getUChar("g", 100);
    curB = prefs.getUChar("b", 0);
    curBri = prefs.getUChar("bri", 40);

    prefs.end();
}

/**
 * 将当前颜色和亮度持久化保存到 NVS（仅在修改时调用，保护 Flash 寿命）
 */
void saveColorToNvs() {
    prefs.begin(NVS_NAMESPACE, false);

    prefs.putUChar("r", curR);
    prefs.putUChar("g", curG);
    prefs.putUChar("b", curB);
    prefs.putUChar("bri", curBri);

    prefs.end();
}

/**
 * 向 LittleFS 的 /log.txt 追加一条启动记录
 */
void appendBootLog() {
    if (!fsReady) return;
    File file = LittleFS.open(LOG_FILE_PATH, FILE_APPEND);
    if (!file) {
        Serial.println("[FS] 无法打开日志文件进行写入！");
        return;
    }
    file.printf("[Boot #%lu] RGB=(%u, %u, %u) Bri=%u\n",
                bootCount, curR, curG, curB, curBri);
    file.close();
}

/**
 * 读取并打印 LittleFS 中的 /log.txt 全部内容
 */
void printLogFile() {
    if (!fsReady) {
        Serial.println("[FS] 文件系统未就绪");
        return;
    }
    if (!LittleFS.exists(LOG_FILE_PATH)) {
        Serial.println("[FS] 日志文件为空（尚未创建）");
        return;
    }
    File file = LittleFS.open(LOG_FILE_PATH, FILE_READ);
    if (!file) {
        Serial.println("[FS] 无法打开日志文件读取！");
        return;
    }
    Serial.println("---------- /log.txt 内容 ----------");
    while (file.available()) {
        Serial.write(file.read());
    }
    Serial.println("-----------------------------------");
    file.close();
}

void printHelp() {
    Serial.println("\n可用串口指令：");
    Serial.println("  • help              : 显示本帮助");
    Serial.println("  • rgb <r> <g> <b>   : 设置颜色并保存到 NVS（0~255），如 rgb 0 255 128");
    Serial.println("  • bri <0-255>       : 设置亮度并保存到 NVS，如 bri 60");
    Serial.println("  • log               : 读取 LittleFS 中的 /log.txt 启动日志");
    Serial.println("  • clearlog          : 清空 /log.txt 日志文件");
    Serial.println("  • reset             : 清空 NVS 配置（开机计数与颜色恢复默认）");
    Serial.println("  • 按板载 BOOT 键     : 切换预设颜色并自动保存到 NVS\n");
}

void handleSerialCommand(String cmd) {
    cmd.trim();
    if (cmd.length() == 0) return;

    String lower = cmd;
    lower.toLowerCase();

    if (lower == "help") {
        printHelp();
    } else if (lower == "log") {
        printLogFile();
    } else if (lower == "clearlog") {
        if (fsReady && LittleFS.remove(LOG_FILE_PATH)) {
            Serial.println("[FS] 已删除 /log.txt");
        } else {
            Serial.println("[FS] 日志不存在或删除失败");
        }
    } else if (lower == "reset") {
        prefs.begin(NVS_NAMESPACE, false);
        prefs.clear();
        prefs.end();
        bootCount = 0;
        curR = 255; curG = 100; curB = 0; curBri = 40;
        applyRgbLed();
        Serial.println("[NVS] 已清空所有保存的配置，按 RST 重启后开机计数将从 1 重新开始");
    } else if (lower.startsWith("rgb ")) {
        int r, g, b;
        if (sscanf(cmd.c_str() + 4, "%d %d %d", &r, &g, &b) == 3 &&
            r >= 0 && r <= 255 && g >= 0 && g <= 255 && b >= 0 && b <= 255) {
            curR = r; curG = g; curB = b;
            applyRgbLed();
            saveColorToNvs();
            Serial.printf("[NVS] 已保存颜色 RGB=(%u, %u, %u)，亮度=%u\n", curR, curG, curB, curBri);
        } else {
            Serial.println("[错误] 用法: rgb <r> <g> <b>（范围 0~255）");
        }
    } else if (lower.startsWith("bri ")) {
        int bri;
        if (sscanf(cmd.c_str() + 4, "%d", &bri) == 1 && bri >= 0 && bri <= 255) {
            curBri = bri;
            applyRgbLed();
            saveColorToNvs();
            Serial.printf("[NVS] 已保存亮度 Bri=%u\n", curBri);
        } else {
            Serial.println("[错误] 用法: bri <0-255>");
        }
    } else {
        Serial.printf("[提示] 未知指令 \"%s\"，输入 help 查看帮助\n", cmd.c_str());
    }
}

void setup() {
    Serial.begin(115200);
    Serial.setTimeout(20);

    unsigned long start = millis();
    while (!Serial && (millis() - start < 3000)) {
        delay(10);
    }

    pinMode(BOOT_BTN_PIN, INPUT_PULLUP);

    // 1. 从 NVS 恢复配置并让开机次数 +1
    loadAndIncrementNvs();
    applyRgbLed();

    // 2. 挂载 LittleFS（首次运行若未格式化会自动格式化）
    fsReady = LittleFS.begin(true);
    if (fsReady) {
        appendBootLog();
    }

    Serial.println("\n===================================================");
    Serial.println("  第 4 课：掉电记忆（NVS + LittleFS 文件系统）启动");
    Serial.println("===================================================");
    Serial.printf("  • 累计开机次数 : 第 %lu 次\n", bootCount);
    Serial.printf("  • 已恢复灯光   : RGB=(%u, %u, %u), 亮度=%u\n", curR, curG, curB, curBri);
    if (fsReady) {
        Serial.printf("  • LittleFS 状态: 已挂载 (已用 %u / 总计 %u 字节)\n",
                      LittleFS.usedBytes(), LittleFS.totalBytes());
    } else {
        Serial.println("  • LittleFS 状态: 挂载失败！");
    }
    printHelp();
}

void loop() {
    unsigned long now = millis();

    // 按 BOOT 键切换预设颜色并保存到 NVS
    if (checkButtonPressed(now)) {
        const ColorPreset &p = PRESETS[presetIndex];
        curR = p.r; curG = p.g; curB = p.b;
        presetIndex = (presetIndex + 1) % PRESET_COUNT;

        applyRgbLed();
        saveColorToNvs();
        Serial.printf("[按键] 切换为 %s RGB=(%u, %u, %u) 并已存入 NVS\n",
                      p.name, curR, curG, curB);
    }

    // 处理串口指令
    if (Serial.available() > 0) {
        String cmd = Serial.readStringUntil('\n');
        handleSerialCommand(cmd);
    }
}
