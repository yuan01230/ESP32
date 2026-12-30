/**
 * 第 5 课：双核 FreeRTOS 与 8MB PSRAM 实战（融合 Web Admin 无线后台底座）
 *
 * 架构亮点：
 *   - 底座层 (web_admin.h)：提供 Wi-Fi AP+STA 自动联网、Web OTA 无线升级与网页无线串口调试台
 *   - 业务层 (本文件)：
 *       1. Core 0 运行 monitorTask（状态监控任务），定时输出 CPU 核心编号与内存/PSRAM 状态
 *       2. Core 1 运行 ledTask（50fps RGB 动画任务），通过 FreeRTOS 队列 (QueueHandle_t) 接收跨核指令
 *       3. runPsramTest() 使用 ps_malloc() 申请 2MB 连续 PSRAM 缓冲区，全量读写校验并验证零泄漏
 *       4. 板载 BOOT 键（Core 0 inputTask）与网页无线串口均可向队列投递指令，无需插 USB 线即可全流程调试！
 */
#include <Arduino.h>
#include <math.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>

#include "web_admin.h"

// ===== 硬件引脚定义（YD-ESP32-S3）=====
constexpr uint8_t BOOT_BTN_PIN = 0;   // 板载 BOOT/USR 按键
constexpr uint8_t RGB_LED_PIN  = 48;  // 板载 WS2812 RGB 彩灯

// ===== 跨核队列消息结构体 =====
enum LedAction : uint8_t {
    ACT_NEXT_MODE = 0,   // 循环切换预设动画模式
    ACT_TOGGLE_PAUSE,    // 暂停 / 恢复动画
    ACT_SET_CUSTOM,      // 网页取色器或 rgb 指令设置的自定义颜色
    ACT_TURN_OFF         // 关灯
};

struct LedMsg {
    LedAction action;
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t bri;
};

// ===== 灯光模式定义 =====
enum LedMode : uint8_t {
    MODE_RAINBOW = 0,    // 彩虹渐变
    MODE_BREATH  = 1,    // 冰蓝呼吸
    MODE_WARM    = 2,    // 暖白常亮
    MODE_CUSTOM  = 3,    // 网页/命令自定义颜色
    MODE_OFF     = 4
};

const char *modeName(LedMode m) {
    switch (m) {
        case MODE_RAINBOW: return "彩虹渐变";
        case MODE_BREATH:  return "冰蓝呼吸";
        case MODE_WARM:    return "暖白常亮";
        case MODE_CUSTOM:  return "自定义色";
        case MODE_OFF:     return "已关灯";
        default:           return "未知";
    }
}

// ===== 全局句柄与状态 =====
QueueHandle_t ledQueue = nullptr;
volatile LedMode currentMode = MODE_RAINBOW;
volatile bool isLedPaused = false;
volatile bool monitorLogEnabled = true;  // 可通过串口/网页 hb 指令开关周期监控日志

using WebAdmin::console;

// ===== HSV 转 RGB 工具函数 =====
void hsvToRgb(float h, uint8_t v, uint8_t &r, uint8_t &g, uint8_t &b) {
    while (h >= 360.0f) h -= 360.0f;
    while (h < 0.0f)    h += 360.0f;
    int sector = static_cast<int>(h / 60.0f);
    float frac = (h / 60.0f) - sector;
    uint8_t rising  = static_cast<uint8_t>(v * frac);
    uint8_t falling = static_cast<uint8_t>(v * (1.0f - frac));
    switch (sector) {
        case 0:  r = v;       g = rising;  b = 0;       break;
        case 1:  r = falling; g = v;       b = 0;       break;
        case 2:  r = 0;       g = v;       b = rising;  break;
        case 3:  r = 0;       g = falling; b = v;       break;
        case 4:  r = rising;  g = 0;       b = v;       break;
        default: r = v;       g = 0;       b = falling; break;
    }
}

/**
 * 8MB PSRAM 实战：申请 2MB 连续缓冲区，全量写入特征值、逐字节校验并释放
 */
