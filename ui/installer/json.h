// json.h - a small JSON reader for manifest.json, pack.json and the setup's own records, and a quoting helper
// for writing them. Numbers that are whole are kept as 64-bit integers too, so byte counts of 30 GB stay exact.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fas {

struct Json {
    enum Type { Null, Bool, Number, String, Array, Object } type = Null;
    bool b = false;
    double num = 0;
    int64_t i = 0;
    bool whole = false;
    std::string str;
    std::vector<Json> arr;
    std::vector<std::pair<std::string, Json>> obj;

    const Json* Find(std::string_view key) const;
    std::string Str(std::string_view key, std::string_view def = "") const;
    int64_t Int(std::string_view key, int64_t def = -1) const;
};

bool ParseJson(std::string_view text, Json& out, std::string& err);
// A JSON string literal, with its quotes.
std::string Quote(std::string_view s);
// A value written back as text (objects keep their key order), one key per line at the top level.
std::string WriteJson(const Json& v, int depth = 0);

}  // namespace fas
