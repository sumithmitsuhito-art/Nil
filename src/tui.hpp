#pragma once
#include <nlohmann/json.hpp>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include "view_peer.hpp"

namespace nil {
// A pasted /auth line must never fall through to a normal prompt.
template<class S> bool authPrefix(const S& line){
    size_t i=0;
    while(i<line.size()&&(line[i]==' '||line[i]=='\t'||line[i]=='\r'||line[i]=='\n'))++i;
    for(char ch:std::string_view("/auth")){
        if(i>=line.size())return false;
        auto c=line[i++];
        if(c>='A'&&c<='Z')c+=32;
        if(c!=ch)return false;
    }
    return true;
}
struct TuiStatus {
    std::string cwd,model,thinking,status,footer;
    bool trusted=false;
    std::string prompt,session;
    std::vector<std::wstring> models,efforts;
    std::string childModel="auto",childEffort="auto";
    std::vector<std::wstring> childEfforts;
};

class Tui {
    struct Impl;
    std::unique_ptr<Impl> p;
public:
    explicit Tui(std::function<void()> cancel);
    ~Tui();
    bool active() const;
    using Paths=std::function<std::vector<std::string>(const std::string&)>;
    using Remember=std::function<bool(const std::string&)>;
    void sources(Paths,std::function<std::vector<std::string>()> history,Remember);
    static void trial(const nlohmann::json& config);
    void views(const nlohmann::json& catalog,bool reset=false);
    void prepare(std::unique_ptr<ViewPeer>,const nlohmann::json& manifest);
    void onViewFailure(std::function<void(const std::string&,const std::string&)>);
    bool skills(const nlohmann::json& catalog,std::string& command,const std::string& feedback={});
    bool read(std::string& line,bool hidden=false,bool modal=false,std::function<bool()> poll={});
    void update(const TuiStatus&);
    void write(const std::string& text,const std::string& role="system");
    void stream(const std::string& text,const std::string& role);
    void busy(bool running);
};
}
