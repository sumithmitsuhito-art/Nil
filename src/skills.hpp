#pragma once
#include "nil.hpp"
#include <sstream>

namespace nil {
json skillCatalog(Context&);
struct SkillText {
    std::map<string,string> instructions;
    string full()const{
        string text;
        for(auto& [id,part]:instructions)text+=part;
        return text;
    }
};
SkillText skillText(Context&);
void installViews(Context&);
json availableViews(Context&);
std::string selectView(Context&,const std::string& id,const std::string& revision={},bool run=false);
void forgetViewApproval(const fs::path& root,const string& id,const string& revision);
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
