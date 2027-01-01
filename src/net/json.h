// A JSON text, read whole: what GitHub answers. Anything wrong in it, and it's nothing.
#pragma once
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "../common.h"

struct Json {
    enum Kind : u8 { NOTHING, TRUE, FALSE, NUMBER, TEXT, LIST, THINGS } kind = NOTHING;
    std::string text;  // TEXT, or a NUMBER as it's written
    std::vector<Json> list;
    std::vector<std::pair<std::string, Json>> things;

    const Json &operator[](const char *name) const {
        static const Json none;
        for (const auto &[k, v] : things) if (k == name) return v;
        return none;
    }
    bool is() const { return kind == TRUE; }
    u64 number() const { return kind == NUMBER ? strtoull(text.c_str(), nullptr, 10) : 0; }

    static Json read(const std::string &s) {
        const char *p = s.data(), *const end = p + s.size();
        Json v;
        if (!value(p, end, v, 0)) return {};
        blanks(p, end);
        return p == end ? v : Json{};
    }
    static std::string quoted(const std::string &s) {
        std::string to = "\"";
        for (const char c : s) {
            if (c == '"' || c == '\\') to += '\\', to += c;
            else if (c == '\n') to += "\\n";
            else if (c == '\t') to += "\\t";
            else if ((u8)c < 32) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c), to += b; }
            else to += c;
        }
        return to + "\"";
    }

private:
    static void blanks(const char *&p, const char *end) { while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++; }
    static bool word(const char *&p, const char *end, const char *w) {
        const size_t n = strlen(w);
        return (size_t)(end - p) >= n && !memcmp(p, w, n) && (p += n);
    }
    static bool hex(const char *&p, const char *end, u32 &v) {
        if (end - p < 4) return false;
        v = 0;
        for (int k = 0; k < 4; k++, p++) {
            const char c = *p | 32;
            if (*p >= '0' && *p <= '9') v = v << 4 | (u32)(*p - '0');
            else if (c >= 'a' && c <= 'f') v = v << 4 | (u32)(c - 'a' + 10);
            else return false;
        }
        return true;
    }
    static void letter(std::string &to, u32 c) {
        if (c < 0x80) to += (char)c;
        else if (c < 0x800) to += (char)(0xC0 | c >> 6), to += (char)(0x80 | (c & 63));
        else if (c < 0x10000) to += (char)(0xE0 | c >> 12), to += (char)(0x80 | (c >> 6 & 63)), to += (char)(0x80 | (c & 63));
        else to += (char)(0xF0 | c >> 18), to += (char)(0x80 | (c >> 12 & 63)), to += (char)(0x80 | (c >> 6 & 63)), to += (char)(0x80 | (c & 63));
    }
    static bool string(const char *&p, const char *end, std::string &to) {
        if (p == end || *p++ != '"') return false;
        for (; p < end && *p != '"';) {
            if (*p != '\\') { to += *p++; continue; }
            if (++p == end) return false;
            const char c = *p++;
            u32 v = 0, low = 0;
            switch (c) {
                case 'n': to += '\n'; break;
                case 't': to += '\t'; break;
                case 'r': to += '\r'; break;
                case 'b': to += '\b'; break;
                case 'f': to += '\f'; break;
                case 'u':
                    if (!hex(p, end, v)) return false;
                    if (v >= 0xD800 && v < 0xDC00) {  // (the first of two)
                        if (!word(p, end, "\\u") || !hex(p, end, low) || low < 0xDC00 || low > 0xDFFF) return false;
                        v = 0x10000 + ((v - 0xD800) << 10) + (low - 0xDC00);
                    }
                    letter(to, v);
                    break;
                default: to += c;
            }
        }
        return p < end && *p++ == '"';
    }
    static bool value(const char *&p, const char *end, Json &v, int depth) {
        blanks(p, end);
        if (p == end || depth > 40) return false;
        if (*p == '"') return v.kind = TEXT, string(p, end, v.text);
        if (word(p, end, "true")) return v.kind = TRUE, true;
        if (word(p, end, "false")) return v.kind = FALSE, true;
        if (word(p, end, "null")) return v.kind = NOTHING, true;
        if (*p == '-' || (*p >= '0' && *p <= '9')) {
            v.kind = NUMBER;
            while (p < end && (strchr("+-.eE", *p) ? *p != 0 : *p >= '0' && *p <= '9')) v.text += *p++;
            return true;
        }
        const char close = *p == '[' ? ']' : '}';
        if (*p != '[' && *p != '{') return false;
        v.kind = *p++ == '[' ? LIST : THINGS;
        for (blanks(p, end); p < end && *p != close;) {
            Json one;
            std::string name;
            if (v.kind == THINGS) {
                if (blanks(p, end), !string(p, end, name)) return false;
                if (blanks(p, end), p == end || *p++ != ':') return false;
            }
            if (!value(p, end, one, depth + 1)) return false;
            if (v.kind == LIST) v.list.push_back(std::move(one)); else v.things.push_back({std::move(name), std::move(one)});
            if (blanks(p, end), p == end) return false;
            if (*p == ',') {
                if (p++, blanks(p, end), p < end && *p == close) return false;  // (none after the last one)
            } else if (*p != close) return false;
        }
        return p < end && *p++ == close;
    }
};
