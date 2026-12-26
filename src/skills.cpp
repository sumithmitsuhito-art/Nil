#include "skills.hpp"
#include "ui_spec.hpp"
#include "ui_seeds.hpp"
#include <windows.h>
#include <fstream>
#include <set>
#include <regex>
namespace nil {
namespace {
using Path=fs::path;
string readText(const Path& p,size_t cap=4194304){
    requireSkill(fs::file_size(p)<=cap,"file too large "+p.u8string());
    std::ifstream f(p,std::ios::binary|std::ios::ate);
    auto size=f.tellg();
    requireSkill(size>=0&&size<=std::streamoff(cap),"cannot read "+p.u8string());
    string contents(static_cast<size_t>(size),'\0');
    f.seekg(0);
    requireSkill(bool(f.read(contents.data(),size)),"short read "+p.u8string());
    return contents;
}
void save(const Path& p,const string& data){
    std::ofstream f(p,std::ios::binary);
    f<<data;
    f.close();
    requireSkill(bool(f),"write failed");
}
void noLink(const Path& p){
    requireSkill(!(GetFileAttributesW(p.c_str())&FILE_ATTRIBUTE_REPARSE_POINT),"link or missing "+p.u8string());
}
json scan(const Path& dir,const Path& dest={},bool importing=false,bool hashes=false){
    noLink(dir);
    json files=json::object();
    for(auto it=fs::recursive_directory_iterator(dir);it!=fs::recursive_directory_iterator();++it){
        auto& e=*it;
        if(importing&&it.depth()==0&&!_wcsicmp(e.path().filename().c_str(),L".git")){
            it.disable_recursion_pending();
            continue;
        }
        noLink(e.path());
        requireSkill(_wcsicmp(e.path().filename().c_str(),L".git")!=0,"import without .git");
        if(e.is_directory()) continue;
        requireSkill(e.is_regular_file()&&fs::hard_link_count(e.path())==1,"unexpected link");
        if(hashes) files[e.path().lexically_relative(dir).generic_u8string()]=agentVersion(e.path());
        if(!dest.empty()){
            auto p=dest/e.path().lexically_relative(dir);
            fs::create_directories(p.parent_path());
            fs::copy_file(e.path(),p);
        }
    }
    return files;
}
Path resource(Path dir,const string& relative){
    auto path=fs::u8path(relative);
    requireSkill(!path.has_root_path()&&relative.find(':')==string::npos&&relative.find('\0')==string::npos,"invalid resource");
    noLink(dir);
    for(auto& part:path){
        auto s=part.u8string();
        requireSkill(!s.empty()&&s.back()!='.'&&s.back()!=' ',"invalid path component");
        dir/=part;
        noLink(dir);
    }
    requireSkill(fs::is_regular_file(dir),"not a file");
    return dir;
}
void validName(const string& name){
    static const std::regex valid("[a-z][a-z0-9_-]{0,62}"),device("con|prn|aux|nul|com[0-9]|lpt[0-9]");
    requireSkill(std::regex_match(name,valid)&&!std::regex_match(name,device),"invalid name "+name);
}
string clipped(string text,size_t bytes){
    if(text.size()<=bytes)return text;
    while(bytes&&(text[bytes]&192)==128)--bytes;
    return text.substr(0,bytes);
}
json manifest(const Path& dir,const string& id){
    auto md=readText(resource(dir,"SKILL.md"));
    if(!md.compare(0,3,"\xef\xbb\xbf")) md.erase(0,3);
    string header=md;
    header.erase(std::remove(header.begin(),header.end(),'\r'),header.end());
    requireSkill(md.rfind("# "+id+"\n",0)==0||md.rfind("# "+id+"\r\n",0)==0||
        (header.rfind("---\n",0)==0&&header.find("\n---")!=string::npos&&header.substr(0,header.find("\n---")+1).find("\nname: "+id+"\n")!=string::npos),
        "expected # "+id+" in SKILL.md");
    json m={{"schemaVersion",1},{"id",id}};
    if(fs::exists(dir/"skill.json")) m=json::parse(readText(resource(dir,"skill.json")));
    requireSkill(m.at("id")==id&&m.at("schemaVersion")==1,"id/version mismatch");
    for(string key:{"requires","tools","prompts"})
        requireSkill(!m.contains(key)||m.at(key).is_array(),"expected array "+key);
    auto dependency=[](const string& dep){
        requireSkill(dep=="bash"||dep=="git","missing or unsupported dependency "+dep);
        wchar_t path[32768];
        auto n=GetModuleFileNameW(nullptr,path,32768);
        requireSkill(n&&n<32768&&fs::is_regular_file(Path(path).parent_path()/"runtime/git"/
            (dep=="bash"?"usr/bin/bash.exe":"mingw64/bin/git.exe")),"missing dependency "+dep);
    };
    for(string dep:m.value("requires",json::array()))dependency(dep);
    if(!m.contains("description")){
        std::istringstream in(header);
        for(string line;std::getline(in,line);){
            if(line.empty()||line[0]=='#'||line=="---"||line.rfind("name:",0)==0)continue;
            m["description"]=clipped(line.rfind("description: ",0)==0?line.substr(13):line,256);
            break;
        }
    }
    requireSkill(m.value("description",id).size()<=2048,"description too long");
    std::set<string> names={"read","write","edit","bash","websearch","webfetch","web_search","web_fetch","search","fetch","skill","subagent"};
    for(auto& t:m.value("tools",json::array())){
        string name=t.at("name");
        validName(name);
        requireSkill(names.insert(name).second&&!t.at("description").get<string>().empty(),"duplicate or missing description");
        auto& schema=t.at("inputSchema");
        requireSkill(schema.at("type")=="object"&&schema.at("properties").is_object()&&schema.at("additionalProperties")==false,"need strict object inputSchema");
        requireSkill(schema.value("required",json::array()).is_array(),"invalid required");
        for(string key:schema.value("required",json::array()))requireSkill(schema.at("properties").contains(key),"unknown required "+key);
        for(auto& spec:schema.at("properties")){
            static const std::set<string> types={"string","integer","number","boolean","array","object","null"};
            requireSkill(types.count(spec.at("type").get<string>())&&spec.value("enum",json::array()).is_array(),"invalid parameter type");
        }
        auto ext=resource(dir,t.at("entry")).extension();
        if(ext==".sh") dependency("bash");
        int timeout=t.value("timeoutMs",10000);
        requireSkill((ext==".sh"||ext==".exe")&&timeout>0&&timeout<=300000,"bad entry or timeout");
    }
    for(auto& p:m.value("prompts",json::array())){
        validName(p.at("name"));
        requireSkill(names.insert(p.at("name")).second,"duplicate name");
        resource(dir,p.at("file"));
    }
    if(m.contains("ui")){
        ui::validate(m.at("ui"));
        if(m["ui"].contains("entry")){
            auto exe=resource(dir,m["ui"]["entry"].get<string>());
            requireSkill(exe.extension()==".exe","界面入口必须是候选目录中的 .exe");
        }
        requireSkill(m.value("tools",json::array()).empty()&&m.value("prompts",json::array()).empty(),
                     "主界面不能同时提供模型工具或提示词");
        m.erase("instructions");
    }else m["instructions"]=md;
    m.erase("revision");
    m.dump();
    return m;
}
json invoke(const Path& dir,const Path& cwd,const json& t,const json& input,const std::atomic_bool* cancel){
    auto& schema=t.at("inputSchema");
    requireSkill(input.is_object(),"object required");
    for(string key:schema.value("required",json::array())) requireSkill(input.contains(key),"missing "+key);
    for(auto& [key,value]:input.items()){
        auto& spec=schema.at("properties").at(key);
        string type=spec.at("type");
        requireSkill(type==value.type_name()||(type=="integer"&&value.is_number_integer()),"bad parameter "+key);
        if(spec.contains("enum")){
            auto& choices=spec.at("enum");
            requireSkill(std::find(choices.begin(),choices.end(),value)!=choices.end(),"bad enum "+key);
        }
    }
    auto p=resource(dir,t.at("entry"));
    std::vector<string> cmd;
    if(p.extension()==".sh") cmd.push_back("bash");
    cmd.push_back(p.generic_u8string());
    auto r=managedProcess(cwd,cmd,input.dump()+"\n",t.value("timeoutMs",10000),cancel);
    requireSkill(!r.code,"tool exit "+std::to_string(r.code)+" "+r.err);
    auto output=json::parse(r.out);
    requireSkill(output.is_object(),"object response required");
    return output;
}
int test(const Path& dir,const json& m,const std::atomic_bool* cancel){
    int count=0;
    for(auto& t:m.value("tools",json::array())){
        bool good=false,bad=false;
        for(auto& x:t.at("tests")){
            auto& input=x.at("input");
            if(x.value("error",false)){
                try{bad=invoke(dir,dir,t,input,cancel).value("ok",true)==false;}
                catch(const std::exception&){bad=true;}
                requireSkill(bad,"expected failure");
            }else{
                auto result=invoke(dir,dir,t,input,cancel);
                requireSkill(result.value("ok",true)&&result==x.at("output"),"sample mismatch");
                good=true;
            }
            count++;
        }
        requireSkill(good&&bad,"need output and error samples");
    }
    return count;
}
struct Registry {
    Context& c;
    Path data,file;
    json index;
    string project;
    const ui::Seed* seed=nullptr;
    HANDLE handle=INVALID_HANDLE_VALUE;
    Registry(Context& ctx):c(ctx),data(c.root/"data"),file(data/"skills/index.json"),
        project(c.state.value("project",c.cwd.u8string())){
        fs::create_directories(file.parent_path());
        noLink(data);
        noLink(file.parent_path());
        if(fs::exists(file)) index=json::parse(readText(file,67108864));
        else index={{"entries",json::object()},{"ui","nil-default"}};
    }
    ~Registry(){if(handle!=INVALID_HANDLE_VALUE) CloseHandle(handle);}
    void lock(){
        if(handle!=INVALID_HANDLE_VALUE)return;
        handle=CreateFileW((data/"skills/index.lock").c_str(),GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,0,nullptr);
        requireSkill(handle!=INVALID_HANDLE_VALUE,"registry busy");
        if(fs::exists(file)) index=json::parse(readText(file,67108864));
    }
    void persist(){
        auto tmp=data/"skills/index.tmp";
        auto encoded=index.dump();
        requireSkill(encoded.size()<=67108864,"skill index full");
        save(tmp,encoded);
        requireSkill(MoveFileExW(tmp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0,"index update failed");
    }
    Path version(const string& id,const string& rev){
        validName(id);
        requireSkill(!rev.empty()&&rev.find_first_not_of("0123456789abcdef")==string::npos,"bad revision");
        return data/"versions"/id/rev;
    }
    bool visible(const json& row){
        string scope=row.at("scope");
        return scope=="global"||scope==project;
    }
    string selected() const {
        if(index.contains("projectUIs")&&index["projectUIs"].contains(project))
            return index["projectUIs"].at(project);
        auto id=index.value("ui","nil-default");
        auto& rows=index.at("entries");
        if(rows.contains(id)&&rows.at(id).value("scope","global")!="global"&&
           rows.at(id).value("scope","")!=project)return "nil-default";
        return id;
    }
    void choose(const string& id){
        auto old=selected();
        auto& entries=index.at("entries");
        if(old!=id){
            index["previousUI"][project]=old;
            // Only the selected UI is pinned by selection, independent of
            // the usage counters for regular skills.
            if(entries.contains(old)&&entries.at(old).value("isUI",false)){
                auto& previous=entries[old];
                previous.erase("pin");
                previous["priority"]="P1";
            }
        }
        if(entries.contains(id)&&entries.at(id).value("scope","global")!="global")
            index["projectUIs"][project]=id;
        else{
            index["ui"]=id;
            if(index.contains("projectUIs"))index["projectUIs"].erase(project);
        }
    }
    void setView(const string& id,const json& m){
        if(c.checkUi)c.checkUi(m.at("ui"));
        if(m.at("ui").contains("entry")){
            if(!c.prepareUi)return; // Plain mode, headless run or safe recovery.
            auto rev=m.at("revision").get<string>();
            auto& row=index.at("entries").at(id);
            requireSkill(row.value("nativeRevision","")==rev&&row.contains("checksums")&&row.at("checksums").contains(rev),
                         "界面程序需要用户通过 /ui run "+id+" 授权此版本");
            auto exe=resource(version(id,rev),m.at("ui").at("entry").get<string>());
            c.prepareUi(exe,m);
        }
        c.state["ui"]=m.at("ui");
        c.state["uiId"]=id;
        c.state["uiRev"]=m.at("revision");
    }
    json checked(const string& id,const json& row){
        string rev=row.at("revision");
        auto path=version(id,rev);
        if(row.contains("checksums")&&row.at("checksums").contains(rev)){
            auto signature=path.parent_path()/(rev+".json");
            requireSkill(agentVersion(signature)==row.at("checksums").at(rev)&&
                scan(path,{},false,true)==json::parse(readText(signature,16777216)),"modified version "+id+" "+rev);
        }
        auto m=manifest(path,id);
        m["revision"]=rev;
        return m;
    }
    void load(const string& id,const json& row){
        auto m=checked(id,row);
        for(auto& t:m.value("tools",json::array()))
            for(auto& [other,active]:c.state["activeSkills"].items())
                if(other!=id) for(auto& prev:active.value("tools",json::array()))
                    requireSkill(prev.at("name")!=t.at("name"),"name in use");
        if(m.contains("ui")){
            if(m.at("ui").value("role","main")=="widget"){
                c.state["widgets"][id]=m;
                return;
            }
            if(selected()==id)setView(id,m);
            c.state["activeSkills"].erase(id);
            return;
        }
        c.state["activeSkills"][id]=m;
    }
    void session(const string& use={});
    void overlay(){
        auto& entries=index.at("entries");
        for(auto& [id,row]:c.state["temporarySkills"].items()){
            if(entries.contains(id)){
                auto& saved=entries.at(id);
                if(!visible(saved)||saved.value("disabled",false)||saved.value("locked",false)||
                   saved.at("revision")!=row.at("baseRevision"))continue;
            }else if(row.at("baseRevision")!=""||index["removed"].contains(id))continue;
            entries[id]=row;
        }
    }
    void startup(bool refresh);
    json catalog(bool user,const string& query={});
    json action(json args,bool user);
};

constexpr int p0Bytes=32768,p0Millis=100;
void Registry::startup(bool refresh){
    auto& active=c.state["activeSkills"];
    auto& automatic=c.state["automaticSkills"];
    if(!refresh)automatic=json::object();
    int bytes=0;
    auto start=GetTickCount64();
    const auto current=selected();
    for(bool pinned:{true,false})for(auto& [id,row]:index.at("entries").items()){
        if(!visible(row)||row.contains("pin")!=pinned)continue;
        if((row.value("isUI",false)&&!row.value("isWidget",false))||current==id){
            if(id==current&&!row.value("disabled",false)&&!refresh){
                try{
                    auto spec=checked(id,row);
                    setView(id,spec);
                }catch(const std::exception& e){
                    if(row.value("nativeView",false)&&row.value("nativeRevision","")==row.at("revision")){
                        try{forgetViewApproval(c.root,id,row.at("revision"));}catch(...){}
                    }
                    if(c.emit)c.emit(id+" 启动失败，使用应急视图。/ui reset 可重置。"+e.what()+"\n");
                }
            }
            continue;
        }
        if(row.value("disabled",false)||row.at("priority")!="P0"){
            if(automatic.contains(id)){
                automatic.erase(id);active.erase(id);
                c.state["widgets"].erase(id);
                if(index.at("ui")==id)c.state.erase("ui");
            }
            continue;
        }
        if(row.value("isWidget",false)){
            if(!automatic.contains(id)&&!c.state["manualSkills"].contains(id)){
                try{load(id,row);automatic[id]=true;}
                catch(const std::exception& e){if(c.emit)c.emit(id+" "+e.what()+"\n");}
            }
            continue;
        }
        auto cost=row.value("bytes",0);
        bool over=bytes+cost>p0Bytes||GetTickCount64()-start>=p0Millis;
        bool manual=c.state["manualSkills"].contains(id);
        if(over&&!pinned&&!row.value("locked",false)&&index.value("grading",true)){
            if(refresh){row["priority"]="P1";row["reason"]="P0 超出预算";}
            if(manual)continue;
            automatic.erase(id); active.erase(id);
            continue;
        }
        bytes+=cost;
        if(manual)continue;
        if(over&&c.emit)c.emit(id+" 固定 P0 超出预算 "+std::to_string(row.value("bytes",0))+" bytes\n");
        if(automatic.contains(id))continue;
        try{load(id,row);automatic[id]=true;}
        catch(const std::exception& e){if(c.emit)c.emit(id+" "+e.what()+"\n");}
    }
}

// Only a real turn or successful use opens a slot. Restoring an earlier
// session reuses its original slot, even after a process restart.
void Registry::session(const string& use){
    if(c.session.empty()||c.safe||c.child)return;
    lock();
    auto& rows=index.at("entries");
    bool grading=index.value("grading",true),changed=false,opened=false;
    for(string scope:{string("global"),project}){
        auto& ledger=index["sessions"][scope];
        bool fresh=!ledger.contains(c.session);
        int n=int(ledger.size());
        auto& slot=ledger[c.session];
        if(fresh){
            slot={{"n",n+1}};
            opened=changed=true;
        }
        for(auto& [id,row]:rows.items()){
            if(row.at("scope")!=scope||row.value("disabled",false)||row.value("isUI",false))continue;
            if(fresh){
                auto& hits=row["hits"];
                if(hits.is_null())hits=json::array();
                hits.erase(std::remove_if(hits.begin(),hits.end(),[&](int s){return s<=n-10;}),hits.end());
                if(!row.contains("since"))row["since"]=n;
                int idle=n-row.value("lastSlot",row.at("since").get<int>());
                row["idle"]=idle;
                row["recent"]=hits.size();
                if(grading&&!row.contains("pin")&&!row.value("locked",false)){
                    string p=row.at("priority"),why=row.value("reason","保留 "+row.at("priority").get<string>());
                    if(idle>=30){p="P2";why="连续 30 个会话未使用";}
                    else if(idle>=10){p="P1";why="连续 10 个会话未使用";}
                    else if(hits.size()>=3){p="P0";why="最近 10 个会话使用 ≥3 次";}
                    else if(p=="P2"&&!hits.empty()){p="P1";why="重新使用";}
                    row["priority"]=p;row["reason"]=why;
                }
            }
            if(id!=use||slot["used"].contains(id)||row.value("last","")==c.session)continue;
            slot["used"][id]=true;
            int ordinal=slot.at("n");
            row["last"]=c.session;
            row["uses"]=row.value("uses",0)+1;
            row["lastSlot"]=std::max(ordinal,row.value("lastSlot",0));
            if(ordinal>int(ledger.size())-10)row["hits"].push_back(ordinal);
            row["recent"]=row["hits"].size();
            row["idle"]=int(ledger.size())-row.at("lastSlot").get<int>();
            changed=true;
        }
    }
    if(opened)startup(true);
    if(changed)persist();
    c.state["gradedSession"]=c.session;
}

json Registry::catalog(bool user,const string& query){
    json result={{"ok",true},{"skills",json::object()}};
    if(user){
        result["ui"]=c.state.value("uiId","nil-rescue");
        for(string key:{"create","update","persist","grading"})result["settings"][key]=index.value(key,true);
    }
    auto& results=result["skills"];
    auto add=[&](const string& id,json row){
        if(!visible(row)||(!user&&(row.value("disabled",false)||row.value("isUI",false))))return;
        if((id+" "+row.value("description","")).find(query)==string::npos)return;
        for(string key:{"checksums","hits"})row.erase(key);
        if(!user){row.erase("history");row.erase("source");}
        for(string key:{"locked","disabled"})row[key]=row.value(key,false);
        for(string key:{"idle","uses","recent"})row[key]=row.value(key,0);
        row["description"]=row.value("description",id);
        row["reason"]=row.at("disabled")==true?"已禁用":row.contains("pin")?"手动固定":
            row.at("locked")==true?"已锁定":!index.value("grading",true)?"自动分级关闭":row.value("reason","默认 P1");
        row["loaded"]=c.state["activeSkills"].contains(id);
        if(row.value("isWidget",false)){
            row["loaded"]=c.state["widgets"].contains(id);
        }else if(row.value("isUI",false)){
            row["selected"]=c.state.value("uiId","")==id;
            row["loaded"]=row["selected"];
            row["reason"]=row["selected"]==true?"当前主界面":"F6 预览，/ui 选择";
            row["priority"]=row["selected"]==true?"P0":"P1";
        }
        results[id]=std::move(row);
    };
    for(auto& [id,row]:index.at("entries").items())if(visible(row))add(id,row);
    for(auto& [id,row]:c.state["temporarySkills"].items()){
        if(!results.contains(id)&&user){
            add(id,row);
            results[id]["revision"]="";
            results[id]["history"]=json::array();
        }
        if(results.contains(id))results[id]["temporary"]=true;
    }
    if(user)for(auto& [id,d]:c.state["skillCandidates"].items()){
        if(!results.contains(id))add(id,{{"revision",""},{"scope",project},{"priority","P1"},{"history",json::array()},{"reason","草稿"}});
        if(results.contains(id))results[id]["draft"]=d.at("path");
    }
    return result;
}
string git(const Path& repo,const Path& draft,std::vector<string> argv){
    std::vector<string> cmd={"git","-c","user.name=Nil","-c","user.email=nil@localhost","-c","core.autocrlf=false",
        "-c","core.hooksPath=NUL","--git-dir="+(repo/".git").generic_u8string(),"--work-tree="+draft.generic_u8string()};
    cmd.insert(cmd.end(),argv.begin(),argv.end());
    auto r=process(draft,cmd);
    requireSkill(!r.code,r.err);
    while(!r.out.empty()&&(r.out.back()=='\n'||r.out.back()=='\r')) r.out.pop_back();
    return r.out;
}

json Registry::action(json args,bool user){
    string op=args.value("action","list"),id=args.value("id",""),arg=args.value("revision","");
    auto& active=c.state["activeSkills"];
    auto& drafts=c.state["skillCandidates"];
    if(op=="list"||op=="search")return catalog(user,args.value("query",""));
    if(!user){
        static std::set<string> allowed={"inspect","load","unload","create","checkout","validate","test","diff","apply","reload","rollback"};
        requireSkill(allowed.count(op),"user action required");
    }
    if(op=="settings"){
        lock();
        if(!id.empty()){
            requireSkill(id=="create"||id=="update"||id=="persist"||id=="grading","expected create/update/persist/grading");
            requireSkill(arg=="on"||arg=="off","expected on/off");
            index[id]=arg=="on";
            persist();
        }
        return catalog(true).at("settings");
    }
    Path source;
    if(op=="import"){
        auto path=args.at("path").get<string>();
        if(path.size()>=2&&path.front()=='"'&&path.back()=='"')path=path.substr(1,path.size()-2);
        source=fs::canonical(c.cwd/fs::u8path(path));
        id=source.filename().u8string();
        if(fs::exists(source/"skill.json")) id=json::parse(readText(resource(source,"skill.json"))).at("id");
    }
    validName(id);
    lock();
    if(op=="ui"&&user&&id=="nil-rescue"&&arg=="select"){
        choose(id);
        persist();
        c.state.erase("ui");c.state.erase("uiRev");c.state.erase("uiId");
        return {{"ok",true}};
    }
    auto& entries=index.at("entries");
    if(entries.contains(id)) requireSkill(visible(entries.at(id)),"id in another scope");
    auto row=entries.value(id,json{{"scope",project},{"priority","P1"},{"revision",""},{"history",json::array()}});
    if(!user) requireSkill(!row.value("disabled",false),"disabled");
    string rev=row.at("revision");
    if(!user&&row.value("isUI",false)&&row.value("nativeView",false)&&op!="inspect")
        throw std::runtime_error("可执行主界面只能由用户管理");
    if(seed){
        if(!rev.empty()&&op=="create")return {{"ok",true},{"exists",true}};
        row["scope"]="global";
    }
    auto repo=data/"skills"/id;
    auto draft=data/"drafts"/id;
    json out={{"ok",true},{"id",id}};
    if(op=="update"){
        requireSkill(row.contains("source"),"no local source");
        source=fs::canonical(fs::u8path(row.at("source").get<string>()));
    }
    if(op=="create"||op=="checkout"||op=="import"||op=="update"){
        requireSkill(op!="create"||rev.empty(),"id exists");
        if(index["removed"].contains(id)&&rev.empty())
            requireSkill(user&&!source.empty()&&visible(index.at("removed").at(id)),"removed id: user must import");
        requireSkill(seed||((id!="nil-default"&&id!="nil-focus"&&id!="nil-rescue")||!rev.empty()),"reserved UI id");
        requireSkill(user||!rev.empty()||index.value("create",true),"automatic creation disabled");
        requireSkill(!drafts.contains(id),"pending draft, inspect first");
        fs::create_directories(repo);
        noLink(repo);
        if(!fs::exists(repo/".git")){
            auto init=process(repo,{"git","init","-q","."});
            requireSkill(!init.code,init.err);
        }
        noLink(repo/".git");
        static std::atomic<unsigned> seq{0};
        fs::create_directories(data/"drafts");
        noLink(data/"drafts");
        fs::create_directories(draft);
        noLink(draft);
        draft/=std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64())+"-"+std::to_string(++seq);
        if(!source.empty()){
            for(Path p=data;!p.empty();p=p.parent_path()){
                requireSkill(!fs::equivalent(p,source),"cannot import parent of Nil data");
                if(p==p.root_path()) break;
            }
        }
        requireSkill(fs::create_directories(draft),"draft exists");
        if(!source.empty()){
            scan(source,draft,true);
            out["source"]=source.u8string();
            if(rev.empty()&&index["removed"].contains(id)){
                auto saved=index.at("removed").at(id);
                rev=saved.at("revision");
                entries[id]=std::move(saved);
                index.at("removed").erase(id);
                persist();
            }
        }
        else if(seed){
            save(draft/"SKILL.md",seed->instructions);
            save(draft/"skill.json",seed->manifest);
        }
        else if(!rev.empty()){
            auto& history=row.at("history");
            if(!arg.empty())requireSkill(std::find(history.begin(),history.end(),arg)!=history.end(),"unknown revision");
            if(arg.empty()||arg==rev)checked(id,row);
            scan(version(id,arg.empty()?rev:arg),draft);
        }
        else{
            save(draft/"SKILL.md","# "+id+"\n\n"+args.value("description","Describe usage here.")+"\n");
            if(arg=="ui"){
                auto sample=json::parse(ui::seeds[0].manifest);
                sample["id"]=id;sample["description"]=id;
                sample["ui"]["title"]=clipped(id,48);
                sample["ui"]["prompt"]=id+"> ";
                sample["ui"]["greeting"]=id;
                save(draft/"skill.json",sample.dump(2));
            }
            if(arg=="widget"){
                json widget={{"apiVersion",1},{"role","widget"},{"slot","status"},
                             {"title","时间"},{"field","clock"}};
                save(draft/"skill.json",json{{"schemaVersion",1},{"id",id},
                      {"description",id},{"ui",widget}}.dump(2));
            }
            if(arg=="prompt"){
                save(draft/"prompt.md","Review {{args}}\n");
                save(draft/"skill.json",json{{"id",id},{"schemaVersion",1},
                    {"prompts",json::array({{{"name","run"},{"file","prompt.md"}}})}}.dump(2));
            }
            if(arg=="tool"){
                save(draft/"tool.sh","echo '{\"ok\":true}'\n");
                json tool={{"name",id},{"description","Sample tool"},{"entry","tool.sh"},
                    {"inputSchema",{{"type","object"},{"properties",json::object()},{"additionalProperties",false}}},
                    {"tests",json::array({{{"input",json::object()},{"output",{{"ok",true}}}},{{"input",{{"bad",1}}},{"error",true}}})}};
                save(draft/"skill.json",json{{"id",id},{"schemaVersion",1},{"tools",json::array({tool})}}.dump(2));
            }
        }
        out["candidateId"]=draft.filename().u8string();
        out["baseRevision"]=rev;
        out["path"]=draft.u8string();
        drafts[id]=out;
        c.state["drafts"].push_back(draft.u8string());
        return out;
    }
    if(op=="inspect"||op=="history"){
        row.erase("checksums");
        out["entry"]=row;
        if(drafts.contains(id)) out["draft"]=drafts.at(id);
        if(!rev.empty()&&op=="inspect") out["manifest"]=manifest(version(id,rev),id);
        return out;
    }
    auto forget=[&]{
        auto path=drafts.at(id).at("path");
        auto& paths=c.state.at("drafts");
        paths.erase(std::remove(paths.begin(),paths.end(),path),paths.end());
        drafts.erase(id);
    };
    if(op=="discard"){
        requireSkill(!busyPath(c,fs::u8path(drafts.at(id).at("path").get<string>())),"agent writing draft");
        if(c.state.at("temporarySkills").erase(id))active.erase(id);
        forget();
        return out;
    }
    if(op=="draft"||op=="write"){
        draft=fs::u8path(drafts.at(id).at("path").get<string>());
        requireSkill(!busyPath(c,draft),"agent writing draft");
        scan(draft);
        auto md=resource(draft,"SKILL.md");
        auto config=draft/"skill.json";
        auto m=fs::exists(config)?json::parse(readText(config)):json{{"id",id},{"schemaVersion",1}};
        auto text=readText(md);
        auto prompt=draft/"prompt.md";
        if(op=="write"){
            auto input=json::parse(arg);
            if(input.contains("ui")){
                requireSkill(m.contains("ui"),"请先创建 ui 草稿");
                ui::validate(input.at("ui"));
                m["ui"]=input.at("ui");
            }
            if(input.contains("description"))m["description"]=input.at("description").get<string>();
            if(input.contains("instructions")){
                requireSkill(!text.compare(0,2,"# "),"edit front matter directly in draft");
                save(md,"# "+id+"\n"+input.at("instructions").get<string>());
            }
            if(input.contains("prompt"))save(resource(draft,"prompt.md"),input.at("prompt").get<string>());
            save(config,m.dump(2));
        }else{
            out["description"]=m.value("description",id);
            out["instructions"]=text.substr(text.find('\n')+1);
            if(m.contains("ui"))out["ui"]=m.at("ui");
            if(fs::exists(prompt))out["prompt"]=readText(prompt);
        }
        return out;
    }
    bool temporary=false;
    if(op=="validate"||op=="test"||op=="diff"||op=="apply"){
        auto& info=drafts.at(id);
        if(!arg.empty())requireSkill(info.at("candidateId")==arg,"wrong candidate");
        draft=fs::u8path(info.at("path").get<string>());
        requireSkill(!busyPath(c,draft),"agent writing draft");
        auto before=scan(draft,{},false,true);
        auto m=manifest(draft,id);
        if(m.contains("ui")&&c.checkUi)c.checkUi(m.at("ui"));
        out["manifest"]=m;
        if(op=="validate") return out;
        if(op=="diff"){
            git(repo,draft,{"add","-Af","."});
            std::vector<string> cmd={"diff","--cached","--no-ext-diff","--no-textconv"};
            if(!rev.empty()) cmd.push_back(rev);
            out["diff"]=git(repo,draft,cmd);
            return out;
        }
        requireSkill(!c.safe,"safe mode");
        requireSkill(!row.value("disabled",false),"disabled");
        if(op=="test"){
            out["passed"]=test(draft,m,c.cancel.get());
            return out;
        }
        requireSkill(info.at("baseRevision")==rev,"stale draft");
        requireSkill(!index["removed"].contains(id),"removed id: user must import");
        requireSkill(user||(!row.value("locked",false)&&(rev.empty()?index.value("create",true):index.value("update",true))),"draft only");
        temporary=!user&&!index.value("persist",true);
        if(selected()==id||row.value("isUI",false))requireSkill(m.contains("ui"),"active UI required");
        if(m.contains("ui")){
            bool widget=m.at("ui").value("role","main")=="widget";
            requireSkill(rev.empty()||row.value("isWidget",false)==widget,"请为另一种界面角色创建新的 Skill");
            requireSkill(!temporary,"临时界面请由用户明确应用");
            bool native=m.at("ui").contains("entry");
            if(native||row.value("nativeView",false)){
                requireSkill(user,"可执行主界面需要由用户应用");
                requireSkill(selected()!=id,"改版前请先切换到其他界面");
                row.erase("nativeRevision");
            }
            row["nativeView"]=native;
            row["isUI"]=true;
            row["isWidget"]=widget;
            if(selected()==id)row["pin"]=row["priority"]="P0";
        }else row["isUI"]=false;
        for(auto& t:m.value("tools",json::array()))for(auto& [other,loaded]:active.items())
            if(other!=id)for(auto& prev:loaded.value("tools",json::array()))
                requireSkill(prev.at("name")!=t.at("name"),"name in use");
        git(repo,draft,{"add","-Af","."});
        string tree=git(repo,draft,{"write-tree"});
        out["passed"]=test(draft,m,c.cancel.get());
        requireSkill(!*c.cancel&&before==scan(draft,{},false,true)&&manifest(draft,id)==m,"draft changed during test");
        git(repo,draft,{"add","-Af","."});
        requireSkill(tree==git(repo,draft,{"write-tree"}),"draft changed during test");
        std::vector<string> commit={"commit-tree",tree,"-m",id+(user?" user":" agent")+" validated samples="+out.at("passed").dump()};
        if(!rev.empty()) commit.insert(commit.end(),{"-p",rev});
        rev=git(repo,draft,commit);
        if(!temporary)git(repo,draft,{"update-ref","refs/heads/version-"+rev,rev});
        auto dest=version(id,rev);
        fs::create_directories(data/"versions");
        noLink(data/"versions");
        fs::create_directories(dest.parent_path());
        noLink(dest.parent_path());
        if(!fs::exists(dest)) scan(draft,dest);
        requireSkill(before==scan(dest,{},false,true),"snapshot mismatch");
        auto signature=data/"versions"/id/(rev+".json");
        if(!fs::exists(signature))save(signature,before.dump());
        noLink(signature);
        requireSkill(json::parse(readText(signature,16777216))==before,"snapshot checksum mismatch");
        row["checksums"][rev]=agentVersion(signature);
        if(info.contains("source"))row["source"]=info.at("source");
        row["revision"]=rev;
        if(row.at("history").empty()||row.at("history").back()!=rev)row["history"].push_back(rev);
        row["description"]=m.value("description",id);
        row["bytes"]=m.value("instructions","").size()+m.value("tools",json::array()).dump().size();
        if(!row.contains("since"))row["since"]=index["sessions"][row.at("scope").get<string>()].size();
    }else{
        requireSkill(!rev.empty(),"unknown skill");
        if(op=="rollback"){
            requireSkill(user||(!row.value("locked",false)&&index.value("update",true)&&index.value("persist",true)),"locked");
            auto& history=row.at("history");
            requireSkill(std::find(history.begin(),history.end(),arg)!=history.end(),"unknown revision");
            row["revision"]=arg;
            auto m=checked(id,row);
            requireSkill((m.contains("ui")&&m.at("ui").value("role","main")=="widget")==
                         row.value("isWidget",false),"不能回滚为另一类界面");
            if(selected()==id||row.value("isUI",false))requireSkill(m.contains("ui"),"active UI required");
            bool native=m.contains("ui")&&m.at("ui").contains("entry");
            if(native||row.value("nativeView",false)){
                requireSkill(user&&selected()!=id,"请先切换界面，再由用户回滚");
                row["nativeView"]=native;row.erase("nativeRevision");
            }
            row["description"]=m.value("description",id);
            row["bytes"]=m.value("instructions","").size()+m.value("tools",json::array()).dump().size();
        }else if(op=="remove"){
            requireSkill(!drafts.contains(id),"discard draft first");
            requireSkill(selected()!=id,"请先切换到其他界面");
            index["removed"][id]=row;
            entries.erase(id);
            persist();
            active.erase(id);
            c.state["widgets"].erase(id);
            if(row.value("isUI",false))c.state["viewsChanged"]=true;
            c.state["temporarySkills"].erase(id);
            return out;
        }else if(selected()==id&&(op=="disable"||op=="unload"||op=="auto"||op=="scope"||(op=="pin"&&arg!="P0"))){
            throw std::runtime_error("请先切换到其他界面，或 /ui reset");
        }else if(op=="pin"){
            requireSkill(arg=="P0"||arg=="P1"||arg=="P2","expected P0/P1/P2");
            row["pin"]=row["priority"]=arg;
        }else if(op=="auto") row.erase("pin");
        else if(op=="scope"){
            requireSkill(arg=="project"||arg=="global","bad scope");
            string scope=arg=="project"?project:"global";
            if(scope!=row.at("scope")){
                for(string key:{"hits","last","lastSlot","uses","recent","idle","reason"})row.erase(key);
                row["scope"]=scope;
                row["since"]=index["sessions"][scope].size();
                if(!row.contains("pin"))row["priority"]="P1";
            }
        }else if(op=="enable"||op=="disable") row["disabled"]=op=="disable";
        else if(op=="lock"||op=="unlock") row["locked"]=op=="lock";
        else if(op=="ui"){
            auto spec=checked(id,row);
            requireSkill(spec.contains("ui"),"此 Skill 不提供界面");
            requireSkill(!row.value("isWidget",false),"状态挂件请使用 load");
            out["preview"]=spec.at("ui");
            if(arg!="select") return out;
            requireSkill(!c.safe,"安全模式下请使用 /ui reset，退出后再选择界面");
            requireSkill(args.value("expected",rev)==rev,"界面版本已变更，请重新预览");
            if(spec.at("ui").contains("entry")){
                requireSkill(user&&c.prepareUi&&args.value("run",false),"运行原生程序仅限全屏，确认信任后输入 /ui run "+id);
                row["nativeRevision"]=rev;
                entries[id]=row;
            }
            choose(id);
            row["isUI"]=true;
            row["priority"]=row["pin"]="P0";
        }else if(op!="load"&&op!="reload"&&op!="unload") throw std::runtime_error("unknown skill action");
    }
    auto old=active;
    auto oldWidgets=c.state.value("widgets",json::object());
    auto previousUi=c.state.value("ui",json::object());
    auto oldId=c.state.value("uiId",""),oldRev=c.state.value("uiRev","");
    try{
        if(op=="disable"||op=="unload"){
            active.erase(id);
            c.state["widgets"].erase(id);
            if(selected()==id) c.state.erase("ui");
        }else if(op=="load"||op=="reload"||op=="apply"||op=="rollback"||op=="ui"){
            requireSkill(!row.value("disabled",false),"disabled");
            if(!c.safe){
                auto start=GetTickCount64();
                load(id,row);
                row["loadMs"]=GetTickCount64()-start;
            }
        }
        entries[id]=row;
        if(temporary){
            row["baseRevision"]=drafts.at(id).at("baseRevision");
            c.state["temporarySkills"][id]=row;
            out["temporary"]=true;
        }else if(op!="load"&&op!="reload"&&op!="unload") persist();
    }catch(...){
        active=old;
        c.state["widgets"]=oldWidgets;
        c.state["ui"]=previousUi;
        c.state["uiId"]=oldId;c.state["uiRev"]=oldRev;
        if(oldId.empty())c.state.erase("uiId");
        if(oldRev.empty())c.state.erase("uiRev");
        throw;
    }
    if(op=="apply"&&!temporary)forget();
    if(row.value("isUI",false))c.state["viewsChanged"]=true;
    if(op=="apply"||op=="rollback"||op=="load"||op=="reload"||op=="unload"||op=="disable"||op=="ui"){
        c.state["automaticSkills"].erase(id);
        c.state["manualSkills"][id]=true;
        if(!temporary)c.state["temporarySkills"].erase(id);
    }
    row.erase("checksums");
    out["entry"]=row;
    out["loaded"]=active.contains(id)||c.state.value("uiId","")==id||c.state["widgets"].contains(id);
    return out;
}
}

static bool seedsReady(const json& index){
    if(!index.value("uiIndexV1",false))return false;
    for(auto& seed:ui::seeds)
        if(!index.at("entries").contains(seed.id)&&
           !(index.contains("removed")&&index.at("removed").contains(seed.id)))return false;
    return true;
}
void installViews(Context& c){
    if(c.safe||c.child||!c.state.value("trusted",false))return;
    // v0.6 indexed UI and ordinary Skills together. Inspect old descriptors
    // once, without running any Skill, before exposing the chooser.
    {
        Registry old(c);
        if(seedsReady(old.index))return;
        if(!old.index.value("uiIndexV1",false)){
            old.lock();
            for(auto& [id,row]:old.index.at("entries").items()){
                if(row.contains("isUI")||row.value("revision","").empty())continue;
                try{
                    auto dir=old.version(id,row.at("revision"));
                    row["isUI"]=fs::exists(dir/"skill.json") &&
                        json::parse(readText(resource(dir,"skill.json"))).contains("ui");
                }catch(const std::exception&){/* Rechecked before activation. */}
            }
            old.index["uiIndexV1"]=true;
            old.persist();
        }
    }
    for(auto& seed:ui::seeds){
        try{
            Registry reg(c);
            auto& index=reg.index;
            if(index.at("entries").contains(seed.id)||
               (index.contains("removed")&&index.at("removed").contains(seed.id)))continue;
            reg.seed=&seed;
            // Ordinary immutable snapshots, tests and git commits. Bootstrap has
            // no executable entry and never overwrites an installed version.
            auto draft=reg.action({{"action","create"},{"id",seed.id}},true);
            if(draft.contains("exists"))continue;
            reg.action({{"action","apply"},{"id",seed.id}},true);
        }catch(const std::exception& e){
            if(c.emit)c.emit(string(seed.id)+" 初始化失败，可使用 /ui reset。"+e.what()+"\n");
        }
    }
}

static json viewList(Context& c,Registry& reg){
    json result={{"selected",c.state.value("uiId","nil-rescue")},{"views",json::array()}};
    if(c.safe||c.child||!c.state.value("trusted",false))return result;
    const auto& rows=reg.index.at("entries");
    auto current=c.state.value("uiId","");
    const auto requested=reg.selected();
    if(rows.contains(current)&&rows.at(current).value("nativeView",false)&&
        rows.at(current).value("nativeRevision","")!=c.state.value("uiRev",""))
        result["selected"]="nil-rescue";
    for(const auto& [id,row]:rows.items()){
        if(!reg.visible(row)||row.value("disabled",false)||
           (!row.value("isUI",false)&&id!=requested))continue;
        if(row.value("isWidget",false)){
            if(c.state["widgets"].contains(id)){
                const auto& m=c.state["widgets"].at(id);
                if(m.at("revision")==row.at("revision"))result["widgets"].push_back(m.at("ui"));
            }
            continue;
        }
        try{
            auto m=reg.checked(id,row);
            if(!m.contains("ui"))continue;
            result["views"].push_back({{"id",id},{"revision",m.at("revision")},{"native",m.at("ui").contains("entry")},
                {"description",row.value("description",id)},{"ui",m.at("ui")}});
        }catch(const std::exception& e){
            result["errors"][id]=e.what();
        }
    }
    return result;
}

json availableViews(Context& c){
    if(c.safe||c.child||!c.state.value("trusted",false))return {{"selected","nil-rescue"},{"views",json::array()}};
    Registry reg(c);
    return viewList(c,reg);
}
string selectView(Context& c,const string& requested,const string& revision,bool run){
    requireSkill(!c.child&&c.state.value("trusted",false),"请先确认项目信任");
    Registry reg(c);
    reg.lock();
    string id=requested;
    if(!run&&revision.empty()&&id=="reset")id="nil-rescue";
    if(!run&&revision.empty()&&id=="back"){
        requireSkill(reg.index.contains("previousUI")&&reg.index["previousUI"].contains(reg.project),"没有上一个界面");
        id=reg.index.at("previousUI").at(reg.project);
    }
    requireSkill(!c.safe||id=="nil-rescue","安全模式仅允许 /ui reset");
    json operation={{"action","ui"},{"id",id},{"revision","select"},{"run",run}};
    if(!revision.empty())operation["expected"]=revision;
    reg.action(operation,true);
    return id;
}

// A crashed revision must not keep restarting at the next launch.
void forgetViewApproval(const fs::path& root,const string& id,const string& revision){
    Context ctx;ctx.root=root;
    Registry reg(ctx);reg.lock();
    auto& rows=reg.index.at("entries");
    if(!rows.contains(id)||rows.at(id).value("nativeRevision","")!=revision)return;
    rows[id].erase("nativeRevision");
    reg.persist();
}

void initSkills(Context& c,json* initialViews){
    if(c.child) return;
    c.state.erase("gradedSession");
    c.state["manualSkills"]=json::object();
    c.state["temporarySkills"]=json::object();
    c.state["activeSkills"]=json::object();
    c.state["widgets"]=json::object();
    c.state["skillCandidates"]=json::object();
    c.state["drafts"]=json::array();
    c.state.erase("ui");c.state.erase("uiId");c.state.erase("uiRev");
    if(c.safe) return;
    Registry registry(c);
    registry.startup(false);
    if(initialViews){
        if(seedsReady(registry.index))*initialViews=viewList(c,registry);
        else{
            installViews(c);
            *initialViews=availableViews(c);
        }
    }
}
json skillCatalog(Context& c){return Registry(c).catalog(true);}
void skillSession(Context& c){
    if(!c.child&&!c.safe&&c.state.value("gradedSession","")!=c.session)Registry(c).session();
}

static SkillText registryText(Context& c,Registry& registry);
json skillTools(Context& c,SkillText* instructions){
    json tools=json::array();
    if(c.child) return tools;
    auto add=[&](string name,string desc,string fields){
        json props=json::object();
        std::istringstream in(fields);
        for(string key;in>>key;){
            if(key=="writePaths"||key=="contextRefs") props[key]={{"type","array"},{"items",{{"type","string"}}}};
            else props[key]={{"type",key=="timeoutMs"||key=="tokenBudget"||key=="waitMs"?"integer":"string"}};
        }
        tools.push_back({{"name",name},{"description",desc},{"input_schema",{{"type","object"},{"properties",props},{"required",{"action"}}}}});
    };
    auto policy=agentPolicy(c);
    if(policy.at("enabled")==true){
        json tests=json::array();
        for(auto& kv:policy.at("tests").items()) tests.push_back(kv.key());
        add("subagent","spawn (task, acceptance, role "+policy.at("roles").dump()+
            "; code needs writePaths, skill needs skillId, test uses testId from "+tests.dump()+
            " or static review), list, status/wait/send/cancel/resume via agentId. Only delegate within user scope.",
            "action role task acceptance cwd writePaths contextRefs skillId testId model effort timeoutMs tokenBudget agentId waitMs message");
    }
    if(c.safe) return tools;
    add("skill","search/list, inspect/load/unload, create/checkout draft (id), validate/test/diff/apply (id, optional revision=candidateId), rollback by revision. Edit returned path using read then edit/write. Inspect and test before apply. Tools update next request.",
        "action query id revision description");
    Registry registry(c);
    registry.overlay();
    if(instructions)*instructions=registryText(c,registry);
    for(auto& [id,m]:c.state["activeSkills"].items()){
        auto& rows=registry.index.at("entries");
        if(!rows.contains(id)||!registry.visible(rows.at(id))||rows.at(id).value("disabled",false)||rows.at(id).at("revision")!=m.at("revision"))continue;
        for(auto& t:m.value("tools",json::array()))
        tools.push_back({{"name",t.at("name")},{"description",t.at("description")},{"input_schema",t.at("inputSchema")}});
    }
    return tools;
}
static SkillText registryText(Context& c,Registry& registry){
    SkillText text;
    size_t directory=0;
    auto& active=c.state["activeSkills"];
    for(auto& [id,row]:registry.index.at("entries").items()){
        if(!registry.visible(row)||row.value("disabled",false)||row.value("isUI",false)) continue;
        if(active.contains(id)){
            if(active.at(id).at("revision")==row.at("revision")&&active.at(id).contains("instructions"))
                text.instructions[id]="\nSkill "+id+"\n"+active.at(id).value("instructions","");
        }
        // A P1 catalogue entry stays stable when its instructions are loaded.
        if(row.at("priority")=="P1"&&directory<4096){
            auto& entry=text.instructions["#"+id];
            entry=clipped("\nSkill "+id+" "+clipped(row.value("description",""),256),4096-directory);
            directory+=entry.size();
        }
    }
    return text;
}
SkillText skillText(Context& c){
    if(c.safe||c.child)return {};
    Registry registry(c);
    registry.overlay();
    return registryText(c,registry);
}
string skillPrompt(Context& c){return skillText(c).full();}
json skillCall(Context& c,const string& name,const json& args){
    requireSkill(!c.child,"child denied");
    if(name=="subagent") return agentCall(c,args,false);
    requireSkill(!c.safe,"safe mode");
    Registry registry(c);
    if(name=="skill") return registry.action(args,false);
    registry.overlay();
    for(auto& [id,m]:c.state["activeSkills"].items()){
        for(auto& t:m.value("tools",json::array())){
            if(t.at("name")!=name) continue;
            auto& row=registry.index.at("entries").at(id);
            auto dir=registry.version(id,row.at("revision"));
            requireSkill(registry.visible(row)&&!row.value("disabled",false)&&registry.checked(id,row)==m,"reload required");
            auto result=invoke(dir,c.cwd,t,args,c.cancel.get());
            if(result.value("ok",true)&&!c.state["temporarySkills"].contains(id)){
                try{registry.session(id);}catch(const std::exception& e){if(c.emit)c.emit(string("Skill statistics: ")+e.what()+"\n");}
            }
            return result;
        }
    }
    throw std::runtime_error("unknown tool "+name);
}

bool skillCommand(Context& c,const string& line){
    std::istringstream in(line);
    auto cmd=nextWord(in);
    if(cmd!="/skills"&&cmd!="/skill"&&cmd!="/agents") return false;
    json result;
    if(cmd=="/agents") result=agentCall(c,agentArgs(in),true);
    else{
        Registry registry(c);
        auto op=nextWord(in);
        if(cmd=="/skill"){
            requireSkill(!c.safe,"safe mode");
            bool temporary=c.state.at("temporarySkills").contains(op);
            if(temporary){
                registry.overlay();
                auto& row=registry.index.at("entries").at(op);
                requireSkill(registry.visible(row)&&!row.value("disabled",false)&&
                    row.at("revision")==c.state.at("temporarySkills").at(op).at("revision"),"temporary skill invalid");
                registry.load(op,row);
            }else Registry(c).action({{"action","load"},{"id",op}},true);
            auto name=nextWord(in);
            auto& m=c.state.at("activeSkills").at(op);
            string text=m.value("instructions","");
            if(!name.empty()){
                auto dir=registry.version(op,registry.index.at("entries").at(op).at("revision"));
                text.clear();
                for(auto& p:m.value("prompts",json::array()))
                    if(p.at("name")==name) text=readText(resource(dir,p.at("file")));
                requireSkill(!text.empty(),"unknown prompt");
                auto pos=text.find("{{args}}");
                if(pos!=string::npos) text.replace(pos,8,tail(in));
            }
            c.emit(text+"\n");
            if(!temporary)registry.session(op);
            return true;
        }
        if(op=="call"){
            auto name=nextWord(in);
            result=skillCall(c,name,json::parse(tail(in)));
        }else{
            if(op=="new") op="create";
            if(op=="edit") op="checkout";
            if(op=="check") op="validate";
            auto id=op=="import"||op=="search"?"":nextWord(in);
            auto arg=tail(in);
            result=registry.action({{"action",op.empty()?"list":op},{"id",id},{"revision",arg},{"path",arg},{"query",arg}},true);
        }
    }
    c.emit(result.dump(2,' ',false,json::error_handler_t::replace)+"\n");
    return true;
}
void shutdownSkills(Context&){stopAgents();}
}


