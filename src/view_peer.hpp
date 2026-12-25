#pragma once
#include <filesystem>
#include <memory>
#include <string>

namespace nil {
// Local, private pipes. Only the screen owner submits frames; the peer has no
// terminal handle and cannot return host commands.
struct ViewPeer {
    virtual ~ViewPeer()=default;
    virtual std::string request(std::string bytes,unsigned timeoutMs)=0;
    virtual bool alive()=0;
};
std::unique_ptr<ViewPeer> launchView(const std::filesystem::path& executable);
}
