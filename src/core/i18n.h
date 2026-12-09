#pragma once
#include <string>
#include <unordered_map>
#include <vector>

namespace se {

class I18n {
public:
    std::string lang = "en";
    std::unordered_map<std::string, std::string> map;

    bool load(const std::string& file);
    const std::string& t(const std::string& key) const;
    const char* c(const std::string& key) const { return t(key).c_str(); }
    std::string fmt(const std::string& key) const { return t(key); }
    bool has(const std::string& key) const { return map.find(key) != map.end(); }
};

std::string tr(const std::string& key);
const char* trc(const std::string& key);
void setI18n(I18n* i);
I18n* getI18n();

} // namespace se
