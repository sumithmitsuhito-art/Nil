#pragma once
#include "nil.hpp"
#include <sstream>

namespace nil {
json skillCatalog(Context&);
void skillSession(Context&);
inline void requireSkill(bool ok, const string& message) {
    if(!ok) throw std::runtime_error(message);
}
inline string nextWord(std::istringstream& in){
    string s;
    in >> s;
    return s;
}
inline string tail(std::istringstream& in){
    string s;
    std::getline(in >> std::ws,s);
    return s;
}
json agentCall(Context&,json,bool);
json agentArgs(std::istringstream&);
bool busyPath(Context&,const fs::path&);
json agentPolicy(const Context&);
string agentVersion(const fs::path&);
ProcResult managedProcess(const fs::path&,const std::vector<string>&,string,int,const std::atomic_bool*);
void stopAgents();
}
