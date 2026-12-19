/**
 * 第 3 课：非阻塞编程与 RGB 彩虹呼吸灯（YD-ESP32-S3）
 *
 * 目标：
 *   1. 全程在 loop() 中不使用 delay()，用 millis() 同时调度 3 个独立节奏的任务：
 *      - 任务 A（每 20ms / 50fps）：平滑更新 RGB 彩虹呼吸动画
 *      - 任务 B（每 1000ms / 1Hz）：定时打印运行心跳与芯片片内温度
 *      - 任务 C（实时响应 < 50ms）：按 BOOT 键瞬间暂停/恢复动画，或用串口发 p / fast / slow 控制
 *   2. 掌握 HSV 色彩空间转 RGB（60° 六区间彩虹色轮）
 */
#include <Arduino.h>
#include <math.h>

// ===== 硬件引脚定义（YD-ESP32-S3）=====
constexpr uint8_t BOOT_BTN_PIN = 0;   // 板载 BOOT/USR 按键
constexpr uint8_t RGB_LED_PIN  = 48;  // 板载 WS2812 RGB 彩灯

// ===== 非阻塞任务周期（毫秒）=====
constexpr unsigned long ANIM_INTERVAL_MS      = 20;    // 动画帧间隔：20ms = 50fps 丝滑刷新
constexpr unsigned long HEARTBEAT_INTERVAL_MS = 1000;  // 心跳日志间隔：1000ms = 每秒 1 次
constexpr unsigned long DEBOUNCE_MS           = 30;    // 按键消抖时间

// ===== 动画状态变量 =====
bool isPaused = false;                // 是否暂停动画
float hue = 0.0f;                     // 当前彩虹色相角度 (0.0 ~ 360.0)
float hueStep = 1.5f;                 // 每帧色相增加步长（可由串口 fast/slow 调整）
float breathPhase = 0.0f;             // 呼吸亮度正弦波相位 (弧度)

// ===== 非阻塞定时器时间戳 =====
unsigned long lastAnimTime      = 0;
unsigned long lastHeartbeatTime = 0;

// ===== 按键消抖状态（复用第 1 课原理，已封装为辅助函数）=====
int lastRawBtnState = HIGH;
int stableBtnState  = HIGH;
unsigned long lastDebounceTime = 0;

/**
 * 非阻塞检测 BOOT 键是否刚刚被按下（按下瞬间返回 true，其余时间返回 false）
 */
bool checkButtonPressed(unsigned long now) {
    int raw = digitalRead(BOOT_BTN_PIN);
    if (raw != lastRawBtnState) {
        lastDebounceTime = now;
        lastRawBtnState = raw;
    }
    if ((now - lastDebounceTime >= DEBOUNCE_MS) && raw != stableBtnState) {
        stableBtnState = raw;
        if (stableBtnState == LOW) {
            return true;  // 确认稳定按下，立刻触发一次
        }
    }
    return false;
}

/**
 * 将 HSV 色相 (0~360°) 与亮度 v (0~255，饱和度固定 100%) 转换为 RGB
 *
 * 彩虹色轮分成 6 个 60° 区间：
 *   0°~60°   (红 -> 黄): R = v,     G = rising,  B = 0
 *   60°~120° (黄 -> 绿): R = fall,  G = v,       B = 0
 *   120°~180°(绿 -> 青): R = 0,     G = v,       B = rising
 *   180°~240°(青 -> 蓝): R = 0,     G = fall,    B = v
 *   240°~300°(蓝 -> 紫): R = rising,G = 0,       B = v
 *   300°~360°(紫 -> 红): R = v,     G = 0,       B = fall
 */
