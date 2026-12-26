#include "nil.hpp"
#include "view_peer.hpp"
#include <condition_variable>
#include <windows.h>
#include <winioctl.h>
#include <bcrypt.h>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>
#include <sstream>
#include <algorithm>
#include <future>
#pragma comment(lib, "bcrypt")
namespace nil {
bool busyPath(Context&,const fs::path&);
namespace {
using Path=fs::path;
using std::wstring;
using std::vector;
void require(bool ok,string reason) { if(!ok) throw std::runtime_error(reason); }
struct Handle {
    HANDLE h=nullptr;
    Handle(HANDLE p=nullptr):h(p){}
    Handle(const Handle&)=delete;
    operator HANDLE() const {return h;}
    void reset(HANDLE p=nullptr){if(h && h!=INVALID_HANDLE_VALUE) CloseHandle(h);h=p;}
    ~Handle(){reset();}
};
Path imagePath(HANDLE proc=GetCurrentProcess()){
    wchar_t buf[32768]; DWORD n=32768;
    require(QueryFullProcessImageNameW(proc,0,buf,&n),"无法定位进程");
    return fs::canonical(buf);
}
const Path& home(){ static const Path p=imagePath().parent_path();return p; }
bool same(const Path&a,const Path&b){
    return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_EQUAL;
}
bool inside(Path p,const Path&root){
    for(;;){
        if(same(p,root))return true;
        if(p==p.parent_path())return false;
        p=p.parent_path();
    }
}
Path checked(Path p){
    require(inside(fs::weakly_canonical(p),home()),"数据目录越界 "+p.u8string());
    return p;
}
Path data(Path rel){return checked(home()/"data"/rel);}
string token(){
    unsigned char b[12];require(BCryptGenRandom(nullptr,b,sizeof b,BCRYPT_USE_SYSTEM_PREFERRED_RNG)==0,"random");
    string id="J";for(auto c:b){id+="0123456789abcdef"[c>>4];id+="0123456789abcdef"[c&15];}return id;
}
string load(Path p,size_t cap=16777216){
    require(fs::is_regular_file(p),"文件缺失或不是普通文件 "+p.u8string());
    auto n=fs::file_size(p);
    require(n<=cap,"文件超出预算 "+p.u8string());
    std::ifstream f(p,std::ios::binary);
    string s(size_t(n),'\0');
    require(bool(f.read(s.data(),s.size())),"文件不可读 "+p.u8string());return s;
}
void publish(Path p,const string&s,bool replace=true,const std::function<void()>& verify={}){
    auto tmp=data(Path("tmp")/token());
    Handle file(CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
    DWORD n;
    require(WriteFile(file,s.data(),DWORD(s.size()),&n,nullptr)&&n==s.size()&&FlushFileBuffers(file),"写入失败 "+tmp.u8string());
    file.reset();
    if(verify) verify();
    for(int i=0;i<8;i++){
        if(MoveFileExW(tmp.c_str(),p.c_str(),replace?MOVEFILE_REPLACE_EXISTING:0))return;
        if(GetLastError()!=ERROR_SHARING_VIOLATION)break;
        Sleep(10);
    }
    // Cross-volume moves require staging alongside the explicit target for atomicity.
    if(GetLastError()==ERROR_NOT_SAME_DEVICE && !inside(p,home())){
        auto stagePath=p.parent_path()/token();
        require(CopyFileW(tmp.c_str(),stagePath.c_str(),TRUE),"无法暂存 "+p.u8string());
        try{
            if(verify)verify();
            require(MoveFileExW(stagePath.c_str(),p.c_str(),replace?MOVEFILE_REPLACE_EXISTING:0),"无法替换 "+p.u8string());
        }catch(...){DeleteFileW(stagePath.c_str());throw;}
        DeleteFileW(tmp.c_str());return;
    }
    throw std::runtime_error("原子写入失败 "+p.u8string()+" Win32 "+std::to_string(GetLastError()));
}
wstring quote(const wstring& arg){
    wstring s=L"\"";size_t n=0;
    for(auto c:arg){
        if(c=='\\'){++n;continue;}
        s.append(c=='"'?2*n+1:n,'\\');n=0;s+=c;
    }
    return s+wstring(2*n,'\\')+L'"';
}
wstring environment(){
    Path g=checked(home()/"runtime/git"),h=data("shell"),t=data("tmp"),c=data("cache");
    std::map<wstring,wstring> vars;
    for(auto key:{L"SystemRoot",L"WINDIR",L"COMSPEC",L"PATHEXT",L"NUMBER_OF_PROCESSORS",L"PROCESSOR_ARCHITECTURE",L"USERNAME",L"ProgramFiles",L"ProgramFiles(x86)",L"VSINSTALLDIR",L"INCLUDE",L"LIB",L"LIBPATH",L"VCINSTALLDIR"})
        if(auto v=_wgetenv(key))vars[key]=v;
    auto& path=vars[L"PATH"];
    for(auto p:{g/"mingw64/bin",g/"usr/bin",g/"cmd"})path+=p.wstring()+L";";
    std::wistringstream paths(_wgetenv(L"PATH")?_wgetenv(L"PATH"):L"");
    for(wstring e;std::getline(paths,e,L';');){
        std::error_code ec;
        if(Path(e).is_absolute()&&!fs::exists(Path(e)/"git.exe",ec)&&!fs::exists(Path(e)/"bash.exe",ec))path+=e+L";";
    }
    path.pop_back();
    vars[L"MSYSTEM"]=L"MINGW64";vars[L"LANG"]=L"C.UTF-8";
    vars[L"HOME"]=vars[L"USERPROFILE"]=h;
    vars[L"XDG_CONFIG_HOME"]=vars[L"APPDATA"]=h/"config";
    vars[L"XDG_DATA_HOME"]=h/"share";vars[L"XDG_STATE_HOME"]=h/"state";
    vars[L"LOCALAPPDATA"]=vars[L"XDG_CACHE_HOME"]=c;
    vars[L"HISTFILE"]=h/".bash_history";
    vars[L"GIT_CONFIG_GLOBAL"]=h/".gitconfig";
    vars[L"GIT_CONFIG_NOSYSTEM"]=L"1";vars[L"GIT_TERMINAL_PROMPT"]=L"0";
    vars[L"TMP"]=vars[L"TEMP"]=vars[L"TMPDIR"]=t;
    vars[L"NPM_CONFIG_CACHE"]=c/"npm";vars[L"UV_CACHE_DIR"]=c/"uv";
    vars[L"PIP_CACHE_DIR"]=c/"pip";vars[L"CARGO_HOME"]=c/"cargo";
    vars[L"DOTNET_CLI_HOME"]=c/"dotnet";vars[L"PYTHONPYCACHEPREFIX"]=c/"pycache";
    wstring block;
    for(auto& kv:vars){block+=kv.first+L"="+kv.second;block+=L'\0';}return block;
}
struct Child {
    Handle proc,job,in,out,err;
    Child(Path cwd,vector<string> args,bool detached=false){
        Path git=home()/"runtime/git",exe;
        if(args.at(0)=="git")exe=checked(git/"mingw64/bin/git.exe");
        else if(args[0]=="bash"){
            exe=checked(git/"usr/bin/bash.exe");
            args.insert(args.begin()+1,{"--noprofile","--norc"});
        }else exe=fs::u8path(args[0]);
        require(exe.is_absolute()&&fs::is_regular_file(exe),"缺少运行程序 "+exe.u8string());
        auto cmd=quote(exe.wstring());
        for(size_t i=1;i<args.size();++i){
            require(args[i].find('\0')==string::npos,"命令含 NUL");cmd+=L" "+quote(fs::u8path(args[i]).wstring());
        }
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};Handle r,w,e;
        auto pipe=[&](Handle& a,Handle& b,Handle& parent){
            require(CreatePipe(&a.h,&b.h,&sa,65536)&&SetHandleInformation(parent,HANDLE_FLAG_INHERIT,0),"创建管道失败");
        };
        pipe(r,in,in);pipe(out,w,out);pipe(err,e,err);
        STARTUPINFOEXW si{};si.StartupInfo.cb=sizeof(si);si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput=r;si.StartupInfo.hStdOutput=w;si.StartupInfo.hStdError=e;
        SIZE_T size=0;InitializeProcThreadAttributeList(nullptr,1,0,&size);
        vector<char> buf(size);si.lpAttributeList=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buf.data());
        require(InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&size),"初始化管道失败");
        HANDLE only[]={r,w,e};
        auto env=environment();PROCESS_INFORMATION pi{};
        bool ok=UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,only,sizeof only,nullptr,nullptr)
          &&CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,TRUE,CREATE_SUSPENDED|CREATE_UNICODE_ENVIRONMENT|
              EXTENDED_STARTUPINFO_PRESENT|CREATE_NO_WINDOW,env.data(),cwd.c_str(),&si.StartupInfo,&pi);
        auto error=GetLastError();DeleteProcThreadAttributeList(si.lpAttributeList);
        require(ok,"启动失败 "+exe.u8string()+" Win32 "+std::to_string(error));
        proc.reset(pi.hProcess);Handle thread(pi.hThread);
        if(!detached){
            job.reset(CreateJobObjectW(nullptr,nullptr));
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if(!SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limits,sizeof limits)||!AssignProcessToJobObject(job,proc)){
                TerminateProcess(proc,1);throw std::runtime_error("进程树绑定失败");
            }
        }
        if(ResumeThread(thread)==DWORD(-1)){TerminateProcess(proc,1);throw std::runtime_error("启动进程失败");}
    }
    bool finished(){return WaitForSingleObject(proc,0)==WAIT_OBJECT_0;}
    int code(){DWORD n=0;GetExitCodeProcess(proc,&n);return int(n);}
    void send(const string&s){
        DWORD n;require(WriteFile(in,s.data(),DWORD(s.size()),&n,nullptr)&&n==s.size(),"管道已关闭");
    }
    static void drain(HANDLE h,string& dest,size_t limit=4194304){
        char buf[16384];DWORD n;
        for(int i=0;i<256&&PeekNamedPipe(h,nullptr,0,nullptr,&n,nullptr)&&n;++i){
            if(!ReadFile(h,buf,std::min<DWORD>(n,sizeof buf),&n,nullptr)||!n)break;
            if(dest.size()<limit)dest.append(buf,std::min<size_t>(n,limit-dest.size()));
        }
    }
};
// One pipe pump per *active native* view. Blocking I/O stays off the console
// thread. A broken/timed-out peer loses its entire job, not just the process.
class PipeView final : public ViewPeer {
    Child child;
    std::mutex mu;
    std::condition_variable signal;
    string payload,response;
    bool done=false,dead=false,stop=false;
    std::thread pump;

