#include "config/settings_manager.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "logger.h"

namespace vp::config {

namespace {

/// 去掉配置键值两端空白，避免 INI 行中的多余空格影响解析。
std::string trimCopy(const std::string& text) {
    size_t start = 0;
    size_t end = text.size();
    while (start < end && std::isspace(static_cast<unsigned char>(text[start])) != 0) {
        ++start;
    }
    while (end > start && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
        --end;
    }
    return text.substr(start, end - start);
}

}  // namespace

/// 读取 INI；`[section]` 下的键存为 `section.key`，首个节头之前或 `[]` 之后的键保持原名。
bool SettingsManager::loadIni(const std::string& file_path) {
    std::ifstream input(file_path);
    if (!input.good()) {
        LOG_INFO("[配置][加载] 未加载；路径=" << file_path << "；结果=跳过；原因=文件不存在或无法打开");
        return false;
    }

    values_.clear();
    loaded_path_ = file_path;

    std::unordered_map<std::string, size_t> key_lines;
    std::string section;
    size_t section_count = 0;
    size_t skipped_lines = 0;
    size_t line_no = 0;
    std::string line;
    while (std::getline(input, line)) {
        ++line_no;
        if (line_no == 1 && line.size() >= 3 && line.compare(0, 3, "\xEF\xBB\xBF") == 0) {
            line.erase(0, 3);
        }
        std::string trimmed = trimCopy(line);
        if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';') {
            continue;
        }
        if (trimmed[0] == '[') {
            const std::string inner =
                trimmed.back() == ']' ? trimCopy(trimmed.substr(1, trimmed.size() - 2)) : std::string();
            if (trimmed.back() != ']' || inner.find_first_of("[]") != std::string::npos) {
                ++skipped_lines;
                LOG_WARNING("[配置][加载] 节头格式无效；路径=" << file_path << "；行号=" << line_no
                            << "；内容=" << trimmed << "；结果=跳过；原因=节头须为 [名称] 且不含多余括号");
                continue;
            }
            section = inner;
            if (!section.empty()) {
                ++section_count;
            }
            continue;
        }
        const size_t delimiter = trimmed.find('=');
        if (delimiter == std::string::npos) {
            ++skipped_lines;
            LOG_WARNING("[配置][加载] 行缺少 '='；路径=" << file_path << "；行号=" << line_no << "；结果=跳过");
            continue;
        }
        std::string key = trimCopy(trimmed.substr(0, delimiter));
        std::string value = trimCopy(trimmed.substr(delimiter + 1));
        if (key.empty()) {
            ++skipped_lines;
            LOG_WARNING("[配置][加载] 键名为空；路径=" << file_path << "；行号=" << line_no << "；结果=跳过");
            continue;
        }
        if (!section.empty()) {
            key = section + "." + key;
        }
        const auto [it, inserted] = key_lines.emplace(key, line_no);
        if (!inserted) {
            LOG_WARNING("[配置][加载] 键重复，后者覆盖；路径=" << file_path << "；键=" << key
                        << "；上次行号=" << it->second << "；本次行号=" << line_no);
            it->second = line_no;
        }
        values_[key] = value;
    }

    LOG_INFO("[配置][加载] 完成；路径=" << file_path << "；键数=" << values_.size() << "；节数=" << section_count
             << "；跳过行数=" << skipped_lines << "；结果=成功");
    return true;
}

