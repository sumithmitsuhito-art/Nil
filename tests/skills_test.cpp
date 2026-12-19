// Link with runtime.cpp, skills.cpp, subagent.cpp. Run alongside runtime/git.
#include "skills.hpp"
#include <fstream>
#include <iostream>
#include <windows.h>
namespace nil {
json webPost(Context&,const string&,const json&){throw std::runtime_error("offline");}
string runAgent(Context& c,const string&){
    requireSkill(c.child&&c.state.at("writePaths").empty()&&skillTools(c).empty(),"child scope");
    return "report";
}
}
int main(){
    using namespace nil;
    Context c;
    try{
        initData();
        c.root=fs::current_path()/("sample-"+std::to_string(GetTickCount64()));
        c.cwd=c.root/"project";
        fs::create_directories(c.cwd);
        c.session="test";
        c.emit=[](string){};
        initSkills(c);
        auto call=[&](string op,string arg=""){
            return skillCall(c,"skill",{{"action",op},{"id","demo"},{"revision",arg}});
        };
        auto draft=fs::u8path(call("create").at("path").get<string>());
        std::ofstream(draft/"skill.json")<<R"({"id":"demo","schemaVersion":1,"tools":[{
            "name":"demo_echo","description":"output","entry":"run.sh",
            "inputSchema":{"type":"object","properties":{},"additionalProperties":false},
            "tests":[{"input":{},"output":{"ok":true}},{"input":{"bad":1},"error":true}]}]})";
        std::ofstream(draft/"run.sh")<<"echo '{\"ok\":true}'\n";
        auto rev=call("apply").at("entry").at("revision").get<string>();
        draft=fs::u8path(call("checkout").at("path").get<string>());
        std::ofstream(draft/"run.sh")<<"exit 1\n";
        bool failed=false;
        try{call("apply");}catch(...){failed=true;}
        requireSkill(failed&&skillCall(c,"demo_echo",json::object()).at("ok")==true,"old tool lost");
        std::ofstream(draft/"run.sh")<<"echo '{\"ok\":true}'\n";
        std::ofstream(draft/"SKILL.md")<<"# demo\nnew version\n";
        call("apply");
        requireSkill(skillPrompt(c).find("new version")!=string::npos,"activation failed");
        call("rollback",rev);
        requireSkill(skillPrompt(c).find("new version")==string::npos,"rollback failed");
        skillCommand(c,"/skills disable demo");
        requireSkill(skillPrompt(c).empty(),"disabled prompt");
        auto spawn=skillCall(c,"subagent",{{"action","spawn"},{"role","research"},{"task","test"},{"acceptance","report"}});
        auto wait=skillCall(c,"subagent",{{"action","wait"},{"agentId",spawn.at("agent").at("agentId")}});
        requireSkill(wait.at("agent").at("summary")=="report","missing report");
        shutdownSkills(c);
        std::cout<<"skills passed\n";
    }catch(const std::exception& e){
        shutdownSkills(c);
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}