    void exchange(){
        try{
            for(;;){
                std::unique_lock lock(mu);
                signal.wait(lock,[&]{return stop||!payload.empty();});
                if(stop)return;
                string msg;
                msg.swap(payload);
                lock.unlock();
                child.send(msg);
                string answer;
                char block[8192];
                for(;;){
                    DWORD read=0;
                    if(!ReadFile(child.out,block,sizeof block,&read,nullptr)||!read)
                        throw std::runtime_error("UI EOF");
                    answer.append(block,read);
                    if(answer.size()>1048576)throw std::runtime_error("UI frame too large");
                    if(answer.find('\n')!=string::npos)break;
                }
                lock.lock();
                response.swap(answer);
                done=true;
                signal.notify_one();
            }
        }catch(...){
            std::lock_guard lock(mu);
            dead=true;signal.notify_one();
        }
    }
public:
    explicit PipeView(const Path& path)
        :child(checked(path.parent_path()),{checked(path).u8string()}){
        child.err.reset();
        pump=std::thread([this]{exchange();});
    }
    ~PipeView(){
        {std::lock_guard lock(mu);stop=true;signal.notify_one();}
        child.job.reset();
        if(pump.joinable())pump.join();
    }
    bool alive() override{
        return !child.finished();
    }
    string request(string msg,unsigned timeoutMs) override{
        require(msg.size()<=1048576,"界面输入过大");
        msg+='\n';
        std::unique_lock lock(mu);
        require(!dead&&alive(),"界面程序已退出");
        done=false;payload=std::move(msg);
        signal.notify_one();
        if(!signal.wait_for(lock,std::chrono::milliseconds(timeoutMs),[&]{return done||dead;})){
            stop=true;
            throw std::runtime_error("界面响应超时");
        }
        require(!dead&&done,"界面管道中断或响应过大");
        return std::move(response);
    }
};

