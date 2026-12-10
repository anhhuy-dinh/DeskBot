#include "tts_stream.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace pet {
namespace {

int B64Value(unsigned char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

// The value of a JSON string member `"key": "..."` at or after `from`: [*start, *end).
// Returns false when there is none. Escaped quotes inside the value are skipped.
bool FindStringMember(std::string_view s, std::string_view key, size_t from, size_t* start, size_t* end) {
    std::string quoted;
    quoted.reserve(key.size() + 2);
    quoted += '"';
    quoted += key;
    quoted += '"';
    for (size_t at = s.find(quoted, from); at != std::string_view::npos; at = s.find(quoted, at + 1)) {
        size_t p = at + quoted.size();
        while (p < s.size() && (s[p] == ' ' || s[p] == '\t')) ++p;
        if (p >= s.size() || s[p] != ':') continue;
        ++p;
        while (p < s.size() && (s[p] == ' ' || s[p] == '\t' || s[p] == '\r' || s[p] == '\n')) ++p;
        if (p >= s.size() || s[p] != '"') continue;
        size_t v = ++p;
        while (p < s.size() && s[p] != '"') p += s[p] == '\\' ? 2 : 1;
        if (p >= s.size()) return false;
        *start = v;
        *end = p;
        return true;
    }
    return false;
}

// Bytes of a UTF-8 prefix of s no longer than max (never splits a character).
size_t Utf8Prefix(const std::string& s, size_t max) {
    if (s.size() <= max) return s.size();
    size_t n = max;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    return n;
}

}  // namespace

size_t Base64Decode(const char* in, size_t n, uint8_t* out) {
    uint32_t acc = 0;
    int bits = 0;
    size_t o = 0;
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = static_cast<unsigned char>(in[i]);
        if (c == '=') break;
        int v = B64Value(c);
        if (v < 0) continue;
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out[o++] = static_cast<uint8_t>(acc >> bits);
            acc &= (1u << bits) - 1;
        }
    }
    return o;
}

// ---- SSE ----

void SseAudioExtractor::Reset() {
    len_ = 0;
    skipping_ = false;
    lines_ = parts_ = bytes_ = overflows_ = 0;
    saw_error_ = false;
}

void SseAudioExtractor::Feed(const char* data, size_t n, AudioFn fn, void* ctx) {
    while (n) {
        const char* nl = static_cast<const char*>(memchr(data, '\n', n));
        size_t take = nl ? static_cast<size_t>(nl - data) : n;
        if (!skipping_) {
            if (len_ + take > cap_) {
                skipping_ = true;
                ++overflows_;
                len_ = 0;
            } else {
                memcpy(buf_ + len_, data, take);
                len_ += take;
            }
        }
        if (!nl) return;
        if (!skipping_) Line(fn, ctx);
        skipping_ = false;
        len_ = 0;
        data = nl + 1;
        n -= take + 1;
    }
}

void SseAudioExtractor::Finish(AudioFn fn, void* ctx) {
    if (!skipping_ && len_) Line(fn, ctx);
    skipping_ = false;
    len_ = 0;
}

void SseAudioExtractor::Line(AudioFn fn, void* ctx) {
    size_t n = len_;
    if (n && buf_[n - 1] == '\r') --n;
    if (n < 5 || memcmp(buf_, "data:", 5) != 0) return;
    ++lines_;
    std::string_view line(buf_, n);
    if (line.find("\"error\"") != std::string_view::npos) saw_error_ = true;
    size_t from = 5, start = 0, end = 0;
    while (FindStringMember(line, "data", from, &start, &end)) {
        // In place: the decoded bytes land where their base64 began.
        uint8_t* out = reinterpret_cast<uint8_t*>(buf_ + start);
        size_t got = Base64Decode(buf_ + start, end - start, out);
        if (got) {
            ++parts_;
            bytes_ += got;
            fn(ctx, out, got);
        }
        from = end + 1;
    }
}

// ---- request / response bodies ----

std::string CleanSpeechText(std::string_view text, size_t max_bytes) {
    std::string out;
    out.reserve(std::min(text.size(), max_bytes) + 1);
    bool space = true;  // drops leading spaces
    for (char ch : text) {
        unsigned char c = static_cast<unsigned char>(ch);
        if (ch == '*' || ch == '_' || ch == '#' || ch == '`' || ch == '~' || ch == '>') continue;
        if (c < 0x20 || ch == ' ') {
            if (!space) out += ' ';
            space = true;
            continue;
        }
        out += ch;
        space = false;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    out.resize(Utf8Prefix(out, max_bytes));
    return out;
}

void AppendJsonEscaped(std::string& out, std::string_view s) {
    for (char ch : s) {
        unsigned char c = static_cast<unsigned char>(ch);
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char esc[8];
                    snprintf(esc, sizeof(esc), "\\u%04x", c);
                    out += esc;
                } else {
                    out += ch;
                }
        }
    }
}

