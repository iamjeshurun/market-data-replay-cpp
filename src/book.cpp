#include "book.hpp"

#include <charconv>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace replay {

int64_t parse_fixed(std::string_view s) {
    if (s.empty()) throw std::invalid_argument("empty number");
    bool neg = s.front() == '-';
    if (neg) s.remove_prefix(1);
    if (s.empty()) throw std::invalid_argument("empty number");

    size_t dot = s.find('.');
    std::string_view w = s.substr(0, dot);
    std::string_view f = dot == std::string_view::npos ? std::string_view{} : s.substr(dot + 1);
    if (w.empty() || f.size() > kScaleDigits) throw std::invalid_argument("bad number");
    if (dot != std::string_view::npos && f.empty()) throw std::invalid_argument("trailing decimal point");

    for (char c : w) {
        if (c < '0' || c > '9') throw std::invalid_argument("bad digit");
    }
    for (char c : f) {
        if (c < '0' || c > '9') throw std::invalid_argument("bad digit");
    }

    constexpr uint64_t kScaleU = 100'000'000ULL;
    constexpr uint64_t kMaxPos = static_cast<uint64_t>(std::numeric_limits<int64_t>::max());
    const uint64_t max_mag = neg ? (kMaxPos + 1ULL) : kMaxPos;

    uint64_t frac = 0;
    for (char c : f) frac = frac * 10ULL + static_cast<uint64_t>(c - '0');
    for (int d = static_cast<int>(f.size()); d < kScaleDigits; ++d) frac *= 10ULL;

    uint64_t whole = 0;
    for (char c : w) {
        uint64_t digit = static_cast<uint64_t>(c - '0');
        if (whole > (std::numeric_limits<uint64_t>::max() - digit) / 10ULL) {
            throw std::overflow_error("fixed-point overflow");
        }
        whole = whole * 10ULL + digit;
    }
    if (whole > (max_mag - frac) / kScaleU) {
        throw std::overflow_error("fixed-point overflow");
    }

    uint64_t mag = whole * kScaleU + frac;
    if (!neg) return static_cast<int64_t>(mag);
    if (mag == kMaxPos + 1ULL) return std::numeric_limits<int64_t>::min();
    return -static_cast<int64_t>(mag);
}

namespace {

class JsonScanner {
public:
    explicit JsonScanner(std::string_view src) : s_(src) {}

    void skip_ws() {
        while (pos_ < s_.size()) {
            char c = s_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos_;
            else break;
        }
    }

    bool eof() {
        skip_ws();
        return pos_ >= s_.size();
    }

    char peek() {
        skip_ws();
        if (pos_ >= s_.size()) throw std::invalid_argument("unexpected end of json");
        return s_[pos_];
    }

    void expect(char ch) {
        if (peek() != ch) throw std::invalid_argument(std::string("expected '") + ch + "'");
        ++pos_;
    }

    bool try_consume(char ch) {
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == ch) {
            ++pos_;
            return true;
        }
        return false;
    }

    std::string parse_string() {
        expect('"');
        size_t start = pos_;
        bool has_escape = false;
        while (pos_ < s_.size()) {
            unsigned char c = static_cast<unsigned char>(s_[pos_]);
            if (c == '"') {
                std::string_view raw = s_.substr(start, pos_ - start);
                ++pos_;
                return has_escape ? unescape(raw) : std::string(raw);
            }
            if (c < 0x20) throw std::invalid_argument("unescaped control character in json string");
            if (c == '\\') {
                has_escape = true;
                ++pos_;
                if (pos_ >= s_.size()) throw std::invalid_argument("unterminated escape in json string");
                if (s_[pos_] == 'u') {
                    if (pos_ + 4 >= s_.size()) throw std::invalid_argument("short unicode escape");
                    pos_ += 4;
                }
            }
            ++pos_;
        }
        throw std::invalid_argument("unterminated json string");
    }

    int64_t parse_int() {
        skip_ws();
        if (pos_ >= s_.size()) throw std::invalid_argument("expected integer");
        size_t start = pos_;
        if (s_[pos_] == '-') ++pos_;
        if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') {
            throw std::invalid_argument("bad integer");
        }
        while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        if (pos_ < s_.size() && (s_[pos_] == '.' || s_[pos_] == 'e' || s_[pos_] == 'E')) {
            throw std::invalid_argument("non-integer number");
        }
        int64_t out = 0;
        auto [ptr, ec] = std::from_chars(s_.data() + start, s_.data() + pos_, out);
        if (ec != std::errc{} || ptr != s_.data() + pos_) throw std::invalid_argument("bad integer");
        return out;
    }

    std::vector<Level> parse_levels() {
        expect('[');
        std::vector<Level> out;
        if (try_consume(']')) return out;
        while (true) {
            expect('[');
            std::string p = parse_string();
            expect(',');
            std::string q = parse_string();
            expect(']');
            out.push_back({parse_fixed(p), parse_fixed(q)});
            if (try_consume(',')) continue;
            expect(']');
            break;
        }
        return out;
    }

    void skip_value() {
        char c = peek();
        if (c == '"') {
            (void)parse_string();
            return;
        }
        if (c == '{') {
            ++pos_;
            if (try_consume('}')) return;
            while (true) {
                (void)parse_string();
                expect(':');
                skip_value();
                if (try_consume(',')) continue;
                expect('}');
                return;
            }
        }
        if (c == '[') {
            ++pos_;
            if (try_consume(']')) return;
            while (true) {
                skip_value();
                if (try_consume(',')) continue;
                expect(']');
                return;
            }
        }
        if (c == 't') {
            consume_literal("true");
            return;
        }
        if (c == 'f') {
            consume_literal("false");
            return;
        }
        if (c == 'n') {
            consume_literal("null");
            return;
        }
        skip_number();
    }

