#pragma once
// Minimal JSON parser for PTZControlWS
// Supports basic JSON parsing for our command protocol

#include <string>
#include <map>
#include <vector>
#include <sstream>
#include <cctype>

class JSON {
public:
    enum Type { Null, Bool, Number, String, Array, Object };
    
    Type type = Null;
    bool boolValue = false;
    double numberValue = 0;
    std::string stringValue;
    std::vector<JSON> arrayValue;
    std::map<std::string, JSON> objectValue;

    JSON() = default;
    JSON(bool b) : type(Bool), boolValue(b) {}
    JSON(int n) : type(Number), numberValue(n) {}
    JSON(double n) : type(Number), numberValue(n) {}
    JSON(const std::string& s) : type(String), stringValue(s) {}
    JSON(const char* s) : type(String), stringValue(s) {}

    // Access operators
    JSON& operator[](const std::string& key) {
        if (type != Object) { type = Object; objectValue.clear(); }
        return objectValue[key];
    }
    
    const JSON& operator[](const std::string& key) const {
        static JSON null;
        auto it = objectValue.find(key);
        return it != objectValue.end() ? it->second : null;
    }

    bool contains(const std::string& key) const {
        return type == Object && objectValue.find(key) != objectValue.end();
    }

    std::string get_string(const std::string& key, const std::string& def = "") const {
        if (!contains(key)) return def;
        const auto& v = objectValue.at(key);
        return v.type == String ? v.stringValue : def;
    }

    int get_int(const std::string& key, int def = 0) const {
        if (!contains(key)) return def;
        const auto& v = objectValue.at(key);
        return v.type == Number ? (int)v.numberValue : def;
    }

    bool get_bool(const std::string& key, bool def = false) const {
        if (!contains(key)) return def;
        const auto& v = objectValue.at(key);
        return v.type == Bool ? v.boolValue : def;
    }

    // Serialization
    std::string dump() const {
        std::ostringstream ss;
        serialize(ss);
        return ss.str();
    }

    void serialize(std::ostringstream& ss) const {
        switch (type) {
        case Null: ss << "null"; break;
        case Bool: ss << (boolValue ? "true" : "false"); break;
        case Number: 
            if (numberValue == (int)numberValue)
                ss << (int)numberValue;
            else
                ss << numberValue;
            break;
        case String: 
            ss << '"';
            for (char c : stringValue) {
                if (c == '"') ss << "\\\"";
                else if (c == '\\') ss << "\\\\";
                else if (c == '\n') ss << "\\n";
                else if (c == '\r') ss << "\\r";
                else if (c == '\t') ss << "\\t";
                else ss << c;
            }
            ss << '"';
            break;
        case Array:
            ss << '[';
            for (size_t i = 0; i < arrayValue.size(); i++) {
                if (i > 0) ss << ',';
                arrayValue[i].serialize(ss);
            }
            ss << ']';
            break;
        case Object:
            ss << '{';
            bool first = true;
            for (const auto& kv : objectValue) {
                if (!first) ss << ',';
                first = false;
                ss << '"' << kv.first << "\":";
                kv.second.serialize(ss);
            }
            ss << '}';
            break;
        }
    }

    // Parsing
    static JSON parse(const std::string& str) {
        size_t pos = 0;
        return parseValue(str, pos);
    }

private:
    static void skipWhitespace(const std::string& str, size_t& pos) {
        while (pos < str.size() && std::isspace(str[pos])) pos++;
    }

    static JSON parseValue(const std::string& str, size_t& pos) {
        skipWhitespace(str, pos);
        if (pos >= str.size()) return JSON();

        char c = str[pos];
        if (c == '{') return parseObject(str, pos);
        if (c == '[') return parseArray(str, pos);
        if (c == '"') return parseString(str, pos);
        if (c == 't' || c == 'f') return parseBool(str, pos);
        if (c == 'n') return parseNull(str, pos);
        if (c == '-' || std::isdigit(c)) return parseNumber(str, pos);
        return JSON();
    }

    static JSON parseObject(const std::string& str, size_t& pos) {
        JSON obj;
        obj.type = Object;
        pos++; // skip '{'
        skipWhitespace(str, pos);
        
        if (pos < str.size() && str[pos] == '}') { pos++; return obj; }

        while (pos < str.size()) {
            skipWhitespace(str, pos);
            if (str[pos] != '"') break;
            
            std::string key = parseString(str, pos).stringValue;
            skipWhitespace(str, pos);
            if (pos >= str.size() || str[pos] != ':') break;
            pos++; // skip ':'
            
            obj.objectValue[key] = parseValue(str, pos);
            skipWhitespace(str, pos);
            
            if (pos >= str.size()) break;
            if (str[pos] == '}') { pos++; break; }
            if (str[pos] == ',') pos++;
        }
        return obj;
    }

    static JSON parseArray(const std::string& str, size_t& pos) {
        JSON arr;
        arr.type = Array;
        pos++; // skip '['
        skipWhitespace(str, pos);
        
        if (pos < str.size() && str[pos] == ']') { pos++; return arr; }

        while (pos < str.size()) {
            arr.arrayValue.push_back(parseValue(str, pos));
            skipWhitespace(str, pos);
            
            if (pos >= str.size()) break;
            if (str[pos] == ']') { pos++; break; }
            if (str[pos] == ',') pos++;
        }
        return arr;
    }

    static JSON parseString(const std::string& str, size_t& pos) {
        pos++; // skip opening '"'
        std::string result;
        while (pos < str.size() && str[pos] != '"') {
            if (str[pos] == '\\' && pos + 1 < str.size()) {
                pos++;
                switch (str[pos]) {
                case 'n': result += '\n'; break;
                case 'r': result += '\r'; break;
                case 't': result += '\t'; break;
                case '"': result += '"'; break;
                case '\\': result += '\\'; break;
                default: result += str[pos]; break;
                }
            } else {
                result += str[pos];
            }
            pos++;
        }
        if (pos < str.size()) pos++; // skip closing '"'
        return JSON(result);
    }

    static JSON parseNumber(const std::string& str, size_t& pos) {
        size_t start = pos;
        if (str[pos] == '-') pos++;
        while (pos < str.size() && (std::isdigit(str[pos]) || str[pos] == '.' || str[pos] == 'e' || str[pos] == 'E' || str[pos] == '+' || str[pos] == '-')) pos++;
        JSON num;
        num.type = Number;
        num.numberValue = std::stod(str.substr(start, pos - start));
        return num;
    }

    static JSON parseBool(const std::string& str, size_t& pos) {
        if (str.substr(pos, 4) == "true") { pos += 4; return JSON(true); }
        if (str.substr(pos, 5) == "false") { pos += 5; return JSON(false); }
        return JSON();
    }

    static JSON parseNull(const std::string& str, size_t& pos) {
        if (str.substr(pos, 4) == "null") pos += 4;
        return JSON();
    }
};

// Helper to create JSON objects easily
inline JSON json_object() {
    JSON j;
    j.type = JSON::Object;
    return j;
}