std::string BuildTtsRequest(std::string_view text, std::string_view style, std::string_view voice) {
    std::string body;
    body.reserve(text.size() + style.size() + voice.size() + 200);
    body += "{\"contents\":[{\"parts\":[{\"text\":\"";
    AppendJsonEscaped(body, style);
    AppendJsonEscaped(body, text);
    body += "\"}]}],\"generationConfig\":{\"responseModalities\":[\"AUDIO\"],"
            "\"speechConfig\":{\"voiceConfig\":{\"prebuiltVoiceConfig\":{\"voiceName\":\"";
    AppendJsonEscaped(body, voice);
    body += "\"}}}}}";
    return body;
}

int ParseRetryDelayS(std::string_view body) {
    size_t start = 0, end = 0;
    if (!FindStringMember(body, "retryDelay", 0, &start, &end)) return -1;
    double v = 0;
    bool digits = false;
    double scale = 0;
    for (size_t i = start; i < end; ++i) {
        char c = body[i];
        if (c >= '0' && c <= '9') {
            digits = true;
            if (scale == 0) {
                v = v * 10 + (c - '0');
            } else {
                v += (c - '0') * scale;
                scale /= 10;
            }
        } else if (c == '.' && scale == 0) {
            scale = 0.1;
        } else {
            break;
        }
    }
    if (!digits) return -1;
    return static_cast<int>(std::ceil(v));
}

std::string ParseErrorMessage(std::string_view body, size_t max_bytes) {
    size_t start = 0, end = 0;
    if (!FindStringMember(body, "message", 0, &start, &end)) return {};
    std::string out;
    for (size_t i = start; i < end; ++i) {
        char c = body[i];
        if (c == '\\' && i + 1 < end) {
            char e = body[++i];
            c = e == 'n' || e == 'r' || e == 't' ? ' ' : e;
        }
        out += c;
    }
    out.resize(Utf8Prefix(out, max_bytes));
    return out;
}

TtsOutcome ClassifyTtsStatus(int http_status) {
    if (http_status == 200) return TtsOutcome::kOk;
    if (http_status == 429) return TtsOutcome::kRateLimited;
    if (http_status >= 400 && http_status < 500 && http_status != 408) return TtsOutcome::kRejected;
    return TtsOutcome::kTransient;
}

// ---- model policy ----

int TtsModelPolicy::Pick(int64_t now_ms, unsigned tried) const {
    for (int m = 0; m < kModels; ++m) {
        if (tried & (1u << m)) continue;
        if (now_ms < until_ms_[m]) continue;
        return m;
    }
    return -1;
}

void TtsModelPolicy::OnRateLimited(int model, int64_t now_ms, int retry_s) {
    if (model < 0 || model >= kModels) return;
    int s = retry_s > 0 ? std::min(retry_s, kMaxCooldownS) : kDefaultCooldownS;
    until_ms_[model] = now_ms + static_cast<int64_t>(s) * 1000;
}

int64_t TtsModelPolicy::CooldownLeftMs(int model, int64_t now_ms) const {
    if (model < 0 || model >= kModels) return 0;
    return std::max<int64_t>(0, until_ms_[model] - now_ms);
}

void TtsModelPolicy::Clear() {
    for (auto& u : until_ms_) u = 0;
}

// ---- mouth ----

void MouthEnvelope::Reset() {
    level_ = 0;
    peak_ = 0;
}

float MouthEnvelope::Feed(const int16_t* pcm, size_t samples) {
    constexpr float kGate = 250.0f;      // below this the mouth is shut (breaths, hiss)
    constexpr float kPeakFloor = 2500.0f;
    constexpr float kPeakDecay = 0.985f;  // per frame: ~2 s to forget a loud word
    constexpr float kAttack = 0.65f;
    constexpr float kRelease = 0.35f;
    double sum = 0;
    for (size_t i = 0; i < samples; ++i) sum += static_cast<double>(pcm[i]) * pcm[i];
    float rms = samples ? static_cast<float>(std::sqrt(sum / samples)) : 0.0f;
    peak_ = std::max({rms, peak_ * kPeakDecay, kPeakFloor});
    float target = 0;
    if (rms > kGate) {
        target = (rms - kGate) / (0.8f * peak_ - kGate);
        target = std::sqrt(std::clamp(target, 0.0f, 1.0f));  // quiet syllables still show
    }
    level_ += (target - level_) * (target > level_ ? kAttack : kRelease);
    if (level_ < 0.03f) level_ = 0;
    return level_;
}

// ---- resampler ----

void LinearResampler::Configure(int in_rate, int out_rate) {
    in_rate_ = in_rate > 0 ? in_rate : 1;
    out_rate_ = out_rate > 0 ? out_rate : 1;
    Reset();
}

void LinearResampler::Reset() {
    pos_ = 0;
    prev_ = 0;
}

size_t LinearResampler::MaxOut(size_t n) const {
    return static_cast<size_t>(static_cast<uint64_t>(n + 1) * out_rate_ / in_rate_) + 2;
}

