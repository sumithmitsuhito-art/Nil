#include "nil.hpp"
#include <windows.h>
#include <iostream>
namespace nil {
bool busyPath(Context&, const fs::path&){return false;}
json webPost(Context&,const string&,const json&){return {{"title","hello"},{"content","abc"}};}
}
using namespace nil;
static void check(bool ok,const string& why){
    if(!ok)throw std::runtime_error(why);
}
int wmain(int argc,wchar_t**argv) try {
    if(argc==3&&std::wstring(argv[1])==L"--nil-watch")return watchJob(fs::path(argv[2]).u8string());
    _wputenv_s(L"DEEPSEEK_API_KEY",L"");
    initData();
    Context c;
    c.emit=[](string){};
    c.session="test";
    c.cwd=fs::current_path()/(L"运行 测试 "+std::to_wstring(GetTickCount64()));
    check(fs::create_directory(c.cwd)&&fs::create_directory(c.cwd/".git"),"fixture");
    initRuntime(c);
    auto run=[&](json a){return runtimeCall(c,"bash",a);};
    auto j=run({{"action","run"},{"command","pwd -W; cygpath -aw \"$HOME\"; git --version; cat"}});
    auto out=j.at("stdout").get<string>();
    auto home=fs::canonical(argv[0]).parent_path()/"data"/"shell";
    check(j.at("exitCode")==0&&out.find(c.cwd.generic_u8string())==0&&out.find(home.u8string())!=string::npos&&
          out.find("git version")!=string::npos,"cwd, HOME, bundled Git or stdin: "+j.dump());

    // Expiring the wait budget must keep the same command and its eventual exit code.
    j=run({{"action","run"},{"command","echo once; sleep 0.4; exit 7"},{"waitMs",20},{"timeoutMs",5000}});
    auto id=j.at("jobId");
    check(j.at("state")=="running"&&j.at("background")==true,"wait should detach");
    bool denied=false;
    try{run({{"action","keep"},{"jobId",id}});}catch(const std::exception&){denied=true;}
    check(denied,"model kept a job");
    j=run({{"action","wait"},{"jobId",id},{"waitMs",5000}});
    check(j.at("jobId")==id&&j.at("state")=="failed"&&j.at("exitCode")==7&&j.at("stdout")=="once\n"&&
          j.at("keep")==false,"unexpected final result: "+j.dump());
    for(string term:{"alpha","beta"}){
        fs::create_directory(c.cwd/term);
        runtimeCommand(c,"/terminal new "+term);
        j=run({{"action","run"},{"terminal",term},{"command","export NIL_TEST="+term+"; cd "+term}});
        check(j.at("exitCode")==0&&fs::equivalent(fs::u8path(j.at("terminalCwd").get<string>()),c.cwd/term),j.dump());
    }
    for(string term:{"alpha","beta"}){
        j=run({{"action","run"},{"terminal",term},{"command","echo \"$NIL_TEST\"; pwd -W"}});
        check(j.at("stdout")==term+"\n"+(c.cwd/term).generic_u8string()+"\n","terminal leak: "+j.dump());
    }
    j=run({{"action","run"},{"command","echo \"$NIL_TEST\"; pwd -W"}});
    check(j.at("stdout")=="\n"+c.cwd.generic_u8string()+"\n","ordinary shell leak: "+j.dump());
    for(string term:{"alpha","beta"})runtimeCommand(c,"/terminal close "+term);

    auto v=runtimeCall(c,"write",{{"path","file.txt"},{"content","hello\r\n"}}).at("version");
    json edit={{"path","file.txt"},{"expectedVersion",v},{"changes",json::array({{{"oldText","hello"},{"newText","world"}}})}};
    runtimeCall(c,"edit",edit);
    check(runtimeCall(c,"read",{{"path","file.txt"}}).at("content")=="world\r\n","edit");
    bool conflict=false;
    try{runtimeCall(c,"edit",edit);}catch(const std::exception&){conflict=true;}
    check(conflict,"stale write");
    check(runtimeCall(c,"webfetch",{{"url","https://example.invalid"},{"limit",1}}).at("nextOffset")==1,"offline page");
    std::cout<<"runtime ok\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
