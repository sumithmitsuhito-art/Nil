#pragma once
#include "nil.hpp"
#include <vector>

namespace nil {
bool rememberInput(const string&);
std::vector<string> projectInputs(const Context&);
using PathSource=std::function<std::vector<string>(const string&)>;
PathSource pathSource(const fs::path& cwd,const fs::path& project,fs::path installation={});
}
