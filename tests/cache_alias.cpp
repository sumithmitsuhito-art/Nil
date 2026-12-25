#include "nil.hpp"
#include <windows.h>
#include <winioctl.h>
#include <iostream>

namespace nil {
json webPost(Context&,const string&,const json&){throw std::runtime_error("offline");}
string runAgent(Context&,const string&){throw std::runtime_error("offline");}
}
using namespace nil;
using Path=fs::path;

static void junction(const Path& link,const Path& target){
    std::wstring name=L"\\??\\"+target.wstring();
    struct {
        DWORD tag=IO_REPARSE_TAG_MOUNT_POINT;
        WORD size,reserved=0,offset=0,length,printOffset,printLength=0;
        wchar_t names[4096]{};
    } point;
    if(name.size()+2>std::size(point.names)||!fs::create_directory(link))
        throw std::runtime_error("invalid fixture "+link.u8string());
    point.length=WORD(name.size()*sizeof(wchar_t));
    point.printOffset=point.length+2;
    point.size=8+point.printOffset+2;
    memcpy(point.names,name.data(),point.length);
    HANDLE h=CreateFileW(link.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
                         FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    DWORD bytes=0;
    bool ok=DeviceIoControl(h,FSCTL_SET_REPARSE_POINT,&point,8+point.size,nullptr,0,&bytes,nullptr);
    if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);
    if(!ok||!SetFileAttributesW(link.c_str(),FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM))
        throw std::runtime_error("junction failed "+link.u8string());
}

int wmain(int argc,wchar_t** argv) try {
    if(argc!=2)return 2;
    _wputenv_s(L"DEEPSEEK_API_KEY",L"");
    Path exe=argv[1],base=fs::current_path()/("cache-test-"+std::to_string(GetTickCount64()));
    if(!fs::create_directory(base))throw std::runtime_error("test directory exists");
    auto app=base/"app",outside=base/"outside";
    auto cache=app/LR"(data\shell\AppData\Local\Microsoft\Windows\INetCache)";
    auto ie=cache/"IE",alias=cache/"Content.IE5",other=app/"data/credentials/Content.IE5";
    fs::create_directories(ie);
    fs::create_directory(outside);
    fs::copy_file(exe,app/"nil.exe");
    for(Path bin:{"runtime/git/mingw64/bin","runtime/git/usr/bin"}){
        fs::create_directories(app/bin);
        for(auto& file:fs::directory_iterator(exe.parent_path()/bin)){
            auto name=file.path().filename();
            if(name=="bash.exe"||name=="git.exe"||name.extension()==".dll")
                fs::copy_file(file.path(),app/bin/name);
        }
    }
    auto startup=[&](bool allowed){
        auto cmd=(app/"nil.exe").u8string();
        for(auto& args:std::vector<std::vector<string>>{{cmd},{cmd,"--plain","--no-session"},{cmd,"doctor"},{cmd,"--storage"}}){
            auto r=process(base,args,"/quit\n",5000);
            if(r.code!=int(!allowed)||(!allowed&&r.err.find("数据目录禁止链接")==string::npos))
                throw std::runtime_error(args.back()+" exit "+std::to_string(r.code)+" "+r.out+r.err);
        }
    };
    junction(alias,ie);
    fs::create_directories(app/"data/sessions");
    {
        auto file=app/"data/sessions/private-example.txt";
        HANDLE f=CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        DWORD written=0;
        if(f==INVALID_HANDLE_VALUE||!WriteFile(f,"private-body",12,&written,nullptr))throw std::runtime_error("fixture");
        // NTFS publishes the final directory-entry size on last writer close.
        CloseHandle(f);
        f=CreateFileW(file.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(f==INVALID_HANDLE_VALUE)throw std::runtime_error("exclusive fixture");
        auto result=process(base,{(app/"nil.exe").u8string(),"--storage"},"",5000);
        CloseHandle(f);
        if(result.code||result.out.find("12 B")==string::npos||result.out.find("private-")!=string::npos||
           fs::exists(app/"data/config"))throw std::runtime_error("storage should read metadata only");
    }
    startup(true);
    fs::remove(ie);
    startup(false); // dangling
    junction(ie,outside);
    startup(false); // indirect escape
    fs::remove(ie);
    fs::remove(alias);
    for(auto& target:{outside,cache}){ // direct escape and parent loop
        junction(alias,target);
        startup(false);
        fs::remove(alias);
    }
    fs::create_directory(ie);
    auto bulk=app/"data"/"versions";
    for(int i=0;i<160;++i)fs::create_directories(bulk/std::to_string(i)/"deep");
    for(int i=0;i<500;++i)fs::create_directory(bulk/"157"/"deep"/std::to_string(i));
    startup(true);
    auto nested=bulk/"157"/"deep"/"498"/"unexpected";
    junction(nested,outside);
    startup(false); // A link buried in a multi-batch parallel scan is still forbidden.
    fs::remove(nested);
    junction(other,ie);
    startup(false);
    fs::remove(other);
    fs::rename(cache,outside/"moved");
    junction(cache,outside/"moved");
    startup(false);
    fs::remove(cache);
    fs::remove_all(base);
    return 0;
}catch(const std::exception& e){
    std::cerr<<e.what()<<"\n";
    return 1;
}
