// Offline CLI regression. Only launch the test copy and its bounded probe processes.
#include "nil.hpp"
#include <windows.h>
#include <fstream>
#include <iostream>
using namespace nil;
static void check(bool ok,const string& why){
    if(!ok)throw std::runtime_error(why);
}
struct Handle {
    HANDLE h=nullptr;
    Handle(HANDLE value=nullptr):h(value){}
    Handle(const Handle&)=delete;
    ~Handle(){if(h)CloseHandle(h);}
    bool alive() const {return WaitForSingleObject(h,0)==WAIT_TIMEOUT;}
    void finished() const {check(WaitForSingleObject(h,3000)==WAIT_OBJECT_0,"process still running");}
};
struct Window {
    Handle input,output,app;
    DWORD pid=0;
    string greeting;
    Window(const fs::path& exe,const fs::path& cwd,std::wstring args=L"--no-session"){
        Handle read,write;
        check(CreatePipe(&read.h,&input.h,nullptr,65536)&&CreatePipe(&output.h,&write.h,nullptr,65536)&&
              SetHandleInformation(read.h,HANDLE_FLAG_INHERIT,HANDLE_FLAG_INHERIT)&&
              SetHandleInformation(write.h,HANDLE_FLAG_INHERIT,HANDLE_FLAG_INHERIT),"pipes");
        STARTUPINFOW si{sizeof(si)};
        si.dwFlags=STARTF_USESTDHANDLES;
        si.hStdInput=read.h;si.hStdError=si.hStdOutput=write.h;
        PROCESS_INFORMATION pi{};
        auto cmd=L"\""+exe.wstring()+L"\" --plain --trust "+args;
        check(CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,cwd.c_str(),&si,&pi),"start CLI");
        CloseHandle(pi.hThread);
        app.h=pi.hProcess;pid=pi.dwProcessId;
        greeting=receive();
    }
    ~Window(){if(app.alive())TerminateProcess(app.h,4);}
    void send(string s){
        s+='\n';DWORD n;
        check(WriteFile(input.h,s.data(),DWORD(s.size()),&n,nullptr)&&n==s.size(),"send");
    }
    string receive(){
        string s;
        auto until=GetTickCount64()+8000;
        while(GetTickCount64()<until){
            char buf[4096];DWORD n;
            if(!PeekNamedPipe(output.h,nullptr,0,nullptr,&n,nullptr))break;
            if(!n){if(!app.alive())break;Sleep(5);continue;}
            check(ReadFile(output.h,buf,sizeof(buf),&n,nullptr)&&n,"read");
            s.append(buf,n);
            if(s.size()>=2&&s.compare(s.size()-2,2,"> ")==0)return s.substr(0,s.size()-2);
        }
        throw std::runtime_error("no prompt: "+s);
    }
    json jobs(const string& args){
        send("/jobs "+args);
        auto s=receive();
        auto begin=s.find('{');
        auto j=json::parse(begin==string::npos?s:s.substr(begin),nullptr,false);
        check(!j.is_discarded()&&j.at("ok")==true,args+": "+s);
        return j;
    }
    void denied(const string& args,const string& reason){
        send("/jobs "+args);
        auto s=receive();
        check(s.find(reason)!=string::npos,"expected rejection: "+args+"; got "+s);
    }
    void close(bool crash=false){
        if(crash)check(TerminateProcess(app.h,42),"simulate abrupt CLI exit");
        else send("/quit");
        app.finished();
        DWORD code;
        check(GetExitCodeProcess(app.h,&code)&&code==(crash?42:0),"CLI exit");
    }
};
static string readFile(const fs::path& path){
    std::ifstream f(path);
    check(bool(f),"missing fixture");
    return string(std::istreambuf_iterator<char>(f),{});
}
static void sessionRecovery(const fs::path& exe,const fs::path& project){
    fs::create_directories(project/".git");
    auto secondRoot=project.parent_path()/"second-app";
    fs::create_directory(secondRoot);
    fs::copy_file(exe,secondRoot/"nil.exe");
    fs::copy(exe.parent_path()/"runtime",secondRoot/"runtime",fs::copy_options::recursive);
    Window w(exe,project,L"");
    auto command=[&](string line){w.send(line);return w.receive();};
    auto description=command("/session");
    auto session=description.substr(0,description.find(' '));
    auto task=w.jobs("run --background --timeout 15 -- echo once >> actions; while [[ ! -f release ]]; do sleep 0.05; done; echo LOCAL-ONLY; exit 9");
    string id=task.at("jobId");
    check(task.at("state")=="running","job not running");
    {
        Window isolated(secondRoot/"nil.exe",project,L"");
        check(isolated.jobs("list").at("jobs").empty(),"jobs crossed app roots");
        isolated.send("/sessions");
        check(isolated.receive().find(session)==string::npos,"sessions crossed app roots");
        isolated.close();
    }
    auto fork=command("/fork 1");
    check(fork.find(id)==string::npos&&fork.find("副本")!=string::npos,"fork inherited watch or failed: "+fork);
    auto resumed=command("/resume "+session);
    check(resumed.find(id)!=string::npos&&resumed.find("running")!=string::npos,"no live status: "+resumed);
    check(command("/clone").find("副本")!=string::npos,"clone failed");
    std::ofstream(project/"release")<<"go";
    check(w.jobs("wait "+id).at("exitCode")==9,"wrong result");
    check(command("/session").find(id)==string::npos,"clone took notification");
    w.close();
    std::wstring resume=L"--resume "+fs::u8path(session).wstring();
    Window second(exe,project,resume);
    auto notice="后台任务结果 "+id;
    auto& s=second.greeting;
    check(s.find(notice)!=string::npos&&s.find(notice)==s.rfind(notice)&&s.find("退出码 9")!=string::npos&&
          s.find("LOCAL-ONLY")!=string::npos,"missing completion: "+s);
    second.send("/tree 1");second.receive();
    second.send("/export confirm notes.md");second.receive();
    second.close();
    Window third(exe,project,resume);
    check(third.greeting.find(notice)==string::npos,"duplicate notification");
    third.close();
    auto journal=readFile(exe.parent_path()/"data/sessions"/(session+".jsonl"));
    check(journal.find("job_done")!=string::npos&&journal.find("job_done")==journal.rfind("job_done")&&
          journal.find("LOCAL-ONLY")==string::npos&&readFile(project/"notes.md").find(id)==string::npos,"journal or export leak");
    check(readFile(project/"actions")=="once\n","job replayed");
}
struct Task {
    string id;
    Handle probe,watch;
    json info;
    Task(Window& w,int timeout=20){
        info=w.jobs("run --background --timeout "+std::to_string(timeout)+" -- ./probe.exe & wait");
        id=info.at("jobId");
        watch.h=OpenProcess(SYNCHRONIZE,FALSE,info.at("watchPid").get<DWORD>());
        auto until=GetTickCount64()+3000;
        while(GetTickCount64()<until){
            info=w.jobs("logs "+id);
            auto out=info.at("stdout").get<string>();
            if(out.find('\n')!=string::npos){
                probe.h=OpenProcess(SYNCHRONIZE,FALSE,std::stoul(out));
                check(probe.alive()&&watch.alive(),"probe or watcher not live");
                return;
            }
            Sleep(15);
        }
        throw std::runtime_error("missing probe: "+info.dump());
    }
    void finished(){probe.finished();watch.finished();}
};
static void recovery(const fs::path& exe,const fs::path& project,bool crash){
    Window first(exe,project);
    Task ordinary(first),kept(first);
    check(first.jobs("keep "+kept.id).at("keep")==true,"keep");
    if(!crash){
        Task timed(first,2);
        check(first.jobs("wait "+timed.id).at("state")=="timed_out","timeout");
        timed.finished();
        check(ordinary.probe.alive()&&kept.probe.alive(),"timeout killed unrelated tasks");
    }
    first.close(crash);
    ordinary.finished();
    check(kept.probe.alive(),"kept probe died with owner");
    Window next(exe,project);
    check(next.greeting.find("/jobs attach "+kept.id)!=string::npos&&next.greeting.find(ordinary.id)==string::npos,
          "wrong discovery: "+next.greeting);
    check(next.jobs("status "+ordinary.id).at("state")=="cancelled","ordinary state");
    auto orphan=next.jobs("status "+kept.id);
    check(orphan.at("owner")==0&&orphan.at("keep")==true&&orphan.at("state")=="running","stale owner: "+orphan.dump());
    if(!crash){
        auto unrelated=project.parent_path()/"unrelated";
        fs::create_directories(unrelated/".git");
        Window foreign(exe,unrelated);
        check(foreign.greeting.find(kept.id)==string::npos&&foreign.jobs("list").at("jobs").empty(),"cross-project hint");
        foreign.denied("attach "+kept.id,"不可见");
        foreign.close();
    }
    next.denied("stop "+kept.id,"尚未接管");
    auto attached=next.jobs("attach "+kept.id);
    check(attached.at("owner")==next.pid&&attached.at("started")==kept.info.at("started")&&
          attached.at("timeoutMs")==20000&&attached.at("watchStart")==kept.info.at("watchStart"),"attach restarted task");
    Window other(exe,project);
    check(other.greeting.find(kept.id)!=string::npos&&other.greeting.find("其他窗口控制中")!=string::npos,
          "missing live owner hint");
    other.denied("attach "+kept.id,"其他窗口");
    other.denied("stop "+kept.id,"其他窗口");
    auto list=other.jobs("list").at("jobs");
    bool found=false;
    for(auto& item:list)if(item.at("jobId")==kept.id)found=item.at("owner")==next.pid;
    check(found,"wrong owner in list");
    auto until=GetTickCount64()+2000;
    for(;;){
        auto logs=next.jobs("logs "+kept.id+" "+orphan.at("nextCursor").dump());
        if(logs.at("stdout").get<string>().find("out")!=string::npos&&
           logs.at("stderr").get<string>().find("err")!=string::npos)break;
        check(GetTickCount64()<until,"no further logs: "+logs.dump());
        Sleep(15);
    }
    // Stale birth time and an unrelated job record pointing to a live channel must both fail closed.
    for(bool stale:{true,false}){
        auto id=stale?kept.id:ordinary.id;
        auto path=exe.parent_path()/"data/jobs"/(id+".json");
        auto original=json::parse(std::ifstream(path));
        auto fake=kept.info;fake["jobId"]=id;
        if(stale)fake["watchStart"]=0;
        std::ofstream(path)<<fake;
        check(next.jobs("status "+id).at("state")=="lost","stale record trusted");
        next.denied("stop "+id,"失联");
        check(kept.probe.alive(),"wrong job stopped");
        std::ofstream(path)<<original;
    }
    if(crash){
        next.close(true);
        check(other.jobs("attach "+kept.id).at("owner")==other.pid,"second takeover");
        check(other.jobs("unkeep "+kept.id).at("keep")==false,"unkeep");
        other.close();
    }else{
        check(next.jobs("stop "+kept.id).at("state")=="cancelled","stop");
        next.close();other.close();
    }
    kept.finished();
    check(!fs::exists(exe.parent_path()/"data/jobs"/(kept.id+".keep")),"leaked hint");
}
int wmain(int argc,wchar_t** argv) try {
    if(argc==1&&fs::path(argv[0]).filename()==L"probe.exe"){
        std::cout<<GetCurrentProcessId()<<std::endl;
        for(int i=0;i<600;++i){std::cout<<"out"<<std::endl;std::cerr<<"err"<<std::endl;Sleep(50);}
        return 0;
    }
    bool sessions=argc==3&&std::wstring(argv[2])==L"--sessions";
    check(argc==2||sessions,"nil path");
    _wputenv_s(L"DEEPSEEK_API_KEY",L"");
    auto base=fs::current_path()/("jobs-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
    check(fs::create_directory(base),"test directory");
    fs::path source=argv[1],app=base/"app",exe=app/"nil.exe";
    fs::create_directories(app/"runtime/git/tmp");
    fs::copy_file(source,exe);
    for(fs::path dir:{"runtime/git/mingw64/bin","runtime/git/usr/bin"}){
        fs::create_directories(app/dir);
        for(auto& f:fs::directory_iterator(source.parent_path()/dir)){
            auto name=f.path().filename();
            if(name=="bash.exe"||name=="git.exe"||name=="sleep.exe"||name.extension()==".dll")
                fs::copy_file(f.path(),app/dir/name);
        }
    }
    if(sessions){sessionRecovery(exe,base/"project");return 0;}
    for(bool crash:{false,true}){
        auto project=base/(crash?L"异常 退出":L"正常 退出");
        fs::create_directories(project/".git");
        fs::copy_file(argv[0],project/"probe.exe");
        recovery(exe,project,crash);
    }
    std::cout<<"job recovery ok\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
