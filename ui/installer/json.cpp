// json.cpp - a strict recursive-descent JSON reader (RFC 8259), with a depth limit so a hostile file cannot
// exhaust the stack.
#include "json.h"

#include <cstdio>
#include <cstdlib>

namespace fas {

const Json* Json::Find(std::string_view key) const {
    // A key given twice: the LAST one counts, as Python's json (package.py) reads it, so that the setup and the
    // publishing tools never see two different values in one file.
    if (type != Object) return nullptr;
    for (auto it = obj.rbegin(); it != obj.rend(); ++it)
        if (it->first == key) return &it->second;
    return nullptr;
}

std::string Json::Str(std::string_view key, std::string_view def) const {
    const Json* j = Find(key);
    return (j && j->type == String) ? j->str : std::string(def);
}

int64_t Json::Int(std::string_view key, int64_t def) const {
    const Json* j = Find(key);
    return (j && j->type == Number && j->whole) ? j->i : def;
}

namespace {

struct Parser {
    std::string_view s;
    size_t p = 0;
    std::string err;

    bool Fail(const char* what) {
        if (err.empty()) err = std::string(what) + " at byte " + std::to_string(p);
        return false;
    }
    void Space() {
        while (p < s.size() && (s[p] == ' ' || s[p] == '\t' || s[p] == '\n' || s[p] == '\r')) ++p;
    }
    bool Lit(std::string_view w) {
        if (s.substr(p, w.size()) != w) return false;
        p += w.size();
        return true;
    }
    static void PutUtf8(std::string& o, uint32_t c) {
        if (c < 0x80) o += (char)c;
        else if (c < 0x800) { o += (char)(0xC0 | (c >> 6)); o += (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { o += (char)(0xE0 | (c >> 12)); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
        else { o += (char)(0xF0 | (c >> 18)); o += (char)(0x80 | ((c >> 12) & 63)); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
    }
    bool Hex4(uint32_t& v) {
        if (p + 4 > s.size()) return Fail("short \\u escape");
        v = 0;
        for (int k = 0; k < 4; ++k) {
            char c = s[p++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
            else return Fail("bad \\u escape");
        }
        return true;
    }
    bool Str(std::string& o) {
        if (p >= s.size() || s[p] != '"') return Fail("expected a string");
        ++p;
        while (p < s.size()) {
            unsigned char c = (unsigned char)s[p++];
            if (c == '"') return true;
            if (c < 0x20) return Fail("control character in a string");
            if (c != '\\') { o += (char)c; continue; }
            if (p >= s.size()) break;
            char e = s[p++];
            switch (e) {
                case '"': o += '"'; break;
                case '\\': o += '\\'; break;
                case '/': o += '/'; break;
                case 'b': o += '\b'; break;
                case 'f': o += '\f'; break;
                case 'n': o += '\n'; break;
                case 'r': o += '\r'; break;
                case 't': o += '\t'; break;
                case 'u': {
                    uint32_t v;
                    if (!Hex4(v)) return false;
                    if (v >= 0xD800 && v < 0xDC00 && p + 6 <= s.size() && s[p] == '\\' && s[p + 1] == 'u') {
                        p += 2;
                        uint32_t lo;
                        if (!Hex4(lo)) return false;
                        if (lo >= 0xDC00 && lo < 0xE000) v = 0x10000 + ((v - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    PutUtf8(o, v);
                    break;
                }
                default: return Fail("bad escape");
            }
        }
        return Fail("unterminated string");
    }
    size_t nodes = 0;
    bool Value(Json& v, int depth) {
        if (depth > 64) return Fail("nested too deep");
        // (a cap on values, so that a file of "[[],[],...]" cannot ask for gigabytes: a pack list of 600,000 files
        // holds about 2.4 million values)
        if (++nodes > 4000000) return Fail("too many values");
        Space();
        if (p >= s.size()) return Fail("unexpected end");
        char c = s[p];
        if (c == '{') {
            v.type = Json::Object;
            ++p;
            Space();
            if (p < s.size() && s[p] == '}') { ++p; return true; }
            for (;;) {
                Space();
                std::string k;
                if (!Str(k)) return false;
                Space();
                if (p >= s.size() || s[p] != ':') return Fail("expected ':'");
                ++p;
                v.obj.emplace_back(std::move(k), Json{});
                if (!Value(v.obj.back().second, depth + 1)) return false;
                Space();
                if (p < s.size() && s[p] == ',') { ++p; continue; }
                if (p < s.size() && s[p] == '}') { ++p; return true; }
                return Fail("expected ',' or '}'");
            }
        }
        if (c == '[') {
            v.type = Json::Array;
            ++p;
            Space();
            if (p < s.size() && s[p] == ']') { ++p; return true; }
            for (;;) {
                v.arr.emplace_back();
                if (!Value(v.arr.back(), depth + 1)) return false;
                Space();
                if (p < s.size() && s[p] == ',') { ++p; continue; }
                if (p < s.size() && s[p] == ']') { ++p; return true; }
                return Fail("expected ',' or ']'");
            }
        }
        if (c == '"') { v.type = Json::String; return Str(v.str); }
        if (Lit("true")) { v.type = Json::Bool; v.b = true; return true; }
        if (Lit("false")) { v.type = Json::Bool; v.b = false; return true; }
        if (Lit("null")) { v.type = Json::Null; return true; }
        if (c == '-' || (c >= '0' && c <= '9')) {
            size_t start = p;
            bool whole = true;
            if (s[p] == '-') ++p;
            while (p < s.size() && s[p] >= '0' && s[p] <= '9') ++p;
            if (p < s.size() && (s[p] == '.' || s[p] == 'e' || s[p] == 'E')) {
                whole = false;
                while (p < s.size() && (s[p] == '.' || s[p] == 'e' || s[p] == 'E' || s[p] == '+' || s[p] == '-' || (s[p] >= '0' && s[p] <= '9'))) ++p;
            }
            std::string t(s.substr(start, p - start));
            if (t == "-" || t.empty()) return Fail("bad number");
            v.type = Json::Number;
            v.num = strtod(t.c_str(), nullptr);
            v.whole = whole && t.size() < 19;
            if (v.whole) v.i = strtoll(t.c_str(), nullptr, 10);
            return true;
        }
        return Fail("unexpected character");
    }
};

}  // namespace

bool ParseJson(std::string_view text, Json& out, std::string& err) {
    Parser ps{text};
    // A byte-order mark at the start is allowed and skipped.
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) ps.p = 3;
    out = Json{};
    if (!ps.Value(out, 0)) { err = ps.err; return false; }
    ps.Space();
    if (ps.p != text.size()) { err = "text after the value at byte " + std::to_string(ps.p); return false; }
    return true;
}

std::string Quote(std::string_view s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        if (c == '"') o += "\\\"";
        else if (c == '\\') o += "\\\\";
        else if (c == '\n') o += "\\n";
        else if (c == '\r') o += "\\r";
        else if (c == '\t') o += "\\t";
        else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += (char)c;
    }
    return o + "\"";
}

std::string WriteJson(const Json& v, int depth) {
    switch (v.type) {
        case Json::Null: return "null";
        case Json::Bool: return v.b ? "true" : "false";
        case Json::Number: {
            if (v.whole) return std::to_string(v.i);
            char b[40];
            snprintf(b, sizeof b, "%.17g", v.num);
            return b;
        }
        case Json::String: return Quote(v.str);
        case Json::Array: {
            // A long list under the top level (a pack's files) gets one item per line, so it reads and diffs well.
            bool lines = depth == 1 && v.arr.size() > 4;
            std::string o = lines ? "[\n    " : "[";
            for (size_t k = 0; k < v.arr.size(); ++k) o += (k ? (lines ? ",\n    " : ", ") : "") + WriteJson(v.arr[k], depth + 1);
            return o + (lines ? "\n  ]" : "]");
        }
        case Json::Object: {
            std::string sep = depth == 0 ? "\n  " : " ";
            std::string o = "{";
            for (size_t k = 0; k < v.obj.size(); ++k)
                o += (k ? "," : "") + sep + Quote(v.obj[k].first) + ": " + WriteJson(v.obj[k].second, depth + 1);
            return o + (depth == 0 ? "\n}" : " }");
        }
    }
    return "null";
}

}  // namespace fas
