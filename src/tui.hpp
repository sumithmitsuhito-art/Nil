#pragma once
#include <functional>
#include <memory>
#include <string>
#include <string_view>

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
    std::string prompt;
};

class Tui {
    struct Impl;
    std::unique_ptr<Impl> p;
public:
    explicit Tui(std::function<void()> cancel);
    ~Tui();
    bool active() const;
    bool read(std::string& line,bool hidden=false,bool modal=false);
    void update(const TuiStatus&);
    void write(const std::string& text,const std::string& role="system");
    void busy(bool running);
};
}
