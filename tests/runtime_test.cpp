#include "nil.hpp"
#include <windows.h>
#include <iostream>
#include <fstream>
#include <cassert>
namespace nil {
bool busyPath(Context&, const fs::path&){return false;}
json webPost(Context&,const string&,const json&){return {{"title","hello"},{"content","abc"}};}
}
using namespace nil;
int wmain(int argc,wchar_t**argv){
    if(argc==3&&std::wstring(argv[1])==L"--nil-watch")return watchJob(fs::path(argv[2]).u8string());
    initData();
    Context c;string msg;
    c.emit=[&](string s){msg=s;};
    c.session="test";
    c.cwd=fs::absolute(fs::path(argv[1]));
    fs::create_directories(c.cwd);
    initRuntime(c);
    if(argc>2){
        runtimeCommand(c,"/jobs run --background --timeout 20 -- sleep 10");
        auto id=json::parse(msg)["jobId"].get<string>();
        runtimeCommand(c,"/jobs keep "+id);
        std::ofstream(c.cwd/"owner-id")<<id;return 0;
    }
    auto p=process(c.cwd,{"git","--version"});
    assert(p.code==0&&p.out.find("git version")==0);
    auto run=[&](json a){auto j=runtimeCall(c,"bash",a);std::cerr<<j.dump()<<std::endl;return j;};
    auto j=run({{"action","run"},{"command","pwd -W; echo \"$HOME\"; git --version; cat"}});
    assert(j["exitCode"]==0&&j["stdout"].get<string>().find("git version")!=string::npos);
    j=run({{"action","run"},{"command","sleep 4"},{"timeoutMs",180}});
    assert(j["state"]=="timed_out");
    runtimeCommand(c,"/terminal new t");
    run({{"action","run"},{"terminal","t"},{"command","export A=works; cd .."},{"timeoutMs",2000}});
    j=run({{"action","run"},{"terminal","t"},{"command","echo $A"},{"timeoutMs",2000}});
    assert(j["stdout"]=="works\n");
    runtimeCommand(c,"/terminal close t");
    STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
    std::wstring command=L"test \""+c.cwd.wstring()+L"\" keep";
    assert(CreateProcessW(argv[0],command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi));
    WaitForSingleObject(pi.hProcess,5000);CloseHandle(pi.hProcess);CloseHandle(pi.hThread);
    string id;std::ifstream(c.cwd/"owner-id")>>id;
    Sleep(200);
    runtimeCommand(c,"/jobs attach "+id);
    runtimeCommand(c,"/jobs stop "+id);
    assert(json::parse(msg)["state"]=="cancelled");
    auto f=std::to_string(GetTickCount64())+".txt";
    auto v=runtimeCall(c,"write",{{"path",f},{"content","hello\r\n"}})["version"];
    json edit={{"path",f},{"expectedVersion",v},{"changes",json::array({{{"oldText","hello"},{"newText","world"}}})}};
    runtimeCall(c,"edit",edit);
    assert(runtimeCall(c,"read",{{"path",f}})["content"]=="world\r\n");
    bool conflict=false;
    try{runtimeCall(c,"edit",edit);}catch(...){conflict=true;}
    assert(conflict);
    assert(runtimeCall(c,"webfetch",{{"url","https://example.invalid"},{"limit",1}})["nextOffset"]==1);
    std::cout<<"runtime ok\n";
}

