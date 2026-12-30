#pragma once
/**
 * ESP32-S3 可复用无线后台底座对外接口 (Web Admin + Web OTA + Wi-Fi AP+STA + 无线串口)
 *
 * 每一课的 src/main.cpp 只需 #include "web_admin.h" 并调用：
 *   - setup() 中：WebAdmin::init(...)
 *   - loop()  中：WebAdmin::tick()
 * 即可直接获得无线 OTA 刷机、网页无线串口调试与自动联网能力！
 */
#include <Arduino.h>
#include <functional>
#include "web_console.h"

namespace WebAdmin {

extern WebConsole console;

using CommandHook = std::function<bool(const String &rawCmd, const String &lowerCmd)>;
using LedHook     = std::function<void(bool on, uint8_t r, uint8_t g, uint8_t b, uint8_t bri)>;

void init(const char *versionLabel,
          CommandHook cmdHook = nullptr,
          LedHook ledHook = nullptr,
          const char *lessonHelp = nullptr);

void tick();
void clearWifiConfig();
void scheduleReboot(unsigned long delayMs, const char *reason);

}  // namespace WebAdmin
