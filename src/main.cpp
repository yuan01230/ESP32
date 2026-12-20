/**
 * 第 5 课：双核 FreeRTOS 与 8MB PSRAM 实战（YD-ESP32-S3-N16R8）
 *
 * 目标：
 *   1. 真正把 ESP32-S3 的 2 个 CPU 核心用起来：
 *      - Core 0：运行「状态监控任务 (monitorTask)」与「按键/串口输入任务 (inputTask)」
 *      - Core 1：运行「RGB 灯光动画任务 (ledTask)」
 *      - 串口打印各自运行的 CPU 核心编号（xPortGetCoreID()）
 *   2. 使用 FreeRTOS 队列（QueueHandle_t），实现 Core 0 向 Core 1 线程安全地发送切换指令
 *   3. 使用 ps_malloc() 申请 2MB 连续 PSRAM 缓冲区，全量写入并校验读回，验证无内存泄漏
 */
#include <Arduino.h>
#include <math.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>

// ===== 硬件引脚定义（YD-ESP32-S3）=====
constexpr uint8_t BOOT_BTN_PIN = 0;   // 板载 BOOT/USR 按键
constexpr uint8_t RGB_LED_PIN  = 48;  // 板载 WS2812 RGB 彩灯

// ===== 队列通信指令定义 =====
enum LedCmd : uint8_t {
    CMD_NEXT_MODE = 0,   // 切换到下一种灯效模式
    CMD_TOGGLE_PAUSE     // 暂停 / 恢复灯光动画
};

// ===== 灯光模式定义 =====
enum LedMode : uint8_t {
    MODE_RAINBOW = 0,    // 彩虹渐变
    MODE_BREATH  = 1,    // 冰蓝呼吸
    MODE_WARM    = 2,    // 暖白常亮
    MODE_COUNT   = 3
};

const char *modeName(LedMode m) {
    switch (m) {
        case MODE_RAINBOW: return "彩虹渐变";
        case MODE_BREATH:  return "冰蓝呼吸";
        case MODE_WARM:    return "暖白常亮";
        default:           return "未知";
    }
}

// ===== 全局共享句柄与只读状态 =====
QueueHandle_t ledQueue = nullptr;
volatile LedMode currentMode = MODE_RAINBOW;
volatile bool isLedPaused = false;

// ===== 复用第 3 课的 HSV 转 RGB 工具函数 =====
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
 * PSRAM 2MB 连续内存申请、全量读写校验与释放测试
 */
