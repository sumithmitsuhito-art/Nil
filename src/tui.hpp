#pragma once
#include <functional>
#include <memory>
#include <string>

namespace nil {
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
