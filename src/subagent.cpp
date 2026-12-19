#include "skills.hpp"
#include <mutex>
#include <condition_variable>
#include <thread>
#include <chrono>
#include <algorithm>
#include <windows.h>

namespace nil {
namespace {
using namespace std::chrono;
struct Agent {
    Context ctx;
    string parent,id,role,task,acceptance,status="queued",result,messages;
    std::vector<fs::path> paths;
    std::vector<string> events;
    int timeout=0,tokens=0;
    bool done=false;
    steady_clock::time_point start,end;
    std::thread worker;
};
std::mutex gate;
std::condition_variable changed;
std::vector<std::shared_ptr<Agent>> agents;
int parallel=2;
bool stopping=false;

bool inside(const fs::path& file,const fs::path& dir){
    auto f=file.begin();
    for(auto& d:dir){
        if(f==file.end() || _wcsicmp(f->c_str(),d.c_str())) return false;
        ++f;
    }
    return true;
}
bool overlaps(const Agent& a,const fs::path& target){
    for(auto& p:a.paths)
        if(inside(target,p)||inside(p,target)) return true;
    return false;
}
bool ready(const Agent& a){
    int running=0;
    for(auto& other:agents){
        if(other->status!="running") continue;
        if(++running>=parallel) return false;
        for(auto& p:a.paths) if(overlaps(*other,p)) return false;
    }
    return true;
}
json report(const Agent& a){
    json paths=json::array();
    for(auto& p:a.paths) paths.push_back(p.u8string());
    return {{"agentId",a.id},{"parent",a.parent},{"role",a.role},{"task",a.task},{"status",a.status},
        {"writePaths",paths},{"summary",a.result},{"tokens",a.tokens},{"timeoutMs",a.timeout},
        {"elapsedMs",duration_cast<milliseconds>((a.done?a.end:steady_clock::now())-a.start).count()}};
}
void run(Agent& a){
    std::unique_lock lock(gate);
    auto cancel=a.ctx.cancel;
    changed.wait(lock,[&]{return *cancel||ready(a);});
    bool expired=false,finished=false;
    if(!*cancel){
        a.status="running";
        auto deadline=steady_clock::now()+milliseconds(a.timeout);
        lock.unlock();
        string answer;
        bool failed=false;
        try{
            std::thread timer([&]{
                std::unique_lock timerLock(gate);
                if(!changed.wait_until(timerLock,deadline,[&]{return finished||*cancel;})){
                    expired=true;
                    *cancel=true;
                }
            });
            try{answer=runAgent(a.ctx,a.task+"\n验收条件 "+a.acceptance);}
            catch(const std::exception& e){failed=true;answer=e.what();}
            catch(...){failed=true;answer="agent error";}
            lock.lock();
            finished=true;
            changed.notify_all();
            lock.unlock();
            timer.join();
            lock.lock();
        } catch(const std::exception& e) {
            if(!lock.owns_lock()) lock.lock();
            answer=e.what(); failed=true;
        }
        a.tokens=a.ctx.state.value("tokens",0);
        a.result=answer;
        a.status=failed?"failed":"completed";
    }
    if(*cancel){
        a.status=expired?"timeout":"cancelled";
        a.result+="\n已写入的改动保留，请检查 writePaths。";
    }
    a.end=steady_clock::now();
    a.done=true;
    changed.notify_all();
}
fs::path resolve(const fs::path& root,const string& path){
    auto p=fs::weakly_canonical(root/fs::u8path(path));
    requireSkill(inside(p,root),"outside delegated directory");
    return p;
}
void start(Agent& a){
    if(a.worker.joinable()) a.worker.join();
    a.done=false;
    a.status="queued";
    a.start=steady_clock::now();
    a.ctx.cancel=std::make_shared<std::atomic_bool>(false);
    a.worker=std::thread(run,std::ref(a));
}
}

bool busyPath(Context& c,const fs::path& path){
    auto target=fs::weakly_canonical(path);
    std::lock_guard lock(gate);
    for(auto& a:agents)
        if(a->status=="running"&&a->ctx.session!=c.session&&overlaps(*a,target)) return true;
    return false;
}
string agentMessages(Context& c){
    std::lock_guard lock(gate);
    for(auto& a:agents)
        if(a->ctx.session==c.session) return std::exchange(a->messages,string{});
    return {};
}
void stopAgents(){
    {
        std::lock_guard lock(gate);
        stopping=true;
        for(auto& a:agents) *a->ctx.cancel=true;
    }
    changed.notify_all();
    for(auto& a:agents) if(a->worker.joinable()) a->worker.join();
    agents.clear();
    stopping=false;
}

json agentCall(Context& c,json args,bool user){
    requireSkill(!c.child,"recursive delegation disabled");
    string op=args.value("action","list");
    auto& policy=c.state["agentPolicy"];
    if(policy.is_null()) policy={{"enabled",true},{"parallel",2},{"timeoutMs",300000},{"tokenBudget",30000}};
    std::unique_lock lock(gate);
    if(op=="settings"&&user){
        auto changes=args.value("changes",json::object());
        auto updated=policy;
        updated.update(changes);
        int limit=updated.at("parallel");
        requireSkill(updated.at("enabled").is_boolean()&&limit>=1&&limit<=8&&
            updated.value("tokenBudget",0)>0&&updated.value("timeoutMs",0)>0,"invalid agent settings");
        policy=updated;
        parallel=limit;
        changed.notify_all();
        return {{"ok",true},{"session",policy}};
    }
    if(op=="spawn"){
        requireSkill(!stopping&&policy.value("enabled",true),"delegation disabled");
        requireSkill(agents.size()<128,"agent limit reached");
        auto job=std::make_shared<Agent>();
        Agent& a=*job;
        a.parent=c.session;
        a.id="A"+std::to_string(agents.size()+1);
        a.role=args.at("role");
        a.task=args.at("task");
        a.acceptance=args.at("acceptance");
        requireSkill(!a.task.empty()&&!a.acceptance.empty(),"task and acceptance required");
        auto& ctx=a.ctx;
        ctx.child=true;
        ctx.root=c.root;
        ctx.key=c.key;
        ctx.session=c.session+"-"+a.id+"-"+std::to_string(GetTickCount64());
        ctx.model=args.value("model",c.model);
        ctx.thinking=args.value("effort",c.thinking);
        a.timeout=args.value("timeoutMs",policy.value("timeoutMs",300000));
        int budget=args.value("tokenBudget",policy.value("tokenBudget",30000));
        requireSkill(a.timeout>0&&a.timeout<=policy.at("timeoutMs")&&budget>0&&budget<=policy.at("tokenBudget"),"over budget");
        ctx.cwd=resolve(fs::canonical(c.cwd),args.value("cwd","."));
        requireSkill(fs::is_directory(ctx.cwd),"missing cwd");
        ctx.rules=c.rules;
        string extra;
        if(a.role=="skill"){
            string id=args.at("skillId");
            lock.unlock();
            auto draft=skillCall(c,"skill",{{"action","checkout"},{"id",id}});
            lock.lock();
            ctx.cwd=fs::u8path(draft.at("path").get<string>());
            a.paths.push_back(ctx.cwd);
            extra="\n仅制作 "+id+" 的候选文件。基线 "+draft.dump()+
                "。检查能否复用。说明用途、参数、权限、依赖、错误处理和调用示例。优先提示词，其次 Bash。"
                "skill.json 示例 {\"schemaVersion\":1,\"id\":\""+id+"\",\"requires\":[\"bash\"],"
                "\"tools\":[{\"name\":\"example\",\"description\":\"example\",\"entry\":\"example.sh\","
                "\"inputSchema\":{\"type\":\"object\",\"properties\":{},\"additionalProperties\":false},"
                "\"tests\":[{\"input\":{},\"output\":{\"ok\":true}},{\"input\":{\"bad\":1},\"error\":true}]}]}。"
                "使用 stdin/stdout JSON。主任务负责运行测试与验收。";
        }else if(a.role=="code"){
            for(string path:args.at("writePaths")) a.paths.push_back(resolve(ctx.cwd,path));
            requireSkill(!a.paths.empty(),"code requires writePaths");
        }else requireSkill(a.role=="research"||a.role=="test","invalid role");
        json paths=json::array(),tools={"read"};
        for(auto& p:a.paths) paths.push_back(p.u8string());
        if(!a.paths.empty()) tools={"read","write","edit"};
        ctx.state={{"project",a.role=="skill"?ctx.cwd.u8string():c.state.value("project",c.cwd.u8string())},
            {"trusted",true},{"temporary",c.state.value("temporary",false)},{"tools",tools},{"writePaths",paths},
            {"tokenBudget",budget},{"system","独立子任务 "+a.role+"。仅处理简报，不委派、不提交、不扩大范围。"
                "写入范围 "+paths.dump()+"。参考 "+args.value("contextRefs",json::array()).dump()+
                "。没有执行权限时只做静态检查。报告 summary、changedFiles、checks、openIssues 和证据，明确未运行项。"+extra}};
        if(a.role=="skill") ctx.state["drafts"]=paths;
        ctx.emit=[&a](string s){
            std::lock_guard guard(gate);
            if(a.events.size()<500) a.events.push_back(s.substr(0,4096));
        };
        agents.push_back(job);
        start(a);
        return {{"ok",true},{"agent",report(a)}};
    }
    if(op=="list"){
        json list=json::array();
        for(auto& a:agents) if(a->parent==c.session) list.push_back(report(*a));
        return {{"ok",true},{"agents",list}};
    }
    for(auto& job:agents){
        Agent& a=*job;
        if(a.parent!=c.session||a.id!=args.value("agentId","")) continue;
        if(op=="cancel"){
            *a.ctx.cancel=true;
            changed.notify_all();
        }else if(op=="wait"){
            changed.wait_for(lock,milliseconds(std::clamp(args.value("waitMs",10000),0,60000)),[&]{return a.done;});
        }else if(op=="resume"){
            requireSkill(a.done&&policy.value("enabled",true),"resume blocked");
            a.task=args.at("message");
            a.ctx.state.erase("tokens");
            start(a);
        }else if(op=="send"){
            requireSkill(!a.done,"use resume");
            a.messages+="\n"+args.at("message").get<string>();
        }else requireSkill(op=="status"||(user&&op=="open"),"unknown action");
        json out={{"ok",true},{"agent",report(a)}};
        if(op=="open") out["events"]=a.events;
        return out;
    }
    throw std::runtime_error("unknown agent");
}

json agentArgs(std::istringstream& in){
    string op=nextWord(in);
    if(op=="new"||op=="spawn"){
        auto args=json::parse(tail(in));
        args["action"]="spawn";
        return args;
    }
    if(op=="settings"){
        string value=tail(in);
        return {{"action",op},{"changes",value.empty()?json::object():json::parse(value)}};
    }
    auto id=nextWord(in);
    return {{"action",op.empty()?"list":op},{"agentId",id},{"message",tail(in)}};
}
}


