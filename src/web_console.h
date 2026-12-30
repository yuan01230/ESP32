#pragma once
#include <Arduino.h>
#include <stdarg.h>

/**
 * 无线串口日志环形缓冲区
 * 同时镜像输出到硬件 USB Serial 和网页端控制台（增量拉取）
 */
class WebConsole {
public:
    static constexpr size_t MAX_LINES = 100;
    static constexpr size_t MAX_LINE_LEN = 220;

    void println(const char *msg) {
        if (!msg) return;
        Serial.println(msg);
        pushLine(msg);
    }

    void println(const String &msg) {
        println(msg.c_str());
    }

    void printf(const char *fmt, ...) {
        char buf[MAX_LINE_LEN];
        va_list args;
        va_start(args, fmt);
        vsnprintf(buf, sizeof(buf), fmt, args);
        va_end(args);

        // 去掉末尾换行，统一按行入队
        size_t len = strlen(buf);
        while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) {
            buf[--len] = '\0';
        }
        Serial.println(buf);
        pushLine(buf);
    }

    void clear() {
        count_ = 0;
        head_ = 0;
    }

    uint32_t latestSeq() const {
        return nextSeq_;
    }

    /**
     * 导出 seq > sinceSeq 的增量日志 JSON
     * 格式: {"seq":12,"lines":[{"seq":11,"t":1234,"m":"..."}]}
     */
    String toJsonSince(uint32_t sinceSeq) const {
        String out;
        out.reserve(2048);
        out += "{\"seq\":";
        out += String(nextSeq_);
        out += ",\"lines\":[";

        bool first = true;
        size_t startIdx = (head_ + MAX_LINES - count_) % MAX_LINES;
        for (size_t i = 0; i < count_; ++i) {
            const Entry &e = entries_[(startIdx + i) % MAX_LINES];
            if (e.seq <= sinceSeq) continue;

            if (!first) out += ',';
            first = false;
            out += "{\"seq\":";
            out += String(e.seq);
            out += ",\"t\":";
            out += String(e.timestampMs);
            out += ",\"m\":\"";
            appendJsonEscaped(out, e.text);
            out += "\"}";
        }
        out += "]}";
        return out;
    }

private:
    struct Entry {
        uint32_t seq;
        unsigned long timestampMs;
        char text[MAX_LINE_LEN];
    };

    Entry entries_[MAX_LINES] = {};
    size_t head_ = 0;
    size_t count_ = 0;
    uint32_t nextSeq_ = 0;

    void pushLine(const char *msg) {
        Entry &e = entries_[head_];
        e.seq = ++nextSeq_;
        e.timestampMs = millis();
        strncpy(e.text, msg, MAX_LINE_LEN - 1);
        e.text[MAX_LINE_LEN - 1] = '\0';

        head_ = (head_ + 1) % MAX_LINES;
        if (count_ < MAX_LINES) {
            ++count_;
        }
    }

    static void appendJsonEscaped(String &dst, const char *src) {
        for (; *src; ++src) {
            unsigned char c = static_cast<unsigned char>(*src);
            switch (c) {
                case '\"': dst += "\\\""; break;
                case '\\': dst += "\\\\"; break;
                case '\b': dst += "\\b";  break;
                case '\f': dst += "\\f";  break;
                case '\n': dst += "\\n";  break;
                case '\r': dst += "\\r";  break;
                case '\t': dst += "\\t";  break;
                default:
                    if (c < 0x20) {
                        char hex[7];
                        snprintf(hex, sizeof(hex), "\\u%04x", c);
                        dst += hex;
                    } else {
                        dst += static_cast<char>(c);
                    }
                    break;
            }
        }
    }
};
