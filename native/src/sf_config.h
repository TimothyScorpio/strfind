// sf_config.h —— 配置持久化：%APPDATA%\StrFind\config.json（原子写 + 容错读）。
// 对应 strfind/config.py。
//
// 存：最近目录、最近搜索词、搜索选项、上下文行数、窗口几何、自定义"打开方式"应用。
// 读取时任何损坏（非法 JSON / 类型错乱）都回退到默认值并备份原文件，绝不让程序启动失败。
// 写不进默认位置（企业机器 AppData 被重定向/只读）时按候选位置回退，**永不抛异常**。
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "sf_json.h"
#include "sf_opener.h"

namespace sf {

// 配置文件默认位置；STRFIND_CONFIG 环境变量优先，否则 %APPDATA%\StrFind\config.json
std::string configPathDefault();

// 配置文件的候选位置，按优先级从高到低（默认位置存不下时的回退链），按小写去重
std::vector<std::string> candidatePaths();

// 配置读写门面。JSON 骨架与 Python 版完全一致，两边的配置文件可互相读写。
class Config {
  public:
    Config();                                    // 用默认位置（explicit=false）
    explicit Config(const std::string& path);    // 显式路径（explicit=true，不做回退）

    Config& load();                              // 读；损坏则备份并回退默认值，永不抛异常
    bool save();                                 // 永不失败抛异常；true=写成功

    json::Ptr& data() { return data_; }          // 就是那份可增删的 JSON
    const std::string& path() const { return path_; }
    const std::string& loadError() const { return loadError_; }
    const std::string& brokenBackup() const { return brokenBackup_; }
    const std::string& saveError() const { return saveError_; }
    const std::string& fallbackNote() const { return fallbackNote_; }
    bool explicitPath() const { return explicit_; }

    std::vector<std::string> recent(const char* key) const;   // recent_dirs / recent_queries
    void addRecent(const char* key, const std::string& value, int limit = 10);
    void setRecent(const char* key, const json::Ptr& list);

    json::Ptr options() const;                   // data["options"]
    void updateOptions(const std::vector<std::pair<std::string, json::Ptr>>& kv);  // 只认已存在的键

    json::Ptr window() const;
    void setWindow(const std::vector<std::pair<std::string, json::Ptr>>& kv);

    std::vector<AppSpec> userApps() const;
    bool addUserApp(const AppSpec&, int limit = 20);   // 重复返回 false
    bool removeUserApp(const std::string& name);       // 大小写不敏感

    void setLastApp(const std::string& name);
    std::string lastApp() const;

    int cacheCapacity() const;

    // UI language code: "zh-CN" | "en" | "ja" | "ko" | "zh-TW"
    std::string language() const;
    void setLanguage(const std::string& code);

  private:
    bool explicit_ = false;
    std::string path_;
    json::Ptr data_;
    std::string loadError_, brokenBackup_, saveError_, fallbackNote_;
};

}  // namespace sf
