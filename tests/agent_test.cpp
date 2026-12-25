#include "skills.hpp"
#include <windows.h>
#include <fstream>
#include <iostream>
#include <thread>
using namespace nil;

namespace nil {
json webPost(Context&,const string&,const json&){throw std::runtime_error("offline");}
string runAgent(Context& c,const string& task){
    requireSkill(c.child&&skillTools(c).empty(),"unexpected child rights");
    initRuntime(c);
    if(task.rfind("hold",0)==0){
        while(!*c.cancel&&agentMessages(c).empty()) Sleep(10);
        if(*c.cancel)return "cancelled";
    }
    if(c.state.contains("drafts")){
        runtimeCall(c,"write",{{"path","example.txt"},{"content","draft"}});
        return "draft ready";
    }
    if(c.state.at("tools").size()>1){
        string name=task.substr(0,task.find('\n'));
        name=name.substr(name.find_last_of(" ")+1);
        runtimeCall(c,"write",{{"path",name},{"content","test"}});
        return name;
    }
    bool denied=false;
    try{runtimeCall(c,"bash",{{"action","run"},{"command","echo unexpected"}});}
    catch(...){denied=true;}
    requireSkill(denied,"child bash");
    return task.find("TEST-PASS")!=string::npos?"evidence":"research";
}
}
int wmain(){
    Context c;
    try{
        initData();
        c.root=fs::current_path()/("test-"+std::to_string(GetTickCount64()));
        c.cwd=c.root/"project";
        fs::create_directories(c.cwd);
        c.session="parent";
        c.emit=[](string){};
        initRuntime(c);
        initSkills(c);
        auto action=[&](string op,string id,string message=""){
            auto r=agentCall(c,{{"action",op},{"agentId",id},{"message",message},{"waitMs",3000}},false);
            return r.at("agent");
        };
        auto spawn=[&](string role,string task,string path="",string test=""){
            json a={{"action","spawn"},{"role",role},{"task",task},{"acceptance","verify"},{"skillId","sample"}};
            if(!path.empty())a["writePaths"]={path};
            if(!test.empty())a["testId"]=test;
            return agentCall(c,a,false).at("agent").at("agentId").get<string>();
        };
        auto waitRunning=[&](string id){
            for(int i=0;i<200;i++){
                if(action("status",id).at("status")=="running")return;
                Sleep(5);
            }
            throw std::runtime_error("agent didn't start");
        };
        auto a=spawn("code","hold a","a");
        waitRunning(a);
        auto b=spawn("code","hold b","b");
        waitRunning(b);
        auto d=spawn("code","a","a");
        requireSkill(action("status",d).at("status")=="queued"&&busyPath(c,c.cwd/"a"),"expected queue");
        action("send",b,"finish");
        auto written=action("wait",b);
        requireSkill(!written.at("changedFiles").empty()&&action("status",d).at("status")=="queued","overlap");
        action("cancel",a);
        requireSkill(action("wait",a).at("status")=="cancelled","cancel");
        requireSkill(action("wait",d).at("status")=="completed","dequeue");
        c.childModel="small";c.childEffort="low";
        c.models["small"].levels={"low"};
        auto selected=agentCall(c,{{"action","spawn"},{"role","research"},{"task","read"},
                       {"acceptance","ok"},{"model","other"},{"effort","max"}},false).at("agent");
        requireSkill(selected.at("model")=="small"&&selected.at("effort")=="low","ignored user choice");
        c.childEffort="max";
        bool blocked=false;
        try{spawn("research","read");}catch(...){blocked=true;}
        requireSkill(blocked,"invalid effort accepted");
        c.childModel=c.childEffort="auto";
        requireSkill(action("wait",selected.at("agentId")).at("model")=="small","changed active choice");
        auto r=spawn("research","read");
        for(int n=0;n<200&&action("status",r).at("status")!="completed";++n)Sleep(5);
        c.session="other";
        requireSkill(agentMessages(c).empty(),"crossed session");
        c.session="parent";
        requireSkill(!agentMessages(c).empty()&&agentMessages(c).empty(),"delivery count");
        action("resume",r,"again");
        requireSkill(action("wait",r).at("attempt")==2,"resume");
        auto skill=action("wait",spawn("skill","author"));
        requireSkill(skill.at("summary")=="draft ready","skill candidate");
        skillCommand(c,R"(/agents settings {"roles":["test","code"],"writePaths":["out"],"tests":{"smoke":{"command":"echo TEST-PASS","sources":["a"],"outputs":["out"]},"slow":{"command":"sleep 15","sources":["a"],"outputs":[]}}})");
        int denied=0;
        try{spawn("code","outside","outside");}catch(...){denied++;}
        try{spawn("research","disabled");}catch(...){denied++;}
        requireSkill(denied==2,"settings ignored");
        auto test=spawn("test","run","","smoke");
        auto check=action("wait",test);
        requireSkill(check.at("summary")=="evidence","test result missing "+check.dump());
        std::ofstream(c.cwd/"a")<<"changed";
        requireSkill(action("status",test).at("checks").at("stale")==true,"staleness");
        auto slow=spawn("test","stop","","slow");
        waitRunning(slow);
        Sleep(150);
        action("cancel",slow);
        requireSkill(action("wait",slow).at("status")=="cancelled","test process still running");
        shutdownSkills(c);
        std::cout<<"agent tests passed\n";
    }catch(const std::exception& e){
        std::cerr<<e.what()<<"\n"<<agentStatus(c);
        shutdownSkills(c);
        return 1;
    }
}