// WinINet creates a legacy alias under the private USERPROFILE. Inspect its
// substitute name before following anything, even a link that resolves back in.
bool cacheAlias(const Path& path,DWORD attrs){
    constexpr DWORD required=FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM;
    if((attrs&required)!=required||
       !same(path,home()/LR"(data\shell\AppData\Local\Microsoft\Windows\INetCache\Content.IE5)"))return false;
    Handle link(CreateFileW(path.c_str(),0,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                            FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    // REPARSE_DATA_BUFFER mount point layout (the SDK only exposes it in the WDK).
    struct MountPoint {
        DWORD tag;
        WORD size,reserved,offset,length,printOffset,printLength;
        wchar_t names[MAXIMUM_REPARSE_DATA_BUFFER_SIZE/sizeof(wchar_t)];
    } point{};
    DWORD bytes=0;
    if(!DeviceIoControl(link,FSCTL_GET_REPARSE_POINT,nullptr,0,&point,MAXIMUM_REPARSE_DATA_BUFFER_SIZE,&bytes,nullptr)||
       point.tag!=IO_REPARSE_TAG_MOUNT_POINT||point.offset%2||point.length%2||
       offsetof(MountPoint,names)+point.offset+point.length>bytes)return false;
    auto target=path.parent_path()/"IE";
    wstring dest(point.names+point.offset/2,point.length/2);
    if(!dest.empty()&&dest.back()==L'\\')dest.pop_back();
    if(dest.find(L'\0')!=wstring::npos||!same(dest,L"\\??\\"+target.wstring()))return false;
    auto a=GetFileAttributesW(target.c_str());
    if(!(a&FILE_ATTRIBUTE_DIRECTORY)||(a&FILE_ATTRIBUTE_REPARSE_POINT))return false;
    std::error_code ec;
    auto final=fs::canonical(path,ec);
    return !ec&&same(final,target);
}
}
std::unique_ptr<ViewPeer> launchView(const fs::path& executable){
    return std::make_unique<PipeView>(executable);
}
string modelCache(){
    auto file=data("cache/models.json");
    return fs::exists(file)?load(file,262144):string();
}
void storeModelCache(const string& body){
    require(body.size()<=262144,"模型清单过大");
    publish(data("cache/models.json"),body);
}
namespace {
// Query entries in batches. A directory is always opened without following
// its last component, and is checked again before enumerating its children.
struct StorageCount {uint64_t files=0,bytes=0;};
void scanDirectory(const Path& path,vector<Path>& pending,StorageCount* count=nullptr){
    Handle dir(CreateFileW(path.c_str(),FILE_LIST_DIRECTORY|FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    FILE_ATTRIBUTE_TAG_INFO tag{};
    if(dir.h==INVALID_HANDLE_VALUE||!GetFileInformationByHandleEx(dir,FileAttributeTagInfo,&tag,sizeof(tag)))
        throw std::runtime_error("无法检查数据目录 "+path.u8string());
    if(tag.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)
        throw std::runtime_error("数据目录禁止链接 "+path.u8string());
    alignas(FILE_FULL_DIR_INFO) unsigned char buffer[16384];
    while(GetFileInformationByHandleEx(dir,FileFullDirectoryInfo,buffer,sizeof(buffer))){
        for(auto* item=reinterpret_cast<FILE_FULL_DIR_INFO*>(buffer);;){
            std::wstring_view name(item->FileName,item->FileNameLength/sizeof(wchar_t));
            DWORD a=item->FileAttributes;
            if(name!=L"."&&name!=L".."){
                if(a&FILE_ATTRIBUTE_REPARSE_POINT){
                    auto link=path/name;
                    if(a==INVALID_FILE_ATTRIBUTES||!cacheAlias(link,a))
                        throw std::runtime_error("数据目录禁止链接 "+link.u8string());
                }else if(a&FILE_ATTRIBUTE_DIRECTORY)pending.push_back(path/name);
                else if(count){
                    ++count->files;
                    count->bytes+=uint64_t(item->EndOfFile.QuadPart);
                }
            }
            if(!item->NextEntryOffset)break;
            item=reinterpret_cast<FILE_FULL_DIR_INFO*>(reinterpret_cast<unsigned char*>(item)+item->NextEntryOffset);
        }
    }
    if(GetLastError()!=ERROR_NO_MORE_FILES)throw std::runtime_error("数据目录读取不完整 "+path.u8string());
}
void scanData(const Path& root){
    vector<Path> pending{root};
    while(!pending.empty()&&pending.size()<64){
        auto dir=std::move(pending.back());pending.pop_back();
        scanDirectory(dir,pending);
    }
    if(pending.empty())return;
    std::atomic_size_t index{0};
    auto worker=[&]{
        vector<Path> local;
        for(size_t n;(n=index.fetch_add(1))<pending.size();){
            scanDirectory(pending[n],local);
            while(!local.empty()){
                auto dir=std::move(local.back());local.pop_back();
                scanDirectory(dir,local);
            }
        }
    };
    vector<std::future<void>> pool;
    auto threads=std::clamp(std::thread::hardware_concurrency(),2u,pending.size()>512?8u:4u);
    for(unsigned i=1;i<threads;++i)pool.push_back(std::async(std::launch::async,worker));
    worker();
    for(auto& job:pool)job.get();
}
}
void initData(){
    auto root=home()/"data";
    // Check each parent before resolving or creating anything below it.
    auto ensureDirectory=[](const Path& path){
        if(CreateDirectoryW(path.c_str(),nullptr))return;
        auto a=GetFileAttributesW(path.c_str());
        require(a!=INVALID_FILE_ATTRIBUTES&&(a&FILE_ATTRIBUTE_DIRECTORY),"无法创建数据目录 "+path.u8string());
        require(!(a&FILE_ATTRIBUTE_REPARSE_POINT),"数据目录禁止链接 "+path.u8string());
    };
    ensureDirectory(root);
    for(auto dir:{"config","credentials","projects","sessions","skills","versions","jobs","shell","logs","cache","tmp"})
        ensureDirectory(root/dir);
    scanData(root);
    publish(data("tmp/write-check"),"ok");
}
ProcResult managedProcess(const Path& cwd,const vector<string>& args,string input,int timeoutMs,const std::atomic_bool* cancel){
    require(!cancel||!*cancel,"任务已取消");
    Child p(cwd,args);
    auto start=GetTickCount64();
    std::thread writer([&]{try{if(!input.empty())p.send(input);}catch(...){}p.in.reset();});
    ProcResult r{};
    for(;;){
        Child::drain(p.out,r.out);Child::drain(p.err,r.err);
        if(p.finished()){r.code=p.code();break;}
        if((cancel&&*cancel)||(timeoutMs>0&&GetTickCount64()-start>=ULONGLONG(timeoutMs))){r.code=-1;break;}
        Sleep(8);
    }
    p.job.reset();writer.join();Child::drain(p.out,r.out);Child::drain(p.err,r.err);return r;
}
ProcResult process(const Path& cwd,const vector<string>& args,string input,int timeoutMs){
    return managedProcess(cwd,args,std::move(input),timeoutMs,nullptr);
}

Path projectRoot(const Path&cwd){
    auto start=fs::canonical(cwd);
    require(fs::is_directory(start),"无效工作目录 "+cwd.u8string());
    for(auto p=start;;p=p.parent_path()){
        if(fs::exists(p/".git"))return p;
        if(p==p.parent_path())return start;
    }
}
namespace {
string version(const string&s){
    unsigned char digest[32];
    BCRYPT_ALG_HANDLE alg;
    require(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)==0,"SHA256");
    auto result=BCryptHash(alg,nullptr,0,(PUCHAR)s.data(),ULONG(s.size()),digest,sizeof digest);
    BCryptCloseAlgorithmProvider(alg,0);require(result==0,"SHA256");
    string v;for(auto c:digest){v+="0123456789abcdef"[c>>4];v+="0123456789abcdef"[c&15];}return v;
}
string asText(string s,const Path& p){
    require(s.find('\0')==string::npos,"二进制或包含 NUL "+p.u8string());
    require(s.empty()||MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0),"不是 UTF-8 "+p.u8string());
    if(s.compare(0,3,"\xef\xbb\xbf")==0)s.erase(0,3);
    return s;
}
bool enabled(const Context& c){return !c.safe&&c.state.value("trusted",true);}
Path project(Context& c){return fs::u8path(c.state.at("project").get<string>());}
string rules(Context& c,Path dir,bool initial=false){
    auto root=project(c);
    vector<Path> dirs{home()/"data"};
    auto addChain=[&](const Path& leaf){
        if(!inside(leaf,root))return;
        vector<Path> chain;
        for(auto p=leaf;;p=p.parent_path()){
            chain.push_back(p);
            if(same(p,root))break;
        }
        for(auto it=chain.rbegin();it!=chain.rend();++it)
            if(std::none_of(dirs.begin(),dirs.end(),[&](const Path& d){return same(d,*it);}))dirs.push_back(*it);
    };
    addChain(dir);
    if(initial&&c.state.contains("ruleScopes")){
        for(auto& [path,unused]:c.state.at("ruleScopes").items()){
            auto scope=fs::u8path(path);
            require(inside(scope,root)&&same(fs::weakly_canonical(scope),scope),"规则目录已改变 "+path);
            addChain(scope);
        }
    }
    auto present=[](const Path& path){
        auto attributes=GetFileAttributesW(path.c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES){
            auto reason=GetLastError();
            require(reason==ERROR_FILE_NOT_FOUND||reason==ERROR_PATH_NOT_FOUND,"无法检查规则 "+path.u8string());
            return false;
        }
        return true;
    };
    string all,changes;
    json hashes=json::object(),sources=json::array();
    auto& known=c.state["ruleHashes"];
    for(auto& folder:dirs){
        auto plural=folder/"AGENTS.md",single=folder/"AGENT.md";
        auto file=present(plural)?plural:single;
        auto key=folder.u8string();
        string content;
        if(present(file)){
            require(inside(fs::canonical(file),folder),"规则路径越界 "+file.u8string());
            auto text=asText(load(file,65536),file);
            if(!c.key.empty())for(size_t pos=0;(pos=text.find(c.key,pos))!=string::npos;pos+=3)
                text.replace(pos,c.key.size(),"***");
            bool conflict=file==plural&&present(single);
            if(conflict)content+="忽略同级 "+single.u8string()+"\n";
            content+="\n["+file.u8string()+" 仅适用于该目录树]\n"+text+"\n";
            sources.push_back({{"file",file.u8string()},{"bytes",text.size()},{"conflict",conflict}});
            all+=content;
        }
        string hash=content.empty()?string():version(content);
        hashes[key]=hash;
        if(!initial&&(known.contains(key)?known.at(key)!=hash:!hash.empty())){
            if(!same(folder,home()/"data")&&inside(folder,root))c.state["ruleScopes"][key]=true;
            changes+=(content.empty()?key+"（已移除）":file.u8string())+"\n";
        }
    }
    // A failed call cannot acknowledge changed rules on behalf of the model.
    // Only a new request boundary or an explicit local reload advances the baseline.
    if(!initial&&!changes.empty())throw std::runtime_error("目标规则已变化，已暂停本次操作。下一轮请重新核对规则后再执行。\n"+changes);
    if(initial){
        known=std::move(hashes);
        c.state["ruleSources"]=std::move(sources);
    }
    return all;
}
int number(const json& a,string key,int fallback,int lo=0,int hi=INT_MAX){
    if(!a.contains(key))return fallback;
    auto& v=a.at(key);require(v.is_number_integer()&&v>=lo&&v<=hi&&(!v.is_number_unsigned()||v.get<uint64_t>()<=uint64_t(hi)),key+" 整数范围 "+std::to_string(lo)+".."+std::to_string(hi));
    return v.get<int>();
}
string field(const json&a,string key){
    require(a.contains(key)&&a.at(key).is_string()&&!a.at(key).get_ref<const string&>().empty(),key+" 必须是非空字符串");
    string v=a.at(key);require(v.find('\0')==string::npos,key+" 含 NUL");return v;
}
void keys(const json&a,vector<string> valid){
    require(a.is_object(),"参数应为对象");
    for(auto& kv:a.items())require(std::find(valid.begin(),valid.end(),kv.key())!=valid.end(),"无效字段 "+kv.key());
}
bool under(const Path&p,const json& paths){
    for(auto& v:paths){
        auto root=fs::u8path(v.get<string>());
        if(inside(p,root)&&same(root,fs::weakly_canonical(root)))return true;
    }
    return false;
}
Path target(Context& c,string name,bool writing){
    auto raw=fs::u8path(name);
    require(!raw.has_root_name()||raw.is_absolute(),"禁止驱动器相对路径");
    for(auto& part:raw.relative_path()){
        auto s=part.u8string();
        require(s=="."||s==".."||s.empty()||(s.find(':')==string::npos&&s.back()!='.'&&s.back()!=' '),"非法路径段 "+s);
    }
    auto path=fs::weakly_canonical(c.cwd/raw);
    bool draft=under(path,c.state.value("drafts",json::array()));
    require(inside(path,c.child?c.cwd:project(c))||draft,"超出允许目录 "+path.u8string());
    if(inside(path,home()))require(draft||(c.child&&inside(c.cwd,data("drafts"))),"禁止访问本体");
    if(c.child&&c.state.contains("readPaths"))require(under(path,c.state.at("readPaths")),"超出子任务读取范围");
    if(writing){
        require(!c.child||under(path,c.state.value("writePaths",json::array())),"超出子任务写入范围");
        require(!busyPath(c,path),"其他任务正在修改 "+path.u8string());
        require(!*c.cancel,"任务已取消");
    }
    return path;
}
std::mutex writeLock;
json files(Context&c,string name,const json&a){
    bool read=name=="read",edit=name=="edit";
    if(read)keys(a,{"path","offset","limit","encoding"});
    else if(edit)keys(a,{"path","changes","expectedVersion"});
    else keys(a,{"path","content","mode","expectedVersion"});
    std::lock_guard guard(writeLock);
    auto raw=field(a,"path");auto p=target(c,raw,!read);
    rules(c,p.parent_path());
    bool exists=fs::exists(p);
    auto mode=edit?string("replace"):a.value("mode","create");
    require(mode=="create"||mode=="replace","mode 应为 create 或 replace");
    if(!read&&mode=="create")require(!exists&&!a.contains("expectedVersion"),"文件已存在或 create 不接受版本");
    else require(exists,"不存在 "+p.u8string());
    string old=exists?load(p):"",s=asText(old,p);
    auto v=version(old);bool bom=old!=s,crlf=s.find("\r\n")!=string::npos;
    auto& seen=c.state["readVersions"][p.u8string()];
    if(read){
        require(a.value("encoding","utf-8")=="utf-8","仅支持 utf-8");
        int offset=number(a,"offset",1,1),limit=number(a,"limit",200,1,2000);
        int line=1;size_t start=0;
        while(line<offset&&start<s.size()){
            auto pos=s.find('\n',start);start=pos==string::npos?s.size():pos+1;++line;
        }
        size_t end=start;
        while(end<s.size()&&line-offset<limit){
            auto pos=s.find('\n',end);auto next=pos==string::npos?s.size():pos+1;
            if(next-start>131072){require(end!=start,"单行超出 128 KiB");break;}
            end=next;++line;
        }
        seen=v;
        return {{"ok",true},{"path",p.u8string()},{"version",v},{"encoding","utf-8"},{"bom",bom},{"newline",crlf?"CRLF":"LF"},
                {"start",offset},{"end",line-1},{"content",s.substr(start,end-start)},{"nextOffset",end<s.size()?json(line):json(nullptr)}};
    }
    if(exists)require(field(a,"expectedVersion")==v&&seen==v,"版本冲突，请重读 "+p.u8string());
    string next;
    if(edit){
        struct Span {size_t len;string text;};
        std::map<size_t,Span,std::greater<size_t>> spans;
        auto& changes=a.at("changes");
        require(changes.is_array()&&!changes.empty(),"changes 不能为空");
        for(auto& change:changes){
            keys(change,{"oldText","newText"});
            auto text=field(change,"oldText"),replacement=change.at("newText").get<string>();
            auto pos=s.find(text);
            require(pos!=string::npos&&s.find(text,pos+1)==string::npos,"oldText 未唯一匹配");
            if(crlf)for(size_t i=0;i<replacement.size();++i)
                if(replacement[i]=='\n'&&(i==0||replacement[i-1]!='\r'))replacement.insert(i++,1,'\r');
            require(spans.emplace(pos,Span{text.size(),replacement}).second,"替换重叠");
        }
        size_t last=s.size();
        for(auto& kv:spans){
            require(kv.first+kv.second.len<=last,"替换重叠");last=kv.first;
            s.replace(last,kv.second.len,kv.second.text);
        }
        if(bom)next="\xef\xbb\xbf";next+=s;
    }else next=a.at("content").get<string>();
    require(next.size()<=16777216,"超出文件工具上限");asText(next,p);
    fs::create_directories(p.parent_path());
    publish(p,next,exists,[&]{
        require(same(target(c,raw,true),p),"路径已改变");rules(c,p.parent_path());
        require(!exists||load(p)==old,"提交前版本发生变化 "+p.u8string());
    });
    seen=version(next);
    if(c.child)c.state["changedFiles"][p.u8string()]=seen;
    string diff=p.u8string()+"\n- "+old.substr(0,2048)+"\n+ "+next.substr(0,2048);
    c.state["diff"].push_back(diff);
    return {{"ok",true},{"path",p.u8string()},{"bytes",next.size()},{"mode",mode},{"version",seen},{"diffRef",c.state["diff"].size()}};
}
json web(Context& c,string name,const json&a){
    if(name=="websearch"){
        keys(a,{"query","count"});
        auto r=webPost(c,"/v1/tools/search",{{"query",field(a,"query")},{"count",number(a,"count",5,1,10)},{"need_content",false}});
        json results=json::array(),seen=json::object();
        for(auto& v:r.at("results")){
            string url=field(v,"url");if(!seen.contains(url))results.push_back(v);seen[url]=true;
        }
        return {{"ok",true},{"results",results}};
    }
    keys(a,{"url","offset","limit"});
    auto url=field(a,"url");
    int off=number(a,"offset",0),limit=number(a,"limit",12000,1,64000);
    require(url.rfind("https://",0)==0||url.rfind("http://",0)==0,"需要公开网页 URL");
    auto& cache=c.state["fetch"];
    if(!cache.contains(url)){
        if(cache.size()>=4)cache.clear();
        auto r=webPost(c,"/v1/tools/fetch",{{"url",url}});
        require(r.at("content").is_string(),"抓取响应缺少 content");cache[url]=r;
    }
    auto& page=cache[url];auto& s=page["content"].get_ref<const string&>();
    auto boundary=[&](size_t i){while(i<s.size()&&(s[i]&192)==128)++i;return i;};
    size_t pos=boundary(off),end=boundary(std::min(s.size(),pos+limit));
    require(pos<=s.size(),"offset 超界");
    return {{"ok",true},{"url",url},{"title",page.value("title","")},{"content",s.substr(pos,end-pos)},{"nextOffset",end<s.size()?json(end):json(nullptr)}};
}
}
string agentVersion(const Path& file){
    require(same(file,fs::canonical(file))&&fs::is_regular_file(file),"被测文件失效");
    return version(load(file));
}
void initRuntime(Context&c){
    auto cwd=fs::canonical(c.cwd);
    if(!c.child||!c.state.contains("project")){
        auto root=projectRoot(cwd);
        if(c.state.contains("boundRoot"))
            require(same(cwd,c.cwd)&&same(root,fs::u8path(c.state.at("boundRoot").get<string>())),
                    "启动目录或项目根已变化，请重启 Nil 重新确认项目");
        c.state["project"]=root.u8string();
    }
    c.cwd=cwd;
    c.rules=enabled(c)?rules(c,c.cwd,true):"";
}


namespace {
struct Control {
    volatile LONG owner,keep,stop,timeout,bg;
    ULONGLONG created;
    volatile LONG64 ownerStart;
    char current[25]; // A named terminal reuses its channel across commands.
};
ULONGLONG birth(HANDLE p){
    FILETIME t,e,k,u;require(GetProcessTimes(p,&t,&e,&k,&u),"无法核验时间");
    return (ULONGLONG(t.dwHighDateTime)<<32)|t.dwLowDateTime;
}
struct Channel {
    Handle h;Control* ptr=nullptr;
    wstring name;
    Channel(string id,bool create=false){
        name=L"Local\\Nil"+fs::u8path(version(home().u8string()+id)).wstring();
        if(create){
            h.reset(CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Control),name.c_str()));
            require(h&&GetLastError()!=ERROR_ALREADY_EXISTS,"重复任务");
        }else h.reset(OpenFileMappingW(FILE_MAP_WRITE,FALSE,name.c_str()));
        if(h)ptr=(Control*)MapViewOfFile(h,FILE_MAP_WRITE,0,0,sizeof(Control));
        if(create)require(ptr,"任务通道失败");
    }
    ~Channel(){if(ptr)UnmapViewOfFile(ptr);}
};
Path record(string id,string ext=".json"){
    require(id.size()==25&&id[0]=='J'&&id.find_first_not_of("0123456789abcdef",1)==string::npos,"无效任务编号");
    return data(Path("jobs")/(id+ext));
}
string stringify(const json&j){return j.dump(-1,' ',false,json::error_handler_t::replace);}
json status(string id){
    auto j=json::parse(load(record(id)));
    require(j.at("jobId")==id,"任务记录不匹配");return j;
}
bool live(const json& j,Control* p){
    if(!p||j.at("jobId").get_ref<const string&>().compare(0,string::npos,p->current,sizeof p->current)!=0)return false;
    Handle h(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,j.at("watchPid").get<DWORD>()));
    if(!h||WaitForSingleObject(h,0)!=WAIT_TIMEOUT)return false;
    try{
        auto created=birth(h);
        return created==j.at("watchStart").get<ULONGLONG>()&&p->created==created&&same(imagePath(h),imagePath());
    }catch(const std::exception&){return false;}
}
bool owns(const Control& ctl){
    return ctl.owner==LONG(GetCurrentProcessId())&&ULONGLONG(ctl.ownerStart)==birth(GetCurrentProcess());
}
void attach(Channel& channel,const json& j){
    auto& ctl=*channel.ptr;
    require(ctl.keep,"仅可接管保留任务");
    // Serialize contenders. Publish the PID last so an interrupted claim leaves
    // the channel free or a complete (PID, creation time) pair for the watcher.
    Handle lock(CreateMutexW(nullptr,FALSE,(channel.name+L"-attach").c_str()));
    require(lock,"无法锁定任务通道");
    auto result=WaitForSingleObject(lock,500);
    require(result==WAIT_OBJECT_0||result==WAIT_ABANDONED,"其他窗口正在接管");
    struct Unlock {HANDLE h;~Unlock(){ReleaseMutex(h);}} unlock{lock};
    // A just-closed window can still appear as owner until the next watcher poll.
    // Only the watcher may release its handle. Never steal a live owner's slot.
    LONG previous=ctl.owner;
    if(previous&&!owns(ctl)){
        Handle process(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,previous));
        if(!process||WaitForSingleObject(process,0)!=WAIT_TIMEOUT||birth(process)!=ULONGLONG(ctl.ownerStart)){
            auto until=GetTickCount64()+500;
            while(ctl.owner==previous&&GetTickCount64()<until)Sleep(5);
        }
    }
    require(live(j,&ctl)&&!ctl.stop,"任务已结束或失联");
    if(!ctl.owner&&ctl.keep&&!ctl.stop){
        InterlockedExchange64(&ctl.ownerStart,birth(GetCurrentProcess()));
        InterlockedExchange(&ctl.owner,LONG(GetCurrentProcessId()));
    }
}
void snapshot(json& j,const Control& ctl){
    LONG owner=ctl.owner;
    j["owner"]=owner;j["ownerStart"]=owner?ULONGLONG(ctl.ownerStart):0;
    j["keep"]=bool(ctl.keep);j["background"]=bool(ctl.bg);j["timeoutMs"]=LONG(ctl.timeout);
    j["elapsedMs"]=GetTickCount64()-j.at("started").get<ULONGLONG>();
}
bool stopTree(Child& child){
    child.in.reset();
    WaitForSingleObject(child.proc,120);
    // Even a shell that exited during the grace period can leave descendants.
    if(!TerminateJobObject(child.job,1))return false;
    auto until=GetTickCount64()+1000;
    do{
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info{};
        if(!QueryInformationJobObject(child.job,JobObjectBasicAccountingInformation,&info,sizeof info,nullptr))return false;
        if(!info.ActiveProcesses)return true;
        Sleep(10);
    }while(GetTickCount64()<until);
    return false;
}
string shellQuote(string s){
    string q="'";for(char c:s)if(c=='\'')q+="'\\''";else q+=c;return q+"'";
}
struct Log {
    Path file;size_t size=0;
    void poll(HANDLE h){
        string s;Child::drain(h,s);if(s.empty())return;
        if(size<4194304){
            std::ofstream f(checked(file),std::ios::binary|std::ios::app);
            f.write(s.data(),std::min<size_t>(4194304-size,s.size()));
            require(bool(f),"日志写入失败 "+file.u8string());
        }
        size+=s.size();
    }
};
}
int watchJob(string id){
    json j;
    try{
        record(id);
        string request;char buffer[4096];DWORD n;
        while(ReadFile(GetStdHandle(STD_INPUT_HANDLE),buffer,sizeof buffer,&n,nullptr)&&n){
            request.append(buffer,n);require(request.size()<=65536,"启动参数过大");
        }
        j=json::parse(request);
        require(j.at("jobId")==id&&!fs::exists(record(id)),"非法启动");
        Channel channel(id,true);auto& ctl=*channel.ptr;
        ctl.created=birth(GetCurrentProcess());
        ctl.owner=j.at("owner").get<LONG>();
        ctl.ownerStart=j.at("ownerStart").get<LONG64>();
        Handle owner(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,ctl.owner));
        require(owner&&birth(owner)==j.at("ownerStart").get<ULONGLONG>()&&same(imagePath(owner),imagePath()),"所有者不存在");
        bool named=!j.at("terminal").get<string>().empty();
        auto args=vector<string>{"bash"};
        if(!named){args.push_back("-c");args.push_back(j.at("command"));}
        Child child(fs::u8path(j.at("cwd").get<string>()),args);
        if(!named)child.in.reset();
        for(;;){
            auto current=j.at("jobId").get<string>();
            auto done=record(current,".done");
            current.copy(ctl.current,sizeof ctl.current);
            auto start=GetTickCount64();
            ctl.timeout=j.at("timeoutMs").get<LONG>();ctl.bg=j.at("background").get<bool>();
            j.update(json{{"state","running"},{"watchPid",GetCurrentProcessId()},{"watchStart",ctl.created},
                     {"started",start},{"exitCode",nullptr},{"log",record(current,".out").filename().u8string()}});
            if(named){
                string command=j.at("command");
                child.send("builtin eval "+shellQuote(command)+" </dev/null\n__nil_rc=$?\n"
                    "builtin printf '%s\\n%s\\n' \"$__nil_rc\" \"$(builtin pwd -W)\" >"+shellQuote(done.generic_u8string())+"\n");
            }
            Log out{record(current,".out")},err{record(current,".err")};
            string state="running";int code=0;bool terminalAlive=false;
            auto save=[&]{
                j["state"]=state;snapshot(j,ctl);
                j["truncated"]=out.size>4194304||err.size>4194304;
                publish(record(current),stringify(j));
            };
            // Startup looks for hints, never opening every historical job.
            // The control channel remains authoritative if a hint is missing.
            Handle hint;
            save();
            for(;;){
                out.poll(child.out);err.poll(child.err);
                if(ctl.keep&&!hint){
                    hint.reset(CreateFileW(record(current,".keep").c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_DELETE,
                        nullptr,CREATE_NEW,FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr));
                }else if(!ctl.keep&&hint)hint.reset();
                if(ctl.owner){
                    if(!owner){
                        owner.reset(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,ctl.owner));
                        try{
                            if(owner&&(birth(owner)!=ULONGLONG(ctl.ownerStart)||!same(imagePath(owner),imagePath())))owner.reset();
                        }catch(const std::exception&){owner.reset();}
                    }
                    if(!owner||WaitForSingleObject(owner,0)!=WAIT_TIMEOUT){
                        owner.reset();InterlockedExchange(&ctl.owner,0);
                    }
                }
                bool timed=ctl.timeout>0&&GetTickCount64()-start>=ULONG(ctl.timeout);
                if(ctl.stop||(!ctl.owner&&!ctl.keep)||timed){
                    state="stopping";save();
                    state=stopTree(child)?(timed?"timed_out":"cancelled"):"lost";
                    break;
                }
                if(child.finished()){
                    code=child.code();state=code?"failed":"succeeded";break;
                }
                if(named&&fs::exists(done)){
                    std::ifstream f(done);string cwd;
                    if((f>>code)&&std::getline(f>>std::ws,cwd)&&!f.eof()){
                        j["terminalCwd"]=cwd;terminalAlive=true;state=code?"failed":"succeeded";break;
                    }
                }
                Sleep(12);
            }
            out.poll(child.out);err.poll(child.err);
            if(state=="succeeded"||state=="failed")j["exitCode"]=code;
            if(named&&!terminalAlive)j["terminalReset"]=true;
            save();
            if(!terminalAlive)return 0;
            auto next=record(id,".next");
            while(!fs::exists(next)){
                if(ctl.stop||child.finished()||WaitForSingleObject(owner,30)!=WAIT_TIMEOUT)return 0;
            }
            j=json::parse(load(next));fs::remove(next);
        }
    }catch(const std::exception& e){
        if(j.is_object()&&j.contains("jobId"))try{
            auto current=j["jobId"].get<string>();j["state"]="failed";j["error"]=e.what();publish(record(current),stringify(j));
        }catch(...){}
        return 1;
    }
}
namespace {
bool running(const json&j){return j["state"]=="running"||j["state"]=="stopping";}
bool visible(Context& c,const json& j,bool local){
    return j.at("project")==c.state["project"]&&(local||(!j.at("local").get<bool>()&&j.at("session")==c.session));
}
void refreshJob(json& j,Control* ctl){
    if(!running(j))return;
    if(live(j,ctl)){snapshot(j,*ctl);return;}
    // The watcher may have published its final record since our first read.
    auto latest=status(j.at("jobId"));
    if(!running(latest))j=std::move(latest);
    else j["state"]="lost";
}
json jobs(Context&c,const json&a,bool local){
    string op=field(a,"action"),id;int wait=0;
    auto& terms=c.state["terminals"][c.session];
    if(op=="list"){
        keys(a,{"action"});json all=json::array();
        for(auto& entry:fs::directory_iterator(data("jobs"))){
            if(entry.path().extension()!=".json")continue;
            try{
                auto j=status(entry.path().stem().u8string());
                if(visible(c,j,local)){
                    if(running(j)){
                        Channel ch(j["channel"].get<string>());
                        refreshJob(j,ch.ptr);
                    }
                    all.push_back(j);
                }
            }catch(...){}
        }
        return {{"ok",true},{"jobs",all}};
    }
    if(op=="run"){
        require(!busyPath(c,project(c)),"子任务正在写入，请等待后再启动 Bash");
        keys(a,{"action","command","terminal","cwd","background","timeoutMs","waitMs"});
        string cmd=field(a,"command");require(cmd.size()<=24000,"命令过长");
        string term=a.contains("terminal")?field(a,"terminal"):"";
        require(term.empty()||!a.contains("cwd"),"具名终端不能指定 cwd");
        bool bg=a.value("background",false);
        wait=number(a,"waitMs",bg?0:10000);
        int timeout=number(a,"timeoutMs",300000);
        require(timeout||bg,"无时限需要 background=true");
        Path cwd=a.contains("cwd")?target(c,field(a,"cwd"),false):c.cwd;
        string channel=id=token();
        if(!term.empty()){
            require(terms.contains(term),"请先 /terminal new "+term);
            string last=terms.at(term);
            if(!last.empty()){
                auto prior=status(last);channel=prior.at("channel");
                require(!running(prior),"终端忙");
                require(prior.contains("terminalCwd"),"终端已退出，请 reset");cwd=fs::u8path(prior.at("terminalCwd").get<string>());
            }
        }
        require(fs::is_directory(cwd),"cwd 无效");rules(c,fs::canonical(cwd));
        json j={{"jobId",id},{"channel",channel},{"command",cmd},{"cwd",cwd.u8string()},{"session",c.session},{"local",local},
                {"terminal",term},{"project",c.state["project"]},{"timeoutMs",timeout},{"background",bg},
                {"owner",GetCurrentProcessId()},{"ownerStart",birth(GetCurrentProcess())}};
        if(channel==id){
            Child watch(home(),{imagePath().u8string(),"--nil-watch",id},true);
            watch.send(j.dump());watch.in.reset();
            for(int i=0;i<500&&!fs::exists(record(id))&&!watch.finished();++i)Sleep(10);
        }else{
            Channel ch(channel);require(live(status(terms.at(term).get<string>()),ch.ptr)&&owns(*ch.ptr),"终端失联，请 reset");
            publish(record(channel,".next"),j.dump(),false);
            for(int i=0;i<500&&!fs::exists(record(id));++i)Sleep(10);
        }
        if(!term.empty())terms[term]=id;
    }else{
        id=field(a,"jobId");
        if(op=="wait"||op=="output"){
            if(op=="wait"){keys(a,{"action","jobId","cursor","limit","waitMs"});wait=number(a,"waitMs",30000);}
            else keys(a,{"action","jobId","cursor","limit"});
        }else if(local&&op=="timeout")keys(a,{"action","jobId","timeoutMs"});
        else keys(a,{"action","jobId"});
    }
    auto j=status(id);require(visible(c,j,local),"任务不可见");
    Channel ch(j.at("channel").get<string>());auto ctl=ch.ptr;
    refreshJob(j,ctl);
    if(op!="run"&&op!="wait"&&op!="output"&&op!="status"){
        require(running(j),"任务已结束或失联");
        if(local&&op=="attach")attach(ch,j);
        require(owns(*ctl),"任务由其他窗口控制或尚未接管");
        if(op=="stop"){ctl->stop=1;wait=2500;}
        else if(op=="background")ctl->bg=1;
        else if(local&&op=="timeout")ctl->timeout=number(a,"timeoutMs",300000);
        else if(local&&(op=="keep"||op=="unkeep")){
            require(j["terminal"]=="","具名终端不能保留");ctl->keep=op=="keep";
        }else require(local&&op=="attach","未知 action");
    }
    auto start=GetTickCount64();
    while(running(j)&&GetTickCount64()-start<ULONG(wait)&&!*c.cancel){
        if(op=="run"&&ctl->bg)break;
        Sleep(25);j=status(id);
        refreshJob(j,ctl);
    }
    if(running(j)&&op=="run"&&c.display&&*c.cancel&&!a.value("background",false)){
        ctl->stop=1;
        c.display("已请求停止前台任务 "+id+"，可用 /jobs 查看状态\n","tool");
    }
    if(running(j)){
        if(op=="run")ctl->bg=1;
        snapshot(j,*ctl);
        if(op=="run"&&c.onBackground&&!c.child)c.onBackground(c,id,local);
    }

    constexpr uint64_t radix=1ull<<23;
    require(!a.contains("cursor")||a.at("cursor").is_number_integer(),"cursor 必须是整数");
    uint64_t cursor=a.value("cursor",uint64_t(0));
    require(cursor<radix*radix,"无效 cursor");
    int limit=number(a,"limit",8192,1,65536);
    for(string stream:{"out","err"}){
        std::ifstream f(record(id,"."+stream),std::ios::binary);
        auto scale=stream=="out"?1ull:radix;
        string s(limit,'\0');f.seekg((cursor/scale)%radix);f.read(s.data(),limit);s.resize(size_t(f.gcount()));
        cursor+=scale*s.size();j["std"+stream]=s;
    }
    j["nextCursor"]=cursor;j["ok"]=true;
    return json::parse(stringify(j));
}
}


