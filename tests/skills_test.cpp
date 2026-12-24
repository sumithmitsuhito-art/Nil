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
        auto status=[&]{return skillCatalog(c).at("skills").at("demo");};
        auto denied=[](auto action){
            bool failed=false;
            try{action();}catch(const std::exception&){failed=true;}
            requireSkill(failed,"action unexpectedly succeeded");
        };
        auto command=[&](string s){skillCommand(c,"/skills "+s);};
        auto session=[&](string s){
            c.session=s;
            initSkills(c);
            skillSession(c);
            skillSession(c);
        };
        requireSkill(status().at("uses")==0,"self tests counted");
        auto script=c.root/"data/versions/demo"/rev/"run.sh";
        std::ofstream(script)<<"echo '{\"ok\":false}'\n";
        denied([&]{skillCall(c,"demo_echo",json::object());});
        std::ofstream(script)<<"echo '{\"ok\":true}'\n";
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
        skillCommand(c,"/skill demo");
        requireSkill(status().at("uses")==1,"repeated use");
        for(string id:{"two","test","three"}){
            session(id);
            skillCommand(c,"/skill demo");
        }
        requireSkill(status().at("uses")==3&&status().at("priority")=="P1","session dedup/early promotion");
        for(int i=1;i<=31;++i){
            session("idle-"+std::to_string(i));
            auto row=status();
            requireSkill(row.at("idle")==i-1&&row.at("priority")==(i<=10?"P0":i<=30?"P1":"P2"),"idle threshold");
            requireSkill(row.at("loaded")==(i<=10),"wrong automatic activation");
        }
        requireSkill(skillPrompt(c).empty(),"P2 leaked");
        skillCommand(c,"/skill demo");
        requireSkill(status().at("priority")=="P2","early revival");
        session("revived");
        requireSkill(status().at("priority")=="P1","revival failed");
        command("pin demo P2");
        session("pinned");
        skillCommand(c,"/skill demo");
        session("still-pinned");
        requireSkill(status().at("priority")=="P2","manual pin lost");
        command("auto demo");
        command("lock demo");
        call("checkout");
        denied([&]{call("apply");});
        requireSkill(status().at("revision")==rev&&status().contains("draft"),"locked baseline lost");
        command("unlock demo");
        command("settings update off");
        denied([&]{call("apply");});
        command("settings update on");
        command("discard demo");
        command("scope demo global");
        requireSkill(status().at("uses")==0,"scope stats leak");
        command("scope demo project");
        auto cwd=c.cwd;
        c.cwd=c.root/"other";
        session("other");
        requireSkill(skillCatalog(c).at("skills").empty(),"project leak");
        c.cwd=cwd;
        session("again");
        skillCommand(c,"/skills disable demo");
        denied([&]{call("load");});
        requireSkill(skillPrompt(c).empty(),"disabled prompt");
        command("settings create off");
        auto make=[&]{return skillCall(c,"skill",{{"action","checkout"},{"id","extra"}});};
        denied(make);
        command("settings create on");
        command("settings persist off");
        make();
        command(R"(write extra {"description":"extras","instructions":"private temporary"})");
        auto trial=skillCall(c,"skill",{{"action","apply"},{"id","extra"}});
        requireSkill(trial.at("temporary")==true&&skillPrompt(c).find("private temporary")!=string::npos,"temporary activation");
        session("next");
        requireSkill(skillPrompt(c).empty()&&!skillCatalog(c).at("skills").contains("extra"),"temporary persisted");
        command("settings persist on");
        command("new oversized");
        command("write oversized "+json{{"instructions",string(33000,'a')}}.dump());
        command("apply oversized");
        for(int i=0;i<3;i++){
            session("large-"+std::to_string(i));
            skillCommand(c,"/skill oversized");
        }
        session("large-cap");
        auto large=skillCatalog(c).at("skills").at("oversized");
        requireSkill(large.at("priority")=="P1"&&large.at("reason")=="P0 超出预算","budget exceeded");
        command("pin oversized P0");
        session("large-pin");
        requireSkill(skillPrompt(c).size()>33000,"manual P0 truncated");
        command("disable oversized");
        command("settings grading off");
        session("grading-off");
        requireSkill(skillCatalog(c).at("settings").at("grading")==false,"grading preference lost");
        command("settings grading on");
        command("new notes prompt");
        command(R"(write notes {"description":"note","instructions":"local","prompt":"Hi {{args}}"})");
        command("apply notes");
        string output;
        c.emit=[&](string s){output+=s;};
        skillCommand(c,"/skill notes run Nil");
        requireSkill(output=="Hi Nil\n","prompt expansion");
        c.emit=[](string){};
        auto src=c.cwd/"sample";
        fs::create_directories(src/".git");
        std::ofstream(src/"SKILL.md")<<"# sample\nsource\n";
        std::ofstream(src/"skill.json")<<R"({"id":"sample","schemaVersion":1,"requires":["missing"]})";
        command("import sample");
        denied([&]{command("apply sample");});
        command("discard sample");
        std::ofstream(src/"skill.json")<<R"({"id":"sample","schemaVersion":1})";
        command("import sample");
        command("apply sample");
        auto first=skillCatalog(c).at("skills").at("sample").at("revision").get<string>();
        command("remove sample");
        requireSkill(fs::exists(src/".git")&&fs::exists(c.root/"data/versions/sample"/first/"SKILL.md"),"destructive remove");
        std::ofstream(src/"SKILL.md")<<"# sample\nupdated\n";
        command("import sample");
        command("apply sample");
        requireSkill(skillCatalog(c).at("skills").at("sample").at("history").size()==2,"removed history lost");
        // v0.5 rows lack slot and byte metadata. Bulk P1/P2 rows never
        // need a directory on disk for discovery.
        auto file=c.root/"data/skills/index.json";
        auto index=json::parse(std::ifstream(file));
        for(int i=0;i<500;++i)index["entries"]["entry-"+std::to_string(i)]={
            {"scope","global"},{"priority",i<100?"P1":"P2"},{"revision","abc"},
            {"history",{"abc"}},{"uses",4},{"description",string(120,'x')}};
        std::ofstream(file)<<index.dump();
        session("legacy");
        requireSkill(skillPrompt(c).size()<=4096&&skillCatalog(c).at("skills").at("entry-0").at("uses")==4,"catalog budget/legacy");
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



