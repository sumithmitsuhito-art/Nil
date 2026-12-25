#include "workflow.hpp"
#include <windows.h>
#include <fstream>
#include <thread>
#include <algorithm>
using namespace nil;
#define CHECK(x) if(!(x)){fprintf(stderr,"failed: %s\n",#x);return 1;}
int main(){
    Context c;
    c.root=fs::current_path()/("workflow-"+std::to_string(GetTickCount64()));
    CHECK(fs::create_directory(c.root));
    auto p=c.root/"project",cwd=p/"src";
    auto dir=c.root/"data"/"sessions";
    for(auto d:{dir,cwd/L"文 件",cwd/"build",cwd/".git",cwd/"generated"})fs::create_directories(d);
    std::ofstream(p/".gitignore")<<"*.tmp\n/src/generated/\n";
    std::ofstream(cwd/".gitignore")<<"**/*.bak\n!ok.tmp\n";
    for(auto name:{L"文 件/好.cpp",L"文 件/no.bak",L"no.tmp",L"ok.tmp",L".git/no",L"build/no",L"generated/no"})
        std::ofstream(cwd/name)<<"x";
    auto source=pathSource(cwd,p);
    for(int i=0;i<100&&source("").empty();++i)std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK(source("").size()==4); // .gitignore, ok.tmp, directory and its source file
    CHECK(source("no").empty()||source("no")==std::vector<string>{".gitignore"});
    CHECK(source("好.CPP").at(0)=="文 件/好.cpp");
    CHECK(source("文 件\\好").size()==1);
    fs::create_directories(cwd/"data/credentials");
    fs::create_directories(cwd/"runtime/git");
    auto filtered=pathSource(cwd,p,cwd);
    for(int i=0;i<100&&filtered("").empty();++i)std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK(filtered("").size()==4&&filtered("credentials").empty()&&filtered("git/").empty());
    c.state["project"]="here";
    std::ofstream out(dir/"session.jsonl");
    out<<"broken\n";
    auto add=[&](string project,json text,int time,bool child=false){
        out<<json{{"project",project},{"time",time},{"child",child},{"messages",json::array({json{{"role","user"},{"content",text}}})}}.dump()<<"\n";
    };
    add("here","last",5);add("here","first\n测试",1);add("here","last",0);
    add("here","sub",4,true);add("else","other",5);add("here",json::array(),4);
    out<<R"({"project":"here","time":4,"child":false,"event":"agent_report","messages":[{"role":"user","content":"report"}]})"<<"\n";
    for(auto s:{" /AuTh x","!!","!echo","a\n/auth","sk-fake","api_key=fake"," /skills  write id {}"})add("here",s,7);
    out.close();
    CHECK(projectInputs(c)==std::vector<string>({"first\n测试","last"}));
    c.state["temporary"]=true;
    CHECK(projectInputs(c).empty());
}