void runPsramTest() {
    constexpr size_t TEST_SIZE = 2 * 1024 * 1024;  // 2MB

    Serial.println("\n---------- 8MB PSRAM 2MB 读写校验测试 ----------");
    if (!psramFound()) {
        Serial.println("[PSRAM] 错误：未检测到 PSRAM！请检查 platformio.ini 配置。");
        return;
    }

    size_t freeBefore = ESP.getFreePsram();
    Serial.printf("[PSRAM] 申请前空闲: %u 字节 (%.2f MB)\n", freeBefore, freeBefore / 1048576.0f);

    uint8_t *buf = static_cast<uint8_t *>(ps_malloc(TEST_SIZE));
    if (buf == nullptr) {
        Serial.println("[PSRAM] 申请 2MB 内存失败！");
        Serial.println("------------------------------------------------\n");
        return;
    }

    size_t freeDuring = ESP.getFreePsram();
    Serial.printf("[PSRAM] 申请后空闲: %u 字节 (%.2f MB)，本次占用约 %u 字节\n",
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
    Serial.printf("[PSRAM] 2MB 读写校验完成，耗时 %lu ms，错误字节数: %u (%s)\n",
                  elapsed, errorCount, errorCount == 0 ? "PASS" : "FAIL");

    free(buf);
    size_t freeAfter = ESP.getFreePsram();
    Serial.printf("[PSRAM] 释放后空闲: %u 字节 (%.2f MB) -> %s\n",
                  freeAfter, freeAfter / 1048576.0f,
                  freeAfter == freeBefore ? "无内存泄漏 PASS" : "存在差异");

    Serial.println("------------------------------------------------\n");
}

/**
 * 任务 1（运行在 Core 0）：状态监控任务
 * 每 2 秒打印一次当前运行的 CPU 核心编号、内存与 PSRAM 余量、灯光状态
 */
void monitorTask(void *pvParameters) {
    (void)pvParameters;
    Serial.printf("[启动] monitorTask 已在 Core %d 启动\n", xPortGetCoreID());

    for (;;) {
        Serial.printf("[Core %d][监控] 运行: %lu s | 空闲RAM: %u B | 空闲PSRAM: %u B | 模式: %s (%s)\n",
                      xPortGetCoreID(),
                      millis() / 1000,
                      ESP.getFreeHeap(),
                      ESP.getFreePsram(),
                      modeName(currentMode),
                      isLedPaused ? "暂停" : "运行中");
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

/**
 * 任务 2（运行在 Core 1）：RGB 灯光动画任务
 * 从队列 ledQueue 接收切换/暂停指令，并以 50fps 更新板载 RGB 灯
 */
void ledTask(void *pvParameters) {
    (void)pvParameters;
    Serial.printf("[启动] ledTask     已在 Core %d 启动\n", xPortGetCoreID());

    float hue = 0.0f;
    float phase = 0.0f;
    LedCmd cmd;

    for (;;) {
        // 1. 非阻塞检查队列（等待时间设为 0，不卡顿 50fps 动画）
        if (xQueueReceive(ledQueue, &cmd, 0) == pdTRUE) {
            if (cmd == CMD_NEXT_MODE) {
                currentMode = static_cast<LedMode>((currentMode + 1) % MODE_COUNT);
                Serial.printf("[Core %d][灯光] 收到队列指令 -> 切换模式: %s\n",
                              xPortGetCoreID(), modeName(currentMode));
            } else if (cmd == CMD_TOGGLE_PAUSE) {
                isLedPaused = !isLedPaused;
                Serial.printf("[Core %d][灯光] 收到队列指令 -> 动画已%s\n",
                              xPortGetCoreID(), isLedPaused ? "暂停" : "恢复");
            }
        }

        // 2. 根据 currentMode 刷新板载 RGB 灯
        if (!isLedPaused) {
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
            } else {
                r = 28; g = 20; b = 10;
            }
            neopixelWrite(RGB_LED_PIN, r, g, b);
        }

        // 3. 挂起 20ms (50fps)，同时喂狗并让出 Core 1
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

/**
 * 任务 3（运行在 Core 0）：按键 + 串口输入任务（已帮你写好，作为队列发送端示范）
 * 按 BOOT 键或发串口指令时，向 ledQueue 发送指令交给 Core 1 的 ledTask 执行
 */
void inputTask(void *pvParameters) {
    (void)pvParameters;
    Serial.printf("[启动] inputTask   已在 Core %d 启动\n", xPortGetCoreID());

    int lastRaw = HIGH;
    int stableState = HIGH;
    unsigned long lastDebounce = 0;

    for (;;) {
        // 1. 检测板载 BOOT 键（30ms 软件消抖）
        int raw = digitalRead(BOOT_BTN_PIN);
        unsigned long now = millis();
        if (raw != lastRaw) {
            lastDebounce = now;
            lastRaw = raw;
        }
        if ((now - lastDebounce >= 30) && raw != stableState) {
            stableState = raw;
            if (stableState == LOW) {
                LedCmd cmd = CMD_NEXT_MODE;
                xQueueSend(ledQueue, &cmd, 0);
                Serial.printf("[Core %d][按键] BOOT 按下 -> 已向队列发送 CMD_NEXT_MODE\n",
                              xPortGetCoreID());
            }
        }

        // 2. 处理串口指令
        if (Serial.available() > 0) {
            String line = Serial.readStringUntil('\n');
            line.trim();
            line.toLowerCase();
            if (line == "next") {
                LedCmd cmd = CMD_NEXT_MODE;
                xQueueSend(ledQueue, &cmd, 0);
                Serial.printf("[Core %d][串口] 已向队列发送 CMD_NEXT_MODE\n", xPortGetCoreID());
            } else if (line == "p") {
                LedCmd cmd = CMD_TOGGLE_PAUSE;
                xQueueSend(ledQueue, &cmd, 0);
                Serial.printf("[Core %d][串口] 已向队列发送 CMD_TOGGLE_PAUSE\n", xPortGetCoreID());
            } else if (line == "psram") {
                runPsramTest();
            } else if (line == "help") {
                Serial.println("可用指令: next(切换灯效) | p(暂停/恢复) | psram(再跑一次2MB校验) | help");
            } else if (line.length() > 0) {
                Serial.printf("[提示] 未知指令 \"%s\"，支持: next / p / psram / help\n", line.c_str());
            }
        }

        vTaskDelay(pdMS_TO_TICKS(10));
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

    Serial.println("\n=======================================================");
    Serial.println("  第 5 课：双核 FreeRTOS 与 8MB PSRAM 实战 启动");
    Serial.println("=======================================================");
    Serial.printf("  • setup() 运行在 Core %d | 芯片主频: %u MHz\n",
                  xPortGetCoreID(), ESP.getCpuFreqMHz());
    Serial.printf("  • Flash: %.2f MB | PSRAM: %.2f MB\n",
                  ESP.getFlashChipSize() / 1048576.0f,
                  ESP.getPsramSize() / 1048576.0f);
    Serial.println("操作说明：按 BOOT 键或串口输入 next / p / psram / help");

    // 1. 开机自动执行一次 2MB PSRAM 读写校验
    runPsramTest();

    // 2. 创建 FreeRTOS 队列并启动双核任务
    ledQueue = xQueueCreate(8, sizeof(LedCmd));
    if (ledQueue == nullptr) {
        Serial.println("[错误] 创建队列失败！");
        return;
    }

    xTaskCreatePinnedToCore(monitorTask, "MonitorTask", 4096, nullptr, 1, nullptr, 0);
    xTaskCreatePinnedToCore(inputTask,   "InputTask",   4096, nullptr, 2, nullptr, 0);
    xTaskCreatePinnedToCore(ledTask,     "LedTask",     4096, nullptr, 2, nullptr, 1);
}

void loop() {
    // 所有业务已交给 FreeRTOS 双核任务处理，loop() 自身只需休眠让出 CPU
    vTaskDelay(pdMS_TO_TICKS(1000));
}