/// 将内存中的键值对按键排序写入临时文件，再原子替换目标文件。
bool SettingsManager::saveIni(const std::string& file_path) const {
    const std::filesystem::path target(file_path);
    const std::filesystem::path temp(target.string() + ".tmp");
    std::error_code ec;

    if (target.has_parent_path()) {
        std::filesystem::create_directories(target.parent_path(), ec);
        if (ec) {
            LOG_WARNING("[配置][保存] 失败；路径=" << file_path << "；原因=创建目录失败；目录="
                        << target.parent_path().string() << "；错误=" << ec.message());
            return false;
        }
    }

    // 键按首个 '.' 拆为 [节] 与节内键；无法拆分的键写在所有节之前，保证读回后键名不变。
    std::vector<std::pair<std::string, std::string>> top_level;
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> sections;
    for (const auto& [key, value] : values_) {
        const size_t dot = key.find('.');
        if (dot == std::string::npos || dot == 0 || dot + 1 == key.size()) {
            top_level.emplace_back(key, value);
        } else {
            sections[key.substr(0, dot)].emplace_back(key.substr(dot + 1), value);
        }
    }
    std::sort(top_level.begin(), top_level.end());

    {
        std::ofstream output(temp, std::ios::trunc);
        if (!output.good()) {
            LOG_WARNING("[配置][保存] 失败；路径=" << file_path << "；原因=无法打开临时文件");
            return false;
        }
        bool need_separator = false;
        for (const auto& [key, value] : top_level) {
            output << key << "=" << value << "\n";
            need_separator = true;
        }
        for (auto& [section, entries] : sections) {
            std::sort(entries.begin(), entries.end());
            if (need_separator) {
                output << "\n";
            }
            output << "[" << section << "]\n";
            for (const auto& [key, value] : entries) {
                output << key << "=" << value << "\n";
            }
            need_separator = true;
        }
        output.flush();
        if (!output.good()) {
            output.close();
            std::filesystem::remove(temp, ec);
            LOG_WARNING("[配置][保存] 失败；路径=" << file_path << "；原因=写入临时文件失败");
            return false;
        }
    }

#if defined(_WIN32)
    const bool replaced = MoveFileExW(temp.wstring().c_str(),
                                      target.wstring().c_str(),
                                      MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    std::filesystem::rename(temp, target, ec);
    const bool replaced = !ec;
#endif
    if (!replaced) {
        std::filesystem::remove(temp, ec);
        LOG_WARNING("[配置][保存] 失败；路径=" << file_path << "；原因=替换目标文件失败");
        return false;
    }
    LOG_INFO("[配置][保存] 完成；路径=" << file_path << "；键数=" << values_.size() << "；节数=" << sections.size()
             << "；结果=成功");
    return true;
}

/// 使用最近一次成功加载路径重新读取配置。
bool SettingsManager::reload() {
    if (loaded_path_.empty()) {
        return false;
    }
    return loadIni(loaded_path_);
}

/// 设置字符串配置项；若键已存在则直接覆盖旧值。
void SettingsManager::setString(const std::string& key, const std::string& value) {
    values_[key] = value;
}

/// 设置整数配置项，内部统一序列化为文本。
void SettingsManager::setInt(const std::string& key, int value) {
    values_[key] = std::to_string(value);
}

/// 设置浮点配置项，内部统一序列化为文本。
void SettingsManager::setDouble(const std::string& key, double value) {
    values_[key] = std::to_string(value);
}

/// 设置布尔配置项，内部以 `true/false` 文本保存。
void SettingsManager::setBool(const std::string& key, bool value) {
    values_[key] = value ? "true" : "false";
}

/// 获取原始字符串配置；键不存在时返回空。
std::optional<std::string> SettingsManager::getString(const std::string& key) const {
    auto it = values_.find(key);
    if (it == values_.end()) {
        return std::nullopt;
    }
    return it->second;
}

/// 获取整数配置；解析失败或键不存在时返回空。
std::optional<int> SettingsManager::getInt(const std::string& key) const {
    auto value = getString(key);
    if (!value) {
        return std::nullopt;
    }
    try {
        return std::stoi(*value);
    } catch (...) {
        return std::nullopt;
    }
}

/// 获取浮点配置；解析失败或键不存在时返回空。
std::optional<double> SettingsManager::getDouble(const std::string& key) const {
    auto value = getString(key);
    if (!value) {
        return std::nullopt;
    }
    try {
        return std::stod(*value);
    } catch (...) {
        return std::nullopt;
    }
}

/// 获取布尔配置；支持 `1/0/true/false` 文本形式。
std::optional<bool> SettingsManager::getBool(const std::string& key) const {
    auto value = getString(key);
    if (!value) {
        return std::nullopt;
    }
    if (*value == "1" || *value == "true" || *value == "True") {
        return true;
    }
    if (*value == "0" || *value == "false" || *value == "False") {
        return false;
    }
    return std::nullopt;
}

}  // namespace vp::config