size_t LinearResampler::Process(const int16_t* in, size_t n, int16_t* out, size_t cap) {
    if (!n) return 0;
    if (in_rate_ == out_rate_) {
        size_t k = std::min(n, cap);
        memcpy(out, in, k * sizeof(int16_t));
        return k;
    }
    const double step = static_cast<double>(in_rate_) / out_rate_;
    const double last = static_cast<double>(n - 1);
    size_t o = 0;
    while (pos_ <= last && o < cap) {
        double fl = std::floor(pos_);
        long i = static_cast<long>(fl);
        double f = pos_ - fl;
        int a = i < 0 ? prev_ : in[i];
        int b = i + 1 <= static_cast<long>(n - 1) ? in[i + 1] : a;
        out[o++] = static_cast<int16_t>(std::lround(a + (b - a) * f));
        pos_ += step;
    }
    pos_ -= static_cast<double>(n);
    prev_ = in[n - 1];
    return o;
}

// ---- playout gate ----

void PlayoutGate::Reset() {
    started_ = false;
    buffering_ = true;
    underruns_ = 0;
}

size_t PlayoutGate::Next(size_t avail, bool ended) {
    if (buffering_) {
        size_t need = started_ ? rebuffer_ : prebuffer_;
        if (avail < need && !(ended && avail)) return 0;
        buffering_ = false;
        started_ = true;
    }
    if (avail >= chunk_) return chunk_;
    if (ended) return avail;  // the tail (0: all played)
    ++underruns_;             // ran short mid-stream: pause and build up again
    buffering_ = true;
    return 0;
}

// ---- sentence split ----

namespace {

bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

// A 3-byte UTF-8 sentence end at s[i]: an ellipsis or CJK 。！？.
bool Wide3Terminator(std::string_view s, size_t i, bool* cjk) {
    if (i + 3 > s.size()) return false;
    std::string_view t = s.substr(i, 3);
    if (t == "\xE2\x80\xA6") {  // …
        *cjk = false;
        return true;
    }
    if (t == "\xE3\x80\x82" || t == "\xEF\xBC\x81" || t == "\xEF\xBC\x9F") {  // 。！？
        *cjk = true;
        return true;
    }
    return false;
}

// Bytes of a closing quote or bracket at s[i] (0: none).
size_t Closer(std::string_view s, size_t i) {
    char c = s[i];
    if (c == '"' || c == '\'' || c == ')' || c == ']') return 1;
    if (s.substr(i, 3) == "\xE2\x80\x9D" || s.substr(i, 3) == "\xE2\x80\x99") return 3;  // ” ’
    if (s.substr(i, 2) == "\xC2\xBB") return 2;                                            // »
    return 0;
}

// The word before a full stop at `dot` makes it an abbreviation, not a sentence end.
bool AbbreviationBefore(std::string_view s, size_t dot) {
    size_t b = dot;
    while (b > 0 && !IsSpace(s[b - 1])) --b;
    std::string_view w = s.substr(b, dot - b);
    while (!w.empty() && (w.front() == '"' || w.front() == '\'' || w.front() == '(' || w.front() == '[')) w.remove_prefix(1);
    if (w.empty()) return false;
    if (w.find('.') != std::string_view::npos) return true;  // e.g. i.e. U.S.
    if (w.size() == 1 && std::isalpha(static_cast<unsigned char>(w[0]))) return true;  // an initial
    static const char* const kAbbrev[] = {"mr", "mrs", "ms", "dr", "prof", "sr", "jr", "st", "vs", "etc",
                                          "mt", "no", "fig", "approx", "dept", "est", "inc", "ltd", "co",
                                          "ca", "cf", "al", "gen", "gov", "sgt", "capt", "lt", "col"};
    if (w.size() > 6) return false;
    char low[8];
    for (size_t i = 0; i < w.size(); ++i) low[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(w[i])));
    std::string_view lw(low, w.size());
    for (const char* a : kAbbrev) {
        if (lw == a) return true;
    }
    return false;
}

}  // namespace

size_t SplitFirstSentence(std::string_view s, size_t min_bytes) {
    const size_t n = s.size();
    for (size_t i = 0; i < n; ++i) {
        bool cjk = false;
        size_t j;
        bool single_dot = false;
        if (s[i] == '.' || s[i] == '!' || s[i] == '?') {
            j = i + 1;
            while (j < n && (s[j] == '.' || s[j] == '!' || s[j] == '?')) ++j;
            single_dot = s[i] == '.' && j == i + 1;
        } else if (Wide3Terminator(s, i, &cjk)) {
            j = i + 3;
        } else {
            continue;
        }
        while (j < n) {
            size_t c = Closer(s, j);
            if (!c) break;
            j += c;
        }
        size_t at = i;
        i = j - 1;  // go on after the terminator
        if (!cjk && (j >= n || !IsSpace(s[j]))) continue;  // "3.5", "a.m", or the very end
        if (single_dot && AbbreviationBefore(s, at)) continue;
        size_t k = j;
        while (k < n && IsSpace(s[k])) ++k;
        if (k >= n) return 0;  // nothing follows
        if (j < min_bytes) continue;
        bool words = false;
        for (size_t r = k; r < n && !words; ++r) words = std::isalnum(static_cast<unsigned char>(s[r])) || (s[r] & 0x80);
        return words ? k : 0;
    }
    return 0;
}

}  // namespace pet