private:
    void consume_literal(std::string_view lit) {
        if (s_.substr(pos_, lit.size()) != lit) throw std::invalid_argument("invalid json literal");
        pos_ += lit.size();
    }

    void skip_number() {
        size_t start = pos_;
        if (s_[pos_] == '-') ++pos_;
        if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') {
            throw std::invalid_argument("invalid json number");
        }
        while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') {
                throw std::invalid_argument("invalid json fraction");
            }
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') {
                throw std::invalid_argument("invalid json exponent");
            }
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        }
        if (pos_ == start) throw std::invalid_argument("invalid json number");
    }

    static int hex_val(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        throw std::invalid_argument("bad hex escape");
    }

    static void append_utf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7F) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    static std::string unescape(std::string_view raw) {
        std::string out;
        out.reserve(raw.size());
        for (size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] != '\\') {
                out.push_back(raw[i]);
                continue;
            }
            ++i;
            if (i >= raw.size()) throw std::invalid_argument("unterminated escape");
            switch (raw[i]) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    if (i + 4 >= raw.size()) throw std::invalid_argument("short unicode escape");
                    uint32_t cp = 0;
                    for (int k = 1; k <= 4; ++k) cp = (cp << 4) | static_cast<uint32_t>(hex_val(raw[i + k]));
                    i += 4;
                    if (cp >= 0xD800 && cp <= 0xDBFF && i + 6 < raw.size() && raw[i + 1] == '\\' && raw[i + 2] == 'u') {
                        uint32_t lo = 0;
                        for (int k = 3; k <= 6; ++k) lo = (lo << 4) | static_cast<uint32_t>(hex_val(raw[i + k]));
                        if (lo >= 0xDC00 && lo <= 0xDFFF) {
                            cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                            i += 6;
                        }
                    }
                    append_utf8(out, cp);
                    break;
                }
                default: throw std::invalid_argument("invalid json escape");
            }
        }
        return out;
    }

    std::string_view s_;
    size_t pos_ = 0;
};

void parse_data(JsonScanner& js, Msg& m, bool& has_b, bool& has_a, bool& has_u, bool& has_seq) {
    js.expect('{');
    if (js.try_consume('}')) return;
    while (true) {
        std::string key = js.parse_string();
        js.expect(':');
        if (key == "b") {
            m.bids = js.parse_levels();
            has_b = true;
        } else if (key == "a") {
            m.asks = js.parse_levels();
            has_a = true;
        } else if (key == "u") {
            m.update_id = js.parse_int();
            has_u = true;
        } else if (key == "seq") {
            m.cross_seq = js.parse_int();
            has_seq = true;
        } else {
            js.skip_value();
        }
        if (js.try_consume(',')) continue;
        js.expect('}');
        break;
    }
}

}  // namespace

Msg parse_line(std::string_view line, int64_t capture_index) {
    Msg m;
    m.capture_index = capture_index;
    JsonScanner js(line);
    bool has_type = false, has_ts = false, has_data = false;
    bool has_b = false, has_a = false, has_u = false, has_seq = false;

    js.expect('{');
    if (!js.try_consume('}')) {
        while (true) {
            std::string key = js.parse_string();
            js.expect(':');
            if (key == "type") {
                std::string type = js.parse_string();
                if (type == "snapshot") m.type = Msg::Type::Snapshot;
                else if (type == "delta") m.type = Msg::Type::Delta;
                else throw std::invalid_argument("unknown type");
                has_type = true;
            } else if (key == "ts") {
                m.exchange_ts = js.parse_int();
                has_ts = true;
            } else if (key == "data") {
                if (has_data) throw std::invalid_argument("duplicate data");
                parse_data(js, m, has_b, has_a, has_u, has_seq);
                has_data = true;
            } else {
                js.skip_value();
            }
            if (js.try_consume(',')) continue;
            js.expect('}');
            break;
        }
    }
    if (!js.eof()) throw std::invalid_argument("trailing content after json object");
    if (!has_type) throw std::invalid_argument("missing type");
    if (!has_ts) throw std::invalid_argument("missing ts");
    if (!has_data) throw std::invalid_argument("missing data");
    if (!has_b) throw std::invalid_argument("missing b");
    if (!has_a) throw std::invalid_argument("missing a");
    if (!has_u) throw std::invalid_argument("missing u");
    if (!has_seq) throw std::invalid_argument("missing seq");
    return m;
}

}  // namespace replay
