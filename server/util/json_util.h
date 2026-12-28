#ifndef JSON_UTIL_H
#define JSON_UTIL_H

#include <cstdio>
#include <string>

// 极简 JSON 工具：只处理"扁平对象里的字符串字段"，够本 demo 用。
// 生产可用 nlohmann/json 替换。

inline std::string json_escape(const std::string &s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b";  break;
        case '\f': out += "\\f";  break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        default:
            if (c < 0x20) {
                char buf[8];
                snprintf(buf, sizeof(buf), "\\u%04x", (unsigned)c);
                out += buf;
            } else {
                out += (char)c;
            }
        }
    }
    return out;
}

// 从扁平 JSON 对象取字符串字段：{"username":"a","password":"b"}
inline bool json_get_string(const std::string &body, const std::string &key, std::string &out) {
    std::string pat = "\"" + key + "\"";
    size_t pos = body.find(pat);
    if (pos == std::string::npos) return false;
    pos = body.find(':', pos + pat.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < body.size() &&
           (body[pos] == ' ' || body[pos] == '\t' || body[pos] == '\n' || body[pos] == '\r'))
        ++pos;
    if (pos >= body.size() || body[pos] != '"') return false;
    ++pos;
    out.clear();
    while (pos < body.size()) {
        char c = body[pos++];
        if (c == '"') return true;
        if (c == '\\') {
            if (pos >= body.size()) return false;
            char e = body[pos++];
            switch (e) {
            case '"':  out += '"';  break;
            case '\\': out += '\\'; break;
            case '/':  out += '/';  break;
            case 'b':  out += '\b'; break;
            case 'f':  out += '\f'; break;
            case 'n':  out += '\n'; break;
            case 'r':  out += '\r'; break;
            case 't':  out += '\t'; break;
            case 'u': {
                if (pos + 4 > body.size()) return false;
                unsigned int cp = 0;
                for (int i = 0; i < 4; ++i) {
                    char h = body[pos++];
                    cp <<= 4;
                    if (h >= '0' && h <= '9')      cp |= (unsigned)(h - '0');
                    else if (h >= 'a' && h <= 'f') cp |= (unsigned)(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') cp |= (unsigned)(h - 'A' + 10);
                    else return false;
                }
                if (cp < 0x80) out += (char)cp;
                else out += '?';
                break;
            }
            default: out += e; break;
            }
        } else {
            out += c;
        }
    }
    return false;
}

#endif