json backgroundStatus(const Context& c,const string& id,bool local){
    // No command execution, control changes or project-wide history scan.
    auto j=status(id);
    require(j.at("project")==c.state.at("project")&&j.at("session")==c.session&&j.at("local")==local,
            "任务不属于当前会话");
    if(running(j)){
        Channel channel(j.at("channel"));
        refreshJob(j,channel.ptr);
    }
    auto state=j.at("state").get<string>();
    require(running(j)||state=="succeeded"||state=="failed"||state=="cancelled"||state=="timed_out"||state=="lost",
            "任务状态无法核验");
    json result={{"state",state}};
    if(j.contains("exitCode")&&j.at("exitCode").is_number_integer())result["exitCode"]=j.at("exitCode").get<int>();
    if(running(j)||state=="lost")return result;
    // Only the local display gets a short excerpt. Avoid reading a multi-MiB log.
    for(string stream:{"out","err"}){
        std::ifstream f(record(id,"."+stream),std::ios::binary);
        char buf[256];
        if(f.read(buf,sizeof buf)||f.gcount())result[stream]=string(buf,size_t(f.gcount()));
    }
    return result;
}

void reportKeptJobs(Context& c){
    if(!enabled(c)||c.child)return;
    WIN32_FIND_DATAW file{};
    auto pattern=data("jobs")/L"J*.keep";
    auto h=FindFirstFileW(pattern.c_str(),&file);
    if(h==INVALID_HANDLE_VALUE)return;
    struct CloseSearch {HANDLE h;~CloseSearch(){FindClose(h);}} search{h};
    do{
        try{
            auto id=Path(file.cFileName).stem().u8string();
            auto j=status(id);
            if(!visible(c,j,true)||j.at("state")!="running"||j.at("channel")!=id)continue;
            Channel channel(id);
            if(!live(j,channel.ptr)||!channel.ptr->keep||channel.ptr->stop)continue;
            c.emit("发现保留任务 "+id+" · "+j.at("cwd").get<string>()+" · /jobs logs "+id+
                (channel.ptr->owner?" · 其他窗口控制中\n":" · /jobs attach "+id+"\n"));
        }catch(const std::exception&){/* The job may have finished during enumeration. */}
    }while(FindNextFileW(h,&file));
}

