// sf_config.cpp —— 配置读写（sf_config.h 的实现）。
//
// 两条来自真实故障的硬要求：
//   1. 读：JSON 坏了/类型乱了都不能让程序起不来——备份原文件再回退默认值。
//   2. 写：%APPDATA% 可能被组策略设成只读，写不进去绝不能抛异常冒到界面回调里，
//      而是按候选位置依次换地方，全失败只记 saveError。
#include "sf_config.h"

#include <algorithm>
#include <set>

#include "sf_util.h"

namespace sf {
namespace {

json::Ptr mergeIntoDefaults(const json::Ptr& base, const json::Ptr& got);  // 定义在 coerce 之后

json::Ptr str(const char* s) { return json::Value::makeString(s); }

// DEFAULTS 骨架；键顺序必须与 Python 版逐字一致（写回 JSON 时要保持这个顺序）
json::Ptr defaultData() {
    json::Ptr o = json::Value::makeObject();
    o->set("version", json::Value::makeInt(1));
    o->set("recent_dirs", json::Value::makeArray());
    o->set("recent_queries", json::Value::makeArray());

    json::Ptr opt = json::Value::makeObject();
    opt->set("case_sensitive", json::Value::makeBool(false));
    opt->set("whole_word", json::Value::makeBool(false));
    opt->set("use_regex", json::Value::makeBool(false));
    opt->set("context_before", json::Value::makeInt(10));
    opt->set("context_after", json::Value::makeInt(10));
    opt->set("include", str(""));
    opt->set("exclude", str(""));
    opt->set("recursive", json::Value::makeBool(true));
    opt->set("skip_binary", json::Value::makeBool(true));
    opt->set("max_file_mb", json::Value::makeDouble(10.0));  // 必须是 Double
    opt->set("max_files", json::Value::makeInt(0));
    o->set("options", opt);

    json::Ptr win = json::Value::makeObject();
    win->set("width", json::Value::makeInt(1280));
    win->set("height", json::Value::makeInt(800));
    win->set("x", json::Value::makeNull());
    win->set("y", json::Value::makeNull());
    win->set("maximized", json::Value::makeBool(false));
    o->set("window", win);

    o->set("user_apps", json::Value::makeArray());
    o->set("last_app", str(""));
    o->set("cache_capacity", json::Value::makeInt(8));
    o->set("language", str("zh-CN"));  // GUI language; ignored by the CLI
    return o;
}

// 只接受与默认值同类型的用户数据，类型不符则保留默认值（对齐 config.py:_coerce）
json::Ptr coerce(const json::Ptr& def, const json::Ptr& got) {
    if (!def) return json::Value::makeNull();
    if (!got || !def) return def;
    switch (def->kind) {
        case json::Kind::Bool:
            return got->isBool() ? got : def;
        case json::Kind::Int:
        case json::Kind::Double:
            // 拒绝 bool：JSON 的 true/false 在 Python 里是 int 的子类，这里按默认值类型严格判断
            return (got->isNumber() && !got->isBool()) ? got : def;
        case json::Kind::String:
            return got->isString() ? got : def;
        case json::Kind::Array: {
            if (!got->isArray()) return def;
            json::Ptr arr = json::Value::makeArray();
            for (size_t i = 0; i < got->items.size(); ++i) {
                const json::Ptr& it = got->items[i];
                if (it && (it->isString() || it->isObject())) arr->pushBack(it);  // str | dict
            }
            return arr;
        }
        case json::Kind::Object:
            return got->isObject() ? mergeIntoDefaults(def, got) : def;
        default:
            return def;  // 默认值是 Null（window.x/y）：任何值都回退成 Null
    }
}

// 以默认骨架吸收用户数据：只认已知键，类型不符则忽略
json::Ptr mergeIntoDefaults(const json::Ptr& base, const json::Ptr& got) {
    json::Ptr out = json::Value::makeObject();
    for (size_t i = 0; i < base->members.size(); ++i) {
        const std::string& key = base->members[i].first;
        json::Ptr value = base->members[i].second;
        if (got && got->isObject() && got->has(key)) value = coerce(value, got->get(key));
        out->set(key, value);
    }
    return out;
}

json::Ptr childObject(const json::Ptr& data, const char* key) {
    json::Ptr v = data ? data->get(key) : nullptr;
    if (!v || !v->isObject()) {
        v = json::Value::makeObject();
        if (data) data->set(key, v);
    }
    return v;
}

json::Ptr childArray(const json::Ptr& data, const char* key) {
    json::Ptr v = data ? data->get(key) : nullptr;
    if (!v || !v->isArray()) {
        v = json::Value::makeArray();
        if (data) data->set(key, v);
    }
    return v;
}

std::string lowerKey(const std::string& s) { return path::normcase(s); }

// 去重键：(name.lower(), path.lower() 非空 ? path.lower() : exe.lower())
std::string appDedupKey(const AppSpec& a) {
    std::string p = utf8Lower(a.path);
    if (p.empty()) p = utf8Lower(a.exe);
    return utf8Lower(a.name) + "\n" + p;
}

}  // namespace

std::string configPathDefault() {
    std::string env = path::getEnv("STRFIND_CONFIG");
    if (!env.empty()) return path::expanduser(env);
    std::string base = path::getEnv("APPDATA");
    if (base.empty()) base = path::getEnv("XDG_CONFIG_HOME");
    if (base.empty()) base = path::join(path::homeDir(), ".config");
    return path::join(path::join(base, "StrFind"), "config.json");
}

std::vector<std::string> candidatePaths() {
    std::vector<std::string> out;
    out.push_back(configPathDefault());

    std::string local = path::getEnv("LOCALAPPDATA");
    if (!local.empty()) out.push_back(path::join(path::join(local, "StrFind"), "config.json"));

    std::string xdg = path::getEnv("XDG_CONFIG_HOME");
    std::string xdgBase = xdg.empty() ? path::join(path::homeDir(), ".config") : xdg;
    out.push_back(path::join(path::join(xdgBase, "strfind"), "config.json"));

    std::string exe = path::executablePath();
    if (!exe.empty()) {
        std::string hostDir = path::dirname(exe);
        if (!hostDir.empty())
            out.push_back(path::join(path::join(hostDir, ".strfind"), "config.json"));
    }

    out.push_back(path::join(path::join(path::tempDir(), "StrFind"), "config.json"));

    std::set<std::string> seen;
    std::vector<std::string> uniq;
    for (size_t i = 0; i < out.size(); ++i) {
        if (!seen.insert(lowerKey(out[i])).second) continue;
        uniq.push_back(out[i]);
    }
    return uniq;
}

Config::Config() : explicit_(false), path_(configPathDefault()), data_(defaultData()) {}

Config::Config(const std::string& path)
    : explicit_(true), path_(path.empty() ? configPathDefault() : path), data_(defaultData()) {}

Config& Config::load() {
    loadError_.clear();
    brokenBackup_.clear();

    std::string target = path_;
    if (!explicit_) {
        // 上次可能因为默认位置不可写而存到了备用位置，这次要能读回来
        std::vector<std::string> cands = candidatePaths();
        for (size_t i = 0; i < cands.size(); ++i) {
            if (isRegularFile(cands[i])) {
                target = cands[i];
                break;
            }
        }
    }
    path_ = target;
    data_ = defaultData();
    if (!isRegularFile(path_)) return *this;  // 没有配置文件就用默认值，绝不创建文件

    std::string raw;
    std::string parseError;
    bool readOk = readWholeFile(path_, raw);
    json::Ptr parsed = readOk ? json::parse(raw, parseError) : nullptr;
    if (!readOk || !parsed) {
        std::string why = readOk ? parseError : lastOSErrorMessage();
        std::string backup = path::withSuffix(path_, ".broken." +
                                                           std::to_string(::GetCurrentProcessId()) +
                                                           ".json");
        if (renameFile(path_, backup)) brokenBackup_ = backup;
        loadError_ = "配置文件损坏，已备份并使用默认值：" + why;
        return *this;
    }
    if (!parsed->isObject()) return *this;  // 顶层不是对象：用默认值，不备份，也不算损坏
    data_ = mergeIntoDefaults(defaultData(), parsed);
    return *this;
}

bool Config::save() {
    saveError_.clear();
    fallbackNote_.clear();

    const std::string primary = path_;
    std::vector<std::string> targets;
    targets.push_back(primary);
    if (!explicit_) {
        std::vector<std::string> cands = candidatePaths();
        for (size_t i = 0; i < cands.size(); ++i)
            if (lowerKey(cands[i]) != lowerKey(primary)) targets.push_back(cands[i]);
    }
    std::string text = json::dump(data_, 2);  // 与 json.dumps(ensure_ascii=False, indent=2) 对齐
    // Python 那边是 Path.write_text(...)：文本模式在 Windows 上把 \n 变成 \r\n。
    // 这里跟着换行，两边的配置文件才能**逐字节一致**（读的时候 json::parse 把 \r 当空白，两种都行）。
    replaceAll(text, "\n", "\r\n");
    std::string lastError;
    for (size_t i = 0; i < targets.size(); ++i) {
        std::string err;
        if (writeFileText(targets[i], text, err)) {
            path_ = targets[i];
            if (!explicit_ && lowerKey(targets[i]) != lowerKey(primary)) {
                fallbackNote_ = "配置已保存到备用位置 " + targets[i] + "（默认位置 " +
                                path::dirname(primary) + " 不可写）";
            }
            return true;
        }
        lastError = targets[i] + "（" + err + "）";
    }
    saveError_ = "配置无法保存：" + lastError;
    return false;
}

std::vector<std::string> Config::recent(const char* key) const {
    std::vector<std::string> out;
    json::Ptr arr = data_ ? data_->get(key) : nullptr;
    if (!arr || !arr->isArray()) return out;
    for (size_t i = 0; i < arr->items.size(); ++i)
        if (arr->items[i] && arr->items[i]->isString()) out.push_back(arr->items[i]->s);
    return out;
}

void Config::addRecent(const char* key, const std::string& value, int limit) {
    std::string v = trimAscii(value);
    if (v.empty()) return;
    std::vector<std::string> items = recent(key);
    std::string low = utf8Lower(v);
    std::vector<std::string> kept;
    for (size_t i = 0; i < items.size(); ++i)
        if (utf8Lower(items[i]) != low) kept.push_back(items[i]);
    kept.insert(kept.begin(), v);
    int cap = limit < 1 ? 1 : limit;
    if (static_cast<int>(kept.size()) > cap)
        kept.resize(static_cast<size_t>(cap));
    json::Ptr arr = json::Value::makeArray();
    for (size_t i = 0; i < kept.size(); ++i) arr->pushBack(json::Value::makeString(kept[i]));
    if (data_) data_->set(key, arr);
}

void Config::setRecent(const char* key, const json::Ptr& list) {
    json::Ptr arr = json::Value::makeArray();
    if (list && list->isArray()) {
        // 只保留字符串：非字符串元素下次读回来会被 recent() 静默丢掉，不如现在就丢掉
        for (size_t i = 0; i < list->items.size(); ++i)
            if (list->items[i] && list->items[i]->isString()) arr->pushBack(list->items[i]);
    }
    if (data_) data_->set(key, arr);
}

json::Ptr Config::options() const { return childObject(data_, "options"); }

void Config::updateOptions(const std::vector<std::pair<std::string, json::Ptr>>& kv) {
    json::Ptr opt = options();
    for (size_t i = 0; i < kv.size(); ++i) {
        if (!opt->has(kv[i].first)) continue;  // 只认已存在的键
        opt->set(kv[i].first, kv[i].second ? kv[i].second : json::Value::makeNull());
    }
}

json::Ptr Config::window() const { return childObject(data_, "window"); }

void Config::setWindow(const std::vector<std::pair<std::string, json::Ptr>>& kv) {
    json::Ptr win = window();
    for (size_t i = 0; i < kv.size(); ++i) {
        if (!win->has(kv[i].first)) continue;
        win->set(kv[i].first, kv[i].second ? kv[i].second : json::Value::makeNull());
    }
}

std::vector<AppSpec> Config::userApps() const {
    std::vector<AppSpec> out;
    json::Ptr arr = data_ ? data_->get("user_apps") : nullptr;
    if (!arr || !arr->isArray()) return out;
    for (size_t i = 0; i < arr->items.size(); ++i) {
        if (!arr->items[i] || !arr->items[i]->isObject()) continue;
        out.push_back(specFromDict(arr->items[i]));
    }
    return out;
}

bool Config::addUserApp(const AppSpec& app, int limit) {
    std::vector<AppSpec> items = userApps();
    const std::string key = appDedupKey(app);
    for (size_t i = 0; i < items.size(); ++i)
        if (appDedupKey(items[i]) == key) return false;
    items.push_back(app);
    if (limit > 0 && static_cast<int>(items.size()) > limit)
        items.erase(items.begin(), items.begin() + (static_cast<int>(items.size()) - limit));
    json::Ptr arr = json::Value::makeArray();
    for (size_t i = 0; i < items.size(); ++i) arr->pushBack(specToDict(items[i]));  // 规范化成 7 键
    if (data_) data_->set("user_apps", arr);
    return true;
}

bool Config::removeUserApp(const std::string& name) {
    std::vector<AppSpec> items = userApps();
    const std::string low = utf8Lower(name);
    std::vector<AppSpec> kept;
    for (size_t i = 0; i < items.size(); ++i)
        if (utf8Lower(items[i].name) != low) kept.push_back(items[i]);
    if (kept.size() == items.size()) return false;
    json::Ptr arr = json::Value::makeArray();
    for (size_t i = 0; i < kept.size(); ++i) arr->pushBack(specToDict(kept[i]));
    if (data_) data_->set("user_apps", arr);
    return true;
}

void Config::setLastApp(const std::string& name) {
    if (data_) data_->set("last_app", json::Value::makeString(name));
}

std::string Config::lastApp() const {
    json::Ptr v = data_ ? data_->get("last_app") : nullptr;
    return (v && v->isString()) ? v->s : std::string();
}

int Config::cacheCapacity() const {
    json::Ptr v = data_ ? data_->get("cache_capacity") : nullptr;
    if (!v) return 8;
    if (v->isInt()) return static_cast<int>(v->i);
    if (v->isDouble()) return static_cast<int>(v->d);
    return 8;
}

std::string Config::language() const {
    json::Ptr v = data_ ? data_->get("language") : nullptr;
    return (v && v->isString() && !v->s.empty()) ? v->s : std::string("zh-CN");
}

void Config::setLanguage(const std::string& code) {
    if (!data_) data_ = defaultData();
    data_->set("language", json::Value::makeString(code.empty() ? "zh-CN" : code));
}

}  // namespace sf