void runPsramTest() {
    constexpr size_t TEST_SIZE = 2 * 1024 * 1024;  // 2MB

    console.println("---------- 8MB PSRAM 2MB 读写校验测试 ----------");
    if (!psramFound()) {
        console.println("[PSRAM] 错误：未检测到 PSRAM！请检查 platformio.ini 配置。");
        return;
    }

    size_t freeBefore = ESP.getFreePsram();
    console.printf("[PSRAM] 申请前空闲: %u 字节 (%.2f MB)", freeBefore, freeBefore / 1048576.0f);

    uint8_t *buf = static_cast<uint8_t *>(ps_malloc(TEST_SIZE));
    if (buf == nullptr) {
        console.println("[PSRAM] 申请 2MB 内存失败！");
        console.println("------------------------------------------------");
        return;
    }

    size_t freeDuring = ESP.getFreePsram();
    console.printf("[PSRAM] 申请后空闲: %u 字节 (%.2f MB)，本次占用约 %u 字节",
                   freeDuring, freeDuring / 1048576.0f, freeBefore - freeDuring);

    unsigned long t0 = millis();
    for (size_t i = 0; i < TEST_SIZE; ++i) {
        buf[i] = static_cast<uint8_t>((i * 31 + 17) & 0xFF);
    }

    size_t errorCount = 0;
    for (size_t i = 0; i < TEST_SIZE; ++i) {
        uint8_t expected = static_cast<uint8_t>((i * 31 + 17) & 0xFF);
        if (buf[i] != expected) {
            ++errorCount;
        }
    }
    unsigned long elapsed = millis() - t0;
    console.printf("[PSRAM] 2MB 读写校验完成，耗时 %lu ms，错误字节数: %u (%s)",
                   elapsed, errorCount, errorCount == 0 ? "PASS" : "FAIL");

    free(buf);
    size_t freeAfter = ESP.getFreePsram();
    console.printf("[PSRAM] 释放后空闲: %u 字节 (%.2f MB) -> %s",
                   freeAfter, freeAfter / 1048576.0f,
                   freeAfter == freeBefore ? "无内存泄漏 PASS" : "存在轻微浮动");
    console.println("------------------------------------------------");
}

/**
 * 任务 1（绑定 Core 0）：状态监控任务
 * 每 3 秒向无线串口 + USB 串口打印当前 CPU 核心编号、RAM/PSRAM 余量与灯光状态
 */
void monitorTask(void *pvParameters) {
    (void)pvParameters;
    console.printf("[启动] monitorTask 已在 Core %d 启动", xPortGetCoreID());

    for (;;) {
        if (monitorLogEnabled) {
            console.printf("[Core %d][监控] 运行: %lu s | 空闲RAM: %u B | 空闲PSRAM: %u B | 模式: %s (%s)",
                           xPortGetCoreID(),
                           millis() / 1000,
                           ESP.getFreeHeap(),
                           ESP.getFreePsram(),
                           modeName(currentMode),
                           isLedPaused ? "暂停" : "运行中");
        }
        vTaskDelay(pdMS_TO_TICKS(3000));
    }
}

/**
 * 任务 2（绑定 Core 1）：RGB 灯光动画任务
 * 从 FreeRTOS 队列 ledQueue 非阻塞接收指令，并以 50fps 刷新板载 WS2812 彩灯
 */