json runtimeTools(Context& c){
    auto tools=json::array();
    if(!enabled(c))return tools;
    auto add=[&](string name,string desc,vector<string> fields,vector<string> required){
        json props=json::object();
        for(string k:fields){
            string type=k=="background"?"boolean":k=="changes"?"array":
                (k=="offset"||k=="limit"||k=="count"||k=="waitMs"||k=="timeoutMs"||k=="cursor")?"integer":"string";
            props[k]={{"type",type}};
            if(k=="changes")props[k]["items"]={{"type","object"},{"required",{"oldText","newText"}},
                {"properties",{{"oldText",{{"type","string"}}},{"newText",{{"type","string"}}}}},{"additionalProperties",false}};
        }
        tools.push_back({{"name",name},{"description",desc},{"input_schema",{{"type","object"},{"properties",props},
            {"additionalProperties",false},{"required",required}}}});
    };
    add("read","Read utf-8. offset is 1-based line, limit in lines. Save version.",{"path","encoding","offset","limit"},{"path"});
    add("edit","Apply unique non-overlapping oldText/newText replacements on a read version.",{"path","changes","expectedVersion"},{"path","changes","expectedVersion"});
    add("write","Create by default. To replace read first and pass mode=replace and expectedVersion.",{"path","content","mode","expectedVersion"},{"path","content"});
    add("bash","run(command,cwd?,terminal?,background?,timeoutMs?,waitMs?), list, status/stop/background(jobId), wait/output(jobId,cursor?,limit?). waitMs does not cancel. Check target rules before cross-directory writes.",
        {"action","command","cwd","terminal","background","waitMs","timeoutMs","jobId","cursor","limit"},{"action"});
    add("websearch","DeepSeek public search, count 1 to 10. No private data.",{"query","count"},{"query"});
    add("webfetch","Fetch public URL as Markdown. Continue with nextOffset (byte).",{"url","offset","limit"},{"url"});
    return tools;
}
json runtimeCall(Context&c,const string&name,const json&a){
    require(enabled(c),"工作工具未启用");
    if(c.child){
        auto& allowed=c.state.at("tools");
        require(std::find(allowed.begin(),allowed.end(),name)!=allowed.end(),"子任务无此权限");
    }
    if(name=="read"||name=="edit"||name=="write")return files(c,name,a);
    if(name=="bash")return jobs(c,a,false);
    require(name=="websearch"||name=="webfetch","未知工作工具");
    return web(c,name,a);
}
string storageReport(const Context& c){
    const auto root=home()/"data";
    if(GetFileAttributesW(root.c_str())==INVALID_FILE_ATTRIBUTES&&GetLastError()==ERROR_FILE_NOT_FOUND)
        return "数据根 "+root.u8string()+" 尚未创建。\n";
    std::map<string,StorageCount> totals;
    vector<Path> dirs;
    scanDirectory(root,dirs,&totals["其他"]);
    static const std::map<string,string> categories={
        {"config","配置"},{"credentials","凭据"},{"sessions","会话"},{"skills","Skill 仓库及索引"},
        {"versions","版本快照"},{"drafts","候选草稿"},{"jobs","任务"},{"shell","Shell 环境"},
        {"tmp","临时目录"},{"logs","日志"},{"cache","缓存"},{"projects","项目映射"}};
    for(auto& dir:dirs){
        auto it=categories.find(dir.filename().u8string());
        auto& count=totals[it==categories.end()?"其他":it->first+" · "+it->second];
        vector<Path> stack{dir};
        while(!stack.empty()){
            if(*c.cancel)throw std::runtime_error("已中止");
            auto next=std::move(stack.back());stack.pop_back();
            scanDirectory(next,stack,&count);
        }
    }
    auto format=[](const StorageCount& count){
        auto size=std::to_string(count.bytes)+" B";
        if(count.bytes>=1048576){
            auto tenths=count.bytes/1048576*10+(count.bytes%1048576)*10/1048576;
            size=std::to_string(tenths/10)+"."+std::to_string(tenths%10)+" MiB ("+size+")";
        }
        return std::to_string(count.files)+" 个文件 · "+size;
    };
    string report="数据根 "+root.u8string()+"\n";
    StorageCount all;
    for(auto& [label,count]:totals){
        if(!count.files)continue;
        report+=label+" · "+format(count)+"\n";
        all.bytes+=count.bytes;all.files+=count.files;
    }
    return report+"合计 "+format(all)+"（逻辑大小，未含 Git 运行时）\n仅统计目录项，不读取文件正文或清理数据。\n";
}
bool runtimeCommand(Context&c,const string&line){
    std::istringstream is(line);string cmd,action,id;
    is>>cmd;
    if(cmd=="/pwd"){
        c.emit("cwd "+c.cwd.u8string()+"\nproject "+project(c).u8string()+"\ndata "+data("").u8string()+"\n");return true;
    }
    bool bang=!line.empty()&&line[0]=='!';
    if(!bang&&cmd!="/jobs"&&cmd!="/terminal"&&cmd!="/rules"&&cmd!="/reload"&&cmd!="/diff")return false;
    require(enabled(c)&&!c.child,"工作工具未启用");
    is>>action;
    if(cmd=="/rules"||cmd=="/reload"){
        if(cmd=="/rules"&&action=="reset")c.state.erase("ruleScopes");
        if(action=="init"&&!fs::exists(c.cwd/"AGENT.md")&&!fs::exists(c.cwd/"AGENTS.md"))
            files(c,"write",{{"path","AGENTS.md"},{"content","# 项目规则\n"}});
        initRuntime(c);c.emit(c.rules+"\n");return true;
    }
    if(cmd=="/diff"){
        for(auto& diff:c.state["diff"])c.emit(diff.get<string>()+"\n");return true;
    }
    auto& terms=c.state["terminals"][c.session];
    if(cmd=="/terminal"){
        is>>id;
        if(action.empty()||action=="list"){
            for(auto& kv:terms.items()){
                auto s=kv.value().get<string>();
                c.emit(kv.key()+" "+(s.empty()?c.cwd.u8string():stringify(status(s)))+"\n");
            }
        }else if(action=="new"){
            require(!id.empty()&&!terms.contains(id),"终端名缺失或已存在");terms[id]="";
        }else{
            require(terms.contains(id),"没有此终端");
            if(action=="use")c.state["activeTerminal"][c.session]=id;
            else{
                require(action=="reset"||action=="close","未知操作");
                if(terms[id]!=""){
                    auto j=status(terms[id].get<string>());Channel ch(j.at("channel"));
                    if(live(j,ch.ptr)&&owns(*ch.ptr))ch.ptr->stop=1;
                }
                if(action=="close"){
                    terms.erase(id);if(c.state["activeTerminal"][c.session]==id)c.state["activeTerminal"].erase(c.session);
                }else terms[id]="";
            }
        }
        return true;
    }
    auto seconds=[&]{
        long long n;require(bool(is>>n)&&n>=0&&n<=INT_MAX/1000&&(is.eof()||isspace((unsigned char)is.peek())),"超时需整秒");
        return int(n*1000);
    };
    json a;
    if(bang){
        a={{"action","run"},{"command",line.substr(1)}};
        if(c.state["activeTerminal"].contains(c.session))a["terminal"]=c.state["activeTerminal"][c.session];
    }else if(action=="run"){
        a={{"action","run"}};
        string flag;
        while(is>>flag&&flag!="--"){
            if(flag=="--timeout")a["timeoutMs"]=seconds();
            else if(flag=="--background")a["background"]=true;
            else throw std::runtime_error("用法 /jobs run [--background] [--timeout 秒] -- command");
        }
        string command;std::getline(is>>std::ws,command);a["command"]=command;
    }else if(action.empty()||action=="list")a={{"action","list"}};
    else{
        is>>id;
        if(action=="timeout")a["timeoutMs"]=seconds();
        if(action=="logs")action="output";if(action=="fg")action="wait";if(action=="bg")action="background";
        a["action"]=action;a["jobId"]=id;
        if(action=="output"){uint64_t cursor;if(is>>cursor)a["cursor"]=cursor;}
    }
    c.output(stringify(jobs(c,a,true))+"\n","tool");return true;
}
}

