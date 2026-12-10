#include "wifi_args.h"

namespace pet {

bool ParseWifiArgs(const std::string& a, std::string* ssid, std::string* password) {
    std::string s, p;
    if (!a.empty() && a[0] == '"') {
        size_t i = 1;
        bool closed = false;
        for (; i < a.size(); ++i) {
            char c = a[i];
            if (c == '\\' && i + 1 < a.size()) {
                s += a[++i];
            } else if (c == '"') {
                closed = true;
                ++i;
                break;
            } else {
                s += c;
            }
        }
        if (!closed) return false;
        if (i < a.size()) {
            if (a[i] != ' ') return false;  // text glued to the closing quote
            p = a.substr(i + 1);
        }
    } else {
        size_t sp = a.rfind(' ');
        s = sp == std::string::npos ? a : a.substr(0, sp);
        p = sp == std::string::npos ? "" : a.substr(sp + 1);
    }
    if (s.empty() || s.size() > 32 || p.size() > 64) return false;
    *ssid = s;
    *password = p;
    return true;
}

}  // namespace pet
