#include "i18n.h"
#include <fstream>
#include <sstream>

namespace se {

static I18n* g_i18n = nullptr;
void setI18n(I18n* i) { g_i18n = i; }
I18n* getI18n() { return g_i18n; }

static std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
static std::string unesc(const std::string& s) {
    std::string o; o.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            char c = s[++i];
            if (c == 'n') o.push_back('\n');
            else if (c == 't') o.push_back('\t');
            else if (c == '\\') o.push_back('\\');
            else { o.push_back(c); }
        } else o.push_back(s[i]);
    }
    return o;
}

bool I18n::load(const std::string& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return false;
    std::unordered_map<std::string, std::string> m;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string t = trim(line);
        if (t.empty() || t[0] == '#') continue;
        size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trim(t.substr(0, eq));
        std::string v = unesc(t.substr(eq + 1));
        if (!k.empty()) m[k] = v;
    }
    if (m.empty()) return false;
    map = std::move(m);
    // detect language from filename
    auto slash = file.find_last_of("/\\");
    std::string base = slash == std::string::npos ? file : file.substr(slash + 1);
    if (base.size() >= 3) lang = base.substr(0, 2);
    return true;
}

const std::string& I18n::t(const std::string& key) const {
    auto it = map.find(key);
    if (it != map.end()) return it->second;
    static std::string empty;
    // fallback: return key itself? no, callers use key; but returning ref to temp bad.
    // store miss? keep simple: return a static per-call is impossible; use thread-local-ish static
    thread_local static std::string miss;
    miss = key;
    return miss;
}

std::string tr(const std::string& key) {
    if (g_i18n) return g_i18n->t(key);
    return key;
}
const char* trc(const std::string& key) {
    if (g_i18n) return g_i18n->t(key).c_str();
    return key.c_str();
}

} // namespace se