void hsvToRgb(float h, uint8_t v, uint8_t &r, uint8_t &g, uint8_t &b) {
    // 把 h 规范到 [0, 360) 范围内
    while (h >= 360.0f) h -= 360.0f;
    while (h < 0.0f)    h += 360.0f;

    int sector = static_cast<int>(h / 60.0f);        // 所在区间：0 ~ 5
    float frac = (h / 60.0f) - sector;               // 区间内进度：0.0 ~ 1.0
    uint8_t rising  = static_cast<uint8_t>(v * frac);           // 渐亮分量 (0 -> v)
    uint8_t falling = static_cast<uint8_t>(v * (1.0f - frac));  // 渐暗分量 (v -> 0)

    switch (sector) {
        case 0: {
            r = v;
            g = rising;
            b = 0;
            break;
        }
        case 1: {
            r = falling;
            g = v;
            b = 0;
            break;
        }
        case 2: {
            r = 0;
            g = v;
            b = rising;
            break;
        }
        case 3: {
            r = 0;
            g = falling;
            b = v;
            break;
        }
        case 4: {
            r = rising;
            g = 0;
            b = v;
            break;
        }
        default: {
            r = v;
            g = 0;
            b = falling;
            break;
        }
    }
}

void setup() {
    Serial.begin(115200);
    Serial.setTimeout(20);  // 串口超时设短一点，绝不拖慢 50fps 动画

    unsigned long start = millis();
    while (!Serial && (millis() - start < 3000)) {
        delay(10);
    }

    pinMode(BOOT_BTN_PIN, INPUT_PULLUP);

    Serial.println("\n=============================================");
    Serial.println("  第 3 课：非阻塞编程与 RGB 彩虹呼吸灯 启动");
    Serial.println("=============================================");
    Serial.println("操作说明：");
    Serial.println("  • 按板载 BOOT 键：瞬间暂停 / 恢复彩虹呼吸灯");
    Serial.println("  • 串口输入 p    ：暂停 / 恢复");
    Serial.println("  • 串口输入 fast ：加速彩虹变色");
    Serial.println("  • 串口输入 slow ：放慢彩虹变色");
}

void loop() {
    unsigned long now = millis();

    // ===== 非阻塞任务 A：每 20ms (50fps) 更新彩虹呼吸灯 =====
    if (now - lastAnimTime >= ANIM_INTERVAL_MS) {
        lastAnimTime = now;
        if (!isPaused) {
            hue += hueStep;
            if (hue >= 360.0f) hue -= 360.0f;

            breathPhase += 0.05f;
            if (breathPhase >= 2.0f * M_PI) breathPhase -= 2.0f * M_PI;

            uint8_t brightness = static_cast<uint8_t>(16.0f + 12.0f * sinf(breathPhase));
            uint8_t r = 0, g = 0, b = 0;
            hsvToRgb(hue, brightness, r, g, b);
            neopixelWrite(RGB_LED_PIN, r, g, b);
        }
    }

    // ===== 非阻塞任务 B：每 1000ms (1Hz) 打印运行心跳与芯片温度 =====
    if (now - lastHeartbeatTime >= HEARTBEAT_INTERVAL_MS) {
        lastHeartbeatTime = now;
        float tempC = temperatureRead();
        Serial.printf("[心跳] 运行: %lu s | 状态: %s | 色相: %.1f° | 步长: %.1f | 芯片温度: %.1f°C\n",
                      now / 1000, isPaused ? "暂停" : "运行中", hue, hueStep, tempC);
    }

    // ===== 非阻塞任务 C：按键瞬间暂停/恢复 + 串口实时指令控制 =====
    if (checkButtonPressed(now)) {
        isPaused = !isPaused;
        Serial.printf("[按键] 动画已%s (当前色相: %.1f°)\n",
                      isPaused ? "暂停" : "恢复", hue);
    }

    if (Serial.available() > 0) {
        String cmd = Serial.readStringUntil('\n');
        cmd.trim();
        cmd.toLowerCase();
        if (cmd == "p") {
            isPaused = !isPaused;
            Serial.printf("[串口] 动画已%s\n", isPaused ? "暂停" : "恢复");
        } else if (cmd == "fast") {
            hueStep = 5.0f;
            Serial.println("[串口] 已切换为快速彩虹 (hueStep = 5.0)");
        } else if (cmd == "slow") {
            hueStep = 0.8f;
            Serial.println("[串口] 已切换为慢速彩虹 (hueStep = 0.8)");
        } else if (cmd.length() > 0) {
            Serial.printf("[提示] 未知指令 \"%s\"，支持: p / fast / slow\n", cmd.c_str());
        }
    }
}
