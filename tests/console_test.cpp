// Real Windows console regression, no API. Only execute an isolated app copy.
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <filesystem>
#include <iostream>
#include <fstream>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <stdexcept>
#include <string>
#include <vector>
#include <chrono>
#include <algorithm>
#include <nlohmann/json.hpp>
namespace fs=std::filesystem;
using namespace std::chrono;
using std::string;
static void check(bool ok,const char* message){
    if(!ok)throw std::runtime_error(message);
}

struct Pipe {
    HANDLE read=nullptr,write=nullptr;
    Pipe(){check(CreatePipe(&read,&write,nullptr,65536),"pipe");}
    static void drop(HANDLE& h){if(h)CloseHandle(h);h=nullptr;}
    ~Pipe(){drop(read);drop(write);}
};
struct ConsoleTest {
    Pipe input,output;
    HPCON terminal=nullptr;
    HANDLE app=nullptr;
    std::thread reader;
    std::mutex mu;
    std::condition_variable changed;
    string data;
    size_t offset=0;
    ~ConsoleTest(){
        if(app&&WaitForSingleObject(app,0)==WAIT_TIMEOUT)TerminateProcess(app,4);
        Pipe::drop(input.write);
        if(terminal)ClosePseudoConsole(terminal);
        if(reader.joinable())reader.join();
        if(app)CloseHandle(app);
    }
    void start(const fs::path& image,const std::wstring& args,bool persist=false){
        check(SUCCEEDED(CreatePseudoConsole({112,32},input.read,output.write,0,&terminal)),"CreatePseudoConsole");
        Pipe::drop(input.read);Pipe::drop(output.write);
        reader=std::thread([this]{
            char bytes[8192];DWORD n=0;
            while(ReadFile(output.read,bytes,sizeof bytes,&n,nullptr)&&n){
                std::lock_guard lock(mu);
                if(data.size()<4194304)data.append(bytes,n);
                changed.notify_one();
            }
        });
        SIZE_T size=0;
        InitializeProcThreadAttributeList(nullptr,1,0,&size);
        std::vector<char> attrs(size);
        STARTUPINFOEXW info{};info.StartupInfo.cb=sizeof(info);
        info.lpAttributeList=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrs.data());
        check(InitializeProcThreadAttributeList(info.lpAttributeList,1,0,&size),"attribute list");
        check(UpdateProcThreadAttribute(info.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
                                       terminal,sizeof(terminal),nullptr,nullptr),"pseudo handle");
        PROCESS_INFORMATION proc{};
        std::wstring cmd=L"\""+image.wstring()+L"\" --trust "+(persist?L"":L"--no-session ")+args;
        // Don't let CTest's redirected pipes replace pseudo-console handles.
        DWORD stdio[]={STD_INPUT_HANDLE,STD_OUTPUT_HANDLE,STD_ERROR_HANDLE};
        HANDLE orig[3];
        for(int i=0;i<3;++i){orig[i]=GetStdHandle(stdio[i]);SetStdHandle(stdio[i],nullptr);}
        auto ok=CreateProcessW(image.c_str(),cmd.data(),nullptr,nullptr,FALSE,EXTENDED_STARTUPINFO_PRESENT,
                               nullptr,image.parent_path().c_str(),&info.StartupInfo,&proc);
        for(int i=0;i<3;++i)SetStdHandle(stdio[i],orig[i]);
        DeleteProcThreadAttributeList(info.lpAttributeList);
        check(ok,"spawn");app=proc.hProcess;CloseHandle(proc.hThread);
    }
    void send(const string& text){
        std::lock_guard lock(mu);
        offset=data.size();DWORD n;
        check(WriteFile(input.write,text.data(),DWORD(text.size()),&n,nullptr)&&n==text.size(),"write");
    }
    void expect(const string& marker,int timeout=7000){
        std::unique_lock lock(mu);
        if(!changed.wait_for(lock,milliseconds(timeout),[&]{return data.find(marker,offset)!=string::npos;})){
            auto tail=data.substr(offset);
            std::cerr<<"waiting for "<<marker<<", received "<<tail.size()<<" bytes\n";
            for(auto ch:tail.substr(tail.size()>550?tail.size()-550:0))
                if(ch!='\x1b')std::cerr<<ch;
            throw std::runtime_error("expected output missing");
        }
    }
    void quit(){
        send("/quit\r");
        check(WaitForSingleObject(app,5000)==WAIT_OBJECT_0,"quit timeout");
        DWORD status;check(GetExitCodeProcess(app,&status)&&!status,"unexpected exit");
    }
};
static void prepare(const fs::path& source,const fs::path& app){
    check(fs::create_directory(app),"duplicate test path");
    // Prevent the parent source checkout becoming the simulated project.
    check(fs::create_directory(app/".git"),"project boundary");
    fs::copy_file(source,app/"nil.exe");
    for(fs::path dir:{"runtime/git/mingw64/bin","runtime/git/usr/bin"}){
        fs::create_directories(app/dir);
        for(auto& f:fs::directory_iterator(source.parent_path()/dir)){
            const auto& name=f.path().filename();
            if(name=="git.exe"||name=="bash.exe"||name=="sleep.exe"||name.extension()==".dll")
                fs::copy_file(f.path(),app/dir/name);
        }
    }
}
static void benchmark(const fs::path& exe,bool persist=false){
    std::vector<double> startup,echo;
    for(int i=0;i<=50;++i){
        ConsoleTest t;
        auto begin=steady_clock::now();
        t.start(exe,L"",persist);
        t.expect("输入 /auth");
        auto ready=steady_clock::now();
        t.send("Q");t.expect("Q");
        auto end=steady_clock::now();
        t.send("\x15");Sleep(30);
        t.quit();
        double startMs=duration<double,std::milli>(end-begin).count();
        if(i==0)std::cout<<"first provision and echo "<<startMs<<" ms\n";
        else{
            startup.push_back(startMs);
            echo.push_back(duration<double,std::milli>(end-ready).count());
        }
    }
    auto summary=[](const char* label,std::vector<double>& samples){
        std::sort(samples.begin(),samples.end());
        std::cout<<label<<" n="<<samples.size()<<" p50="<<(samples[24]+samples[25])/2
                 <<" ms p95="<<samples[47]<<" ms\n";
    };
    summary("ConPTY creation through first echo",startup);
    summary("input through echo",echo);
}
static void idle(const fs::path& exe){
    ConsoleTest t;
    t.start(exe,L"",true);
    t.expect("输入 /auth");
    Sleep(1000);
    auto cpu=[&]{
        FILETIME created,exit,kernel,user;
        check(GetProcessTimes(t.app,&created,&exit,&kernel,&user),"process times");
        auto ticks=[](FILETIME time){return (ULONGLONG(time.dwHighDateTime)<<32)|time.dwLowDateTime;};
        return ticks(kernel)+ticks(user);
    };
    auto memory=[&]{
        PROCESS_MEMORY_COUNTERS_EX counters{};
        check(GetProcessMemoryInfo(t.app,reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),sizeof(counters)),"memory");
        return counters.PrivateUsage/1024;
    };
    auto before=cpu(),peak=memory();
    auto first=peak;
    unsigned samples=0;
    auto id=GetProcessId(t.app);
    auto start=steady_clock::now();
    for(int i=1;i<=60;i++){
        std::this_thread::sleep_until(start+seconds(i));
        check(WaitForSingleObject(t.app,0)==WAIT_TIMEOUT,"unexpected exit");
        peak=std::max(peak,memory());
        auto snap=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
        check(snap!=INVALID_HANDLE_VALUE,"snapshot");
        PROCESSENTRY32W process{sizeof(PROCESSENTRY32W)};
        for(BOOL ok=Process32FirstW(snap,&process);ok;ok=Process32NextW(snap,&process)){
            if(process.th32ParentProcessID==id){++samples;break;}
        }
        CloseHandle(snap);
    }
    std::cout<<"idle 60s, CPU "<<(cpu()-before)/10000.<<" ms, private KiB start/peak/end "
             <<first<<"/"<<peak<<"/"<<memory()<<", samples with children "<<samples<<"/60\n";
    t.quit();
}
static void workload(const fs::path& exe){
    using json=nlohmann::json;
    auto app=exe.parent_path(),data=app/"data";
    std::cout<<"Default UI, session history enabled\n";
    benchmark(exe,true);
    // Simulate cold P2 rows and immutable snapshots. These contain no scripts,
    // no Git objects, and are never activated. Measure index and traversal cost.
    auto file=data/"skills/index.json";
    json index;
    {std::ifstream input(file);input>>index;}
    for(int i=0;i<1000;++i){
        string id="spare-"+std::to_string(i),rev(40,'a');
        index["entries"][id]={{"scope","global"},{"priority","P2"},{"revision",rev},{"history",{rev}},
            {"isUI",false},{"disabled",false},{"reason","offline fixture"},{"description","inactive skill"}};
    }
    {std::ofstream out(file);out<<index.dump();check(bool(out),"write fixture index");}
    std::cout<<"With 1000 P2 index rows only\n";
    benchmark(exe,true);
    for(int i=0;i<1000;++i){
        string id="spare-"+std::to_string(i),rev(40,'a');
        auto dir=data/"versions"/id/rev;
        fs::create_directories(dir);
        std::ofstream(dir/"SKILL.md")<<"# "<<id<<"\nOffline test instructions\n";
    }
    std::cout<<"With 1000 P2 entries and snapshots\n";
    benchmark(exe,true);
    for(int i=0;i<16;++i){
        std::ofstream out(data/"sessions"/("sample-"+std::to_string(i)+".jsonl"),std::ios::binary);
        for(int n=0;n<128;++n){
            json e={{"time",i*128+n},{"project",app.u8string()},{"cwd",app.u8string()},{"child",false},
                {"messages",json::array({json{{"role",n%2?"assistant":"user"},
                {"content",n%2?string(3900,'a'):"sample prompt "+std::to_string(i*128+n)}}})}};
            out<<e.dump()<<"\n";
        }
        check(bool(out),"write fixture history");
    }
    std::cout<<"With 1000 P2 entries and 16 histories\n";
    benchmark(exe,true);
}
int wmain(int argc,wchar_t** argv)try{
    if(argc!=3)return 2;
    _wputenv_s(L"DEEPSEEK_API_KEY",L"");
    auto app=fs::current_path()/("console-"+std::to_string(GetTickCount64()));
    auto exe=app/"nil.exe";
    prepare(argv[1],app);
    if(std::wstring(argv[2])==L"--bench"){benchmark(exe);return 0;}
    if(std::wstring(argv[2])==L"--workload"){workload(exe);return 0;}
    if(std::wstring(argv[2])==L"--idle"){idle(exe);return 0;}
    fs::copy(argv[2],app/"ui-pulse",fs::copy_options::recursive);
    {
        ConsoleTest t;
        t.start(fs::path(argv[1]).parent_path()/"nil_tui.exe",L"--stream-fixture");
        t.expect("STREAM-READY");
        auto begin=steady_clock::now();
        t.send("go\r");t.expect("首");
        auto first=steady_clock::now();
        t.expect("STREAM-END");
        auto end=steady_clock::now();
        std::cout<<"ConPTY synthetic burst, submit to first glyph "<<duration<double,std::milli>(first-begin).count()
                 <<" ms, through usage "<<duration<double,std::milli>(end-begin).count()<<" ms\n";
        {
            std::lock_guard lock(t.mu);
            auto sample=t.data.substr(t.offset);
            check(sample.find("末尾")!=string::npos&&sample.find("末尾")<sample.find("STREAM-END"),"stream order");
        }
        t.quit();
    }
    {
        ConsoleTest t;
        t.start(exe,L"");t.expect("输入 /auth");
        t.send("/jobs run --background --timeout 10 -- sleep 1; echo JOB-DONE\r");
        t.expect("jobId");t.send("draft-job");t.expect("draft-job");
        t.expect("后台任务结果");t.expect("stdout 节选");
        t.send("-intact");t.expect("draft-job-intact");t.send("\x15");Sleep(60);
        t.quit();
    }
    {
        auto sessions=app/"data/sessions";
        fs::create_directories(sessions);
        using json=nlohmann::json;
        std::ofstream(sessions/"sample.jsonl")<<json{{"time",1},{"project",app.u8string()},{"child",false},
            {"messages",json::array({json{{"role","user"},{"content","PROMPT-FROM-HISTORY"}}})}}.dump()<<"\n";
        ConsoleTest t;
        t.start(exe,L"",true);
        t.expect("输入 /auth");t.send("Unsaved");t.expect("Unsaved");
        t.send("\x12");t.expect("PROMPT-FROM-HISTORY");
        t.send("\x1b");t.expect("Unsaved");
        t.send("\x15");Sleep(80);t.quit();
    }
    {
        ConsoleTest t;
        t.start(exe,L"");
        t.expect("输入 /auth");
        t.send("/child-model\r");t.expect("子任务模型");
        t.send("\x1b[B");t.expect("deepseek-flash");
        t.send("\r");Sleep(100);
        t.send("/child-thinking\r");t.expect("子任务推理");
        t.send("\x1b[B");Sleep(80);t.send("\r");Sleep(100);
        t.send("/models\r");t.expect("模型 deepseek-flash · 推理 off");
        t.send("/ui\r");t.expect("1/2 nil-default");
        t.send("\x1b[B");t.expect("2/2 nil-focus");
        t.send("\r");t.expect("当前界面 nil-focus");
        t.send("!sleep 3\r");t.expect("执行 bash");
        t.send("DRAFT-TEST");t.expect("DRAFT-TEST");
        t.send("\x1b[17~");t.expect("临时使用",1600);
        t.send("\x1b[A");t.expect("1/2 nil-default",1000);
        t.expect("DRAFT-TEST",1000);
        t.send("\r");t.expect("本次临时切换",1000);
        // Confirming a preview only changes the controls, not the editor row.
        t.send("\x15");t.expect("继续输入",1200);Sleep(3200);
        t.quit();
    }
    {
        ConsoleTest t;
        t.start(exe,L"");
        t.expect("Focus");
        t.send("/skills import ui-pulse\r");t.expect("candidateId");
        t.send("/skills apply ui-pulse\r");t.expect("\"passed\"");
        Sleep(120);
        t.send("/ui run ui-pulse\r");t.expect("Pulse  /  IDLE");
        t.send("/auth temp\r");t.expect("DeepSeek API Key");
        t.send("sk-FAKE-ONLY");t.expect("•");
        t.send("\x1b");t.expect("Pulse  /  IDLE");
        {std::lock_guard guard(t.mu);check(t.data.find("FAKE-ONLY")==string::npos,"secret echoed");}
        t.send("\x1b[24~");t.expect("应急视图");
        t.send("/ui nil-default\r");t.expect("当前界面 nil-default");
        t.quit();
    }
    {
        ConsoleTest t;
        t.start(exe,L"--safe");
        t.expect("不保存会话");
        t.send("/ui reset\r");t.expect("nil-rescue");
        t.quit();
    }
    std::cout<<"ConPTY hot swap, input, restart, native, secret, emergency passed\n";
    return 0;
}catch(const std::exception& e){
    std::cerr<<e.what()<<"\n";return 1;
}
