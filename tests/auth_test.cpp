#include "auth.hpp"
#include <fstream>
#include <iostream>
#include <process.h>
using namespace nil::auth;
namespace fs=std::filesystem;
static const string first="sk-test-FAKE-one",second="sk-test-FAKE-two";
static string contents(const path& p){
    std::ifstream in(p,std::ios::binary);
    return string(std::istreambuf_iterator<char>(in),{});
}
int wmain(int argc,wchar_t** argv){
    try{
        if(argc==3){
            Access app{argv[1]};
            string key;
            check(app.start(key).empty()&&key==(argv[2][0]=='1'?first:second));
            return 0;
        }
        auto root=fs::current_path()/("credentials-test-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
        check(fs::create_directory(root));
        fs::create_directories(root/"data/credentials");
        auto file=root/"data/credentials/deepseek.dpapi";
        auto reopen=[&](const wchar_t* id){
            check(_wspawnl(_P_WAIT,argv[0],argv[0],root.c_str(),id,nullptr)==0);
        };
        Access app{root};
        string key;
        check(app.start(key).empty()&&key.empty());
        check(app.set(key,first,true).find("已为")!=string::npos);
        auto blob=contents(file);
        check(!blob.empty()&&blob.find(first)==string::npos);
        check(app.status().find(first)==string::npos);
        reopen(L"1");
        string env="sk-test-environment";
        Access other{root};
        check(other.start(env).empty()&&env=="sk-test-environment"&&other.source=="环境变量");
        check(other.set(env,second,false).find("临时")!=string::npos&&env==second&&contents(file)==blob);
        reopen(L"1");
        app.set(key,second,true);
        check(contents(file)!=blob&&contents(file).find(second)==string::npos);
        reopen(L"2");
        // Simulate a second reader preventing replacement.
        blob=contents(file);
        {
            Handle reader(CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
            check(reader.h!=INVALID_HANDLE_VALUE);
            check(app.set(key,first,true).find("保存失败")!=string::npos&&key==first);
        }
        check(contents(file)==blob);
        std::ofstream(file,std::ios::binary|std::ios::trunc)<<"corrupt";
        key.clear();
        check(!app.start(key).empty()&&key.empty());
        check(app.set(key,first,true).find("保存失败")!=string::npos&&contents(file)=="corrupt");
        app.clear(key);
        check(key.empty()&&!fs::exists(file));
        app.set(key,first,false);
        check(key==first&&!fs::exists(file));
        app.set(key,first,true);
        check(fs::exists(file));
        app.clear(key);
        check(key.empty()&&fs::is_empty(file.parent_path()));
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
