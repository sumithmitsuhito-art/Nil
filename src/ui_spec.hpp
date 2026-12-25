#pragma once
#include <nlohmann/json.hpp>
#include <algorithm>
#include <string>
#include <set>
#include <stdexcept>
#include <vector>

namespace nil::ui {
using Json = nlohmann::json;
using std::string;
using Strings = std::vector<string>;

inline void check(bool ok, const string& why) {
    if (!ok) throw std::runtime_error("UI: " + why);
}

inline void fields(const Json& value, std::initializer_list<string> names) {
    check(value.is_object(), "需要 JSON 对象");
    for (const auto& item : value.items())
        check(std::find(names.begin(), names.end(), item.key()) != names.end(), "未知字段 " + item.key());
}

inline void label(const Json& text, const string& name, size_t limit = 128) {
    check(text.is_string(), name + " 必须是文字");
    const auto& s = text.get_ref<const string&>();
    check(!s.empty() && s.size() <= limit, name + " 长度无效");
    for (unsigned char ch : s)
        check(ch >= 32 && ch != 127, name + " 不可含控制字符");
    for (auto bad : {"\xc2\x9b", "\xe2\x80\xae", "\xe2\x80\xad"})
        check(s.find(bad) == string::npos, name + " 不可含控制字符");
}

inline const Strings order{"header","history","status","input","keys"};
inline const Strings sidebarFields{"project","model","thinking","activity","queue","session","usage","clock"};
inline const Strings shortcuts{"history","thinking","tools","follow","pageUp","pageDown","commands","lineBreak","native"};

inline void elements(const Json& array, const Strings& choices, bool all) {
    check(array.is_array() && !array.empty(), "区域列表为空");
    std::set<string> unique;
    for (const auto& item : array) {
        check(item.is_string() && std::find(choices.begin(), choices.end(), item) != choices.end(),
              "未知界面区域");
        check(unique.insert(item.get<string>()).second, "区域重复");
    }
    check(!all || unique.size() == choices.size(), "布局需要 header / history / status / input / keys 各一次");
}

inline int integer(const Json& value, const string& name, int fallback, int lo, int hi) {
    if (!value.contains(name)) return fallback;
    const auto& number = value.at(name);
    check(number.is_number_integer() && number >= lo && number <= hi, name + " 超出范围");
    return number.get<int>();
}

// Data only. Nothing in this format can execute a command, submit a message,
// approve a permission or intercept a protected prompt.
inline void validate(const Json& u) {
    check(u.dump().size() <= 16384, "清单超过 16 KiB");
    if(u.is_object()&&u.value("role","main")=="widget"){
        fields(u,{"apiVersion","role","slot","title","field","text"});
        check(integer(u,"apiVersion",0,1,1)==1,"挂件接口版本应为 1");
        check(u.value("slot","")=="status","挂件仅支持 status 插槽");
        label(u.at("title"),"title",36);
        check(u.contains("field")!=u.contains("text"),"field 和 text 只能选一个");
        if(u.contains("text"))label(u.at("text"),"text",128);
        else check(std::find(sidebarFields.begin(),sidebarFields.end(),u.at("field"))!=sidebarFields.end(),
                   "未知挂件字段");
        return;
    }
    fields(u, {"apiVersion","role","title","prompt","greeting","layout","compact","sidebar",
               "theme","labels","welcome","bindings","inputRows","entry"});
    if(u.contains("entry"))label(u.at("entry"),"entry",256);
    if (u.contains("apiVersion")) integer(u,"apiVersion",1,1,1);
    check(u.value("role","main") == "main", "未知角色");
    for (auto key : {"prompt","greeting"}) {
        check(u.contains(key), string("缺少 ") + key);
        label(u.at(key),key,255);
    }
    if (u.contains("title")) label(u.at("title"),"title",48);
    if (u.contains("layout")) elements(u.at("layout"),order,true);
    if (u.contains("compact")) check(u.at("compact").is_boolean(), "compact 必须是布尔值");
    integer(u,"inputRows",0,1,20);
    if (u.contains("theme")) {
        const auto& theme = u.at("theme");
        fields(theme, {"background","panel","selection","text","accent","dim","secondary","error","warning"});
        for (const auto& item : theme.items()) {
            auto color = item.value().get<string>();
            check(color.size() == 7 && color[0] == '#' && color.find_first_not_of("0123456789abcdefABCDEF",1) == string::npos,
                  item.key()+" 需要 #RRGGBB");
        }
    }
    if (u.contains("labels")) {
        fields(u.at("labels"), {"assistant","user","tool"});
        for (const auto& item : u.at("labels").items()) label(item.value(),item.key(),36);
    }
    if (u.contains("welcome")) {
        const auto& welcome = u.at("welcome");
        check(welcome.is_array() && welcome.size() <= 6, "welcome 最多六行");
        for (const auto& text : welcome) label(text,"welcome",256);
    }
    if (u.contains("sidebar")) {
        const auto& bar = u.at("sidebar");
        fields(bar, {"side","width","minColumns","fields"});
        auto side = bar.value("side","right");
        check(side == "right" || side == "left", "side 需要 left 或 right");
        integer(bar,"width",26,16,48);
        integer(bar,"minColumns",96,52,400);
        if (bar.contains("fields")) elements(bar.at("fields"),sidebarFields,false);
    }
    if (u.contains("bindings")) {
        const auto& bindings = u.at("bindings");
        fields(bindings, {"F2","F3","F4","F5","F7","F8","F9","F10","F11"});
        for (const auto& kv : bindings.items()){
            check(std::find(shortcuts.begin(),shortcuts.end(),kv.value()) != shortcuts.end(),
                  "快捷键只能绑定到已知的编辑或浏览动作");
            check(kv.value()!="native"||u.contains("entry"),"native 动作需要 entry");
        }
    }
}
} // namespace nil::ui