void ledTask(void *pvParameters) {
    (void)pvParameters;
    console.printf("[启动] ledTask     已在 Core %d 启动", xPortGetCoreID());

    float hue = 0.0f;
    float phase = 0.0f;
    uint8_t customR = 0, customG = 255, customB = 128, customBri = 40;
    LedMsg msg;

    for (;;) {
        if (xQueueReceive(ledQueue, &msg, 0) == pdTRUE) {
            if (msg.action == ACT_NEXT_MODE) {
                // 在前 3 种预设动画模式间循环切换
                uint8_t next = (currentMode >= MODE_WARM) ? MODE_RAINBOW : (currentMode + 1);
                currentMode = static_cast<LedMode>(next);
                isLedPaused = false;
                console.printf("[Core %d][灯光] 收到队列指令 -> 切换模式: %s",
                               xPortGetCoreID(), modeName(currentMode));
            } else if (msg.action == ACT_TOGGLE_PAUSE) {
                isLedPaused = !isLedPaused;
                console.printf("[Core %d][灯光] 收到队列指令 -> 动画已%s",
                               xPortGetCoreID(), isLedPaused ? "暂停" : "恢复");
            } else if (msg.action == ACT_SET_CUSTOM) {
                customR = msg.r; customG = msg.g; customB = msg.b; customBri = msg.bri;
                currentMode = MODE_CUSTOM;
                isLedPaused = false;
                console.printf("[Core %d][灯光] 收到队列指令 -> 自定义色 RGB=(%u,%u,%u) Bri=%u",
                               xPortGetCoreID(), customR, customG, customB, customBri);
            } else if (msg.action == ACT_TURN_OFF) {
                currentMode = MODE_OFF;
                neopixelWrite(RGB_LED_PIN, 0, 0, 0);
                console.printf("[Core %d][灯光] 收到队列指令 -> 已关灯", xPortGetCoreID());
            }
        }

        if (!isLedPaused && currentMode != MODE_OFF) {
            uint8_t r = 0, g = 0, b = 0;
            if (currentMode == MODE_RAINBOW) {
                hue += 2.0f;
                if (hue >= 360.0f) hue -= 360.0f;
                hsvToRgb(hue, 28, r, g, b);
            } else if (currentMode == MODE_BREATH) {
                phase += 0.06f;
                if (phase >= 2.0f * M_PI) phase -= 2.0f * M_PI;
                uint8_t bri = static_cast<uint8_t>(16.0f + 14.0f * sinf(phase));
                r = 0; g = bri / 2; b = bri;
            } else if (currentMode == MODE_WARM) {
                r = 28; g = 20; b = 10;
            } else if (currentMode == MODE_CUSTOM) {
                r = static_cast<uint8_t>((customR * customBri) / 255);
                g = static_cast<uint8_t>((customG * customBri) / 255);
                b = static_cast<uint8_t>((customB * customBri) / 255);
            }
            neopixelWrite(RGB_LED_PIN, r, g, b);
        }

        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

/**
 * 任务 3（绑定 Core 0）：板载 BOOT 按键任务
 * 短按：向队列发送切换灯效指令；长按 5 秒：清空已保存的路由 Wi-Fi 配置
 */
void buttonTask(void *pvParameters) {
    (void)pvParameters;
    console.printf("[启动] buttonTask  已在 Core %d 启动", xPortGetCoreID());

    int lastRaw = HIGH;
    int stableState = HIGH;
    unsigned long lastDebounce = 0;
    unsigned long pressStart = 0;
    bool longTriggered = false;

    for (;;) {
        int raw = digitalRead(BOOT_BTN_PIN);
        unsigned long now = millis();
        if (raw != lastRaw) {
            lastDebounce = now;
            lastRaw = raw;
        }
        if ((now - lastDebounce >= 30) && raw != stableState) {
            stableState = raw;
            if (stableState == LOW) {
                pressStart = now;
                longTriggered = false;
            } else if (!longTriggered) {
                LedMsg msg{ACT_NEXT_MODE, 0, 0, 0, 0};
                xQueueSend(ledQueue, &msg, 0);
                console.printf("[Core %d][按键] BOOT 短按 -> 已向队列发送 ACT_NEXT_MODE",
                               xPortGetCoreID());
            }
        }
        if (stableState == LOW && !longTriggered && (now - pressStart >= 5000)) {
            longTriggered = true;
            WebAdmin::clearWifiConfig();
            console.printf("[Core %d][按键] BOOT 长按 5 秒 -> 已清空路由 Wi-Fi 配置",
                           xPortGetCoreID());
        }
        vTaskDelay(pdMS_TO_TICKS(15));
    }
}

/**
 * 第 5 课专属串口/网页指令处理钩子
 */
bool handleLesson5Command(const String &rawCmd, const String &lower) {
    (void)rawCmd;
    if (lower == "next") {
        LedMsg msg{ACT_NEXT_MODE, 0, 0, 0, 0};
        xQueueSend(ledQueue, &msg, 0);
        console.printf("[Core %d][指令] 已向队列发送 ACT_NEXT_MODE", xPortGetCoreID());
        return true;
    }
    if (lower == "p") {
        LedMsg msg{ACT_TOGGLE_PAUSE, 0, 0, 0, 0};
        xQueueSend(ledQueue, &msg, 0);
        console.printf("[Core %d][指令] 已向队列发送 ACT_TOGGLE_PAUSE", xPortGetCoreID());
        return true;
    }
    if (lower == "psram") {
        runPsramTest();
        return true;
    }
    if (lower == "hb") {
        monitorLogEnabled = !monitorLogEnabled;
        console.printf("[监控] Core 0 周期监控日志已%s", monitorLogEnabled ? "开启" : "静音");
        return true;
    }
    return false;  // 其余通用指令 (help / info / wifi / rgb / bri / off / reboot) 交给底座处理
}

/**
 * 网页取色器与底座 rgb/off 指令回调 -> 统一走 FreeRTOS 队列发给 Core 1 的 ledTask
 */
void handleLedFromWeb(bool on, uint8_t r, uint8_t g, uint8_t b, uint8_t bri) {
    if (!ledQueue) return;
    LedMsg msg = on ? LedMsg{ACT_SET_CUSTOM, r, g, b, bri}
                    : LedMsg{ACT_TURN_OFF, 0, 0, 0, 0};
    xQueueSend(ledQueue, &msg, 0);
}

void setup() {
    Serial.begin(115200);
    Serial.setTimeout(20);

    unsigned long start = millis();
    while (!Serial && (millis() - start < 2000)) {
        delay(10);
    }

    pinMode(BOOT_BTN_PIN, INPUT_PULLUP);

    console.println("===========================================================");
    console.println("  第 5 课：双核 FreeRTOS + 8MB PSRAM (含无线后台底座) 启动");
    console.println("===========================================================");
    console.printf("  • setup() 运行在 Core %d | 主频: %u MHz | Flash: %.2f MB | PSRAM: %.2f MB",
                   xPortGetCoreID(), ESP.getCpuFreqMHz(),
                   ESP.getFlashChipSize() / 1048576.0f,
                   ESP.getPsramSize() / 1048576.0f);

    // 1. 创建跨核通信队列
    ledQueue = xQueueCreate(8, sizeof(LedMsg));
    if (ledQueue == nullptr) {
        console.println("[错误] 创建 FreeRTOS 队列失败！");
        return;
    }

    // 2. 启动无线管理后台底座（自动连路由 + Web OTA + 无线串口）
    const char *lesson5Help =
        "第 5 课专属指令：\n"
        "  next              - 通过队列切换灯效模式 (彩虹/冰蓝呼吸/暖白)\n"
        "  p                 - 通过队列暂停/恢复灯光动画\n"
        "  psram             - 执行 2MB PSRAM 全量读写与零泄漏校验\n"
        "  hb                - 开启/静音 Core 0 周期监控日志";
    WebAdmin::init("v1.2.0-lesson05-freertos", handleLesson5Command, handleLedFromWeb, lesson5Help);

    // 3. 开机自动执行一次 2MB PSRAM 读写校验（结果直接进入无线串口缓冲，连上网页即可回看！）
    runPsramTest();

    // 4. 将 FreeRTOS 任务分别绑定到 Core 0 和 Core 1
    xTaskCreatePinnedToCore(monitorTask, "MonitorTask", 4096, nullptr, 1, nullptr, 0);
    xTaskCreatePinnedToCore(buttonTask,  "ButtonTask",  4096, nullptr, 2, nullptr, 0);
    xTaskCreatePinnedToCore(ledTask,     "LedTask",     4096, nullptr, 2, nullptr, 1);
}

void loop() {
    // 处理 HTTP 请求、无线串口、OTA 与 USB 串口，随后挂起 5ms 让出 CPU
    WebAdmin::tick();
    vTaskDelay(pdMS_TO_TICKS(5));
}
