#include "skills.hpp"
#include <windows.h>
#include <fstream>
#include <set>
#include <regex>
namespace nil {
namespace {
using Path=fs::path;
string readText(const Path& p){
    requireSkill(fs::file_size(p)<=4194304,"file too large");
    std::ifstream f(p,std::ios::binary);
    requireSkill(bool(f),"cannot read "+p.u8string());
    return {std::istreambuf_iterator<char>(f),{}};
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
void scan(const Path& dir,const Path& dest={}){
    noLink(dir);
    for(auto& e:fs::recursive_directory_iterator(dir)){
        noLink(e.path());
        requireSkill(_wcsicmp(e.path().filename().c_str(),L".git")!=0,"import without .git");
        if(e.is_directory()) continue;
        requireSkill(e.is_regular_file()&&fs::hard_link_count(e.path())==1,"unexpected link");
        if(!dest.empty()){
            auto p=dest/e.path().lexically_relative(dir);
            fs::create_directories(p.parent_path());
            fs::copy_file(e.path(),p);
        }
    }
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
json manifest(const Path& dir,const string& id){
    auto md=readText(resource(dir,"SKILL.md"));
    requireSkill(md.rfind("# "+id+"\n",0)==0||md.rfind("# "+id+"\r\n",0)==0||
        (md.rfind("---",0)==0&&md.find("name: "+id+"\n")!=string::npos),"expected # "+id+" in SKILL.md");
    json m={{"schemaVersion",1},{"id",id}};
    if(fs::exists(dir/"skill.json")) m=json::parse(readText(resource(dir,"skill.json")));
    requireSkill(m.at("id")==id&&m.at("schemaVersion")==1,"id/version mismatch");
    for(string dep:m.value("requires",json::array()))
        requireSkill(dep=="bash"||dep=="git","unsupported dependency "+dep);
    std::set<string> names={"read","write","edit","bash","websearch","webfetch","web_search","web_fetch","search","fetch","skill","subagent"};
    for(auto& t:m.value("tools",json::array())){
        string name=t.at("name");
        validName(name);
        requireSkill(names.insert(name).second&&!t.at("description").get<string>().empty(),"duplicate or missing description");
        auto& schema=t.at("inputSchema");
        requireSkill(schema.at("type")=="object"&&schema.at("properties").is_object()&&schema.at("additionalProperties")==false,"need strict object inputSchema");
        auto ext=resource(dir,t.at("entry")).extension();
        int timeout=t.value("timeoutMs",10000);
        requireSkill((ext==".sh"||ext==".exe")&&timeout>0&&timeout<=300000,"bad entry or timeout");
    }
    for(auto& p:m.value("prompts",json::array())){
        validName(p.at("name"));
        requireSkill(names.insert(p.at("name")).second,"duplicate name");
        resource(dir,p.at("file"));
    }
    if(m.contains("ui")){
        for(string key:{"prompt","greeting"}){
            string value=m.at("ui").at(key);
            requireSkill(!value.empty()&&value.size()<256&&value.find_first_of("\x1b\r\n")==string::npos,"invalid ui");
        }
    }else m["instructions"]=md;
    return m;
}
json invoke(const Path& dir,const Path& cwd,const json& t,const json& input){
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
    auto r=process(cwd,cmd,input.dump()+"\n",t.value("timeoutMs",10000));
    requireSkill(!r.code,"tool exit "+std::to_string(r.code)+" "+r.err);
    auto output=json::parse(r.out);
    requireSkill(output.is_object(),"object response required");
    return output;
}
int test(const Path& dir,const json& m){
    int count=0;
    for(auto& t:m.value("tools",json::array())){
        bool good=false,bad=false;
        for(auto& x:t.at("tests")){
            auto& input=x.at("input");
            if(x.value("error",false)){
                try{bad=invoke(dir,dir,t,input).value("ok",true)==false;}
                catch(const std::exception&){bad=true;}
                requireSkill(bad,"expected failure");
            }else{
                requireSkill(invoke(dir,dir,t,input)==x.at("output"),"sample mismatch");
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
    HANDLE handle=INVALID_HANDLE_VALUE;
    Registry(Context& ctx):c(ctx),data(c.root/"data"),file(data/"skills/index.json"),
        project(c.state.value("project",c.cwd.u8string())){
        fs::create_directories(file.parent_path());
        noLink(data);
        noLink(file.parent_path());
        if(fs::exists(file)) index=json::parse(readText(file));
        else index={{"entries",json::object()},{"ui","nil-default"}};
    }
    ~Registry(){if(handle!=INVALID_HANDLE_VALUE) CloseHandle(handle);}
    void lock(){
        handle=CreateFileW((data/"skills/index.lock").c_str(),GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,0,nullptr);
        requireSkill(handle!=INVALID_HANDLE_VALUE,"registry busy");
        if(fs::exists(file)) index=json::parse(readText(file));
    }
    void persist(){
        auto tmp=data/"skills/index.tmp";
        save(tmp,index.dump(2));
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
    void load(const string& id,json& row){
        auto m=manifest(version(id,row.at("revision")),id);
        for(auto& t:m.value("tools",json::array()))
            for(auto& [other,active]:c.state["activeSkills"].items())
                if(other!=id) for(auto& prev:active.value("tools",json::array()))
                    requireSkill(prev.at("name")!=t.at("name"),"name in use");
        c.state["activeSkills"][id]=m;
        if(index.at("ui")==id&&m.contains("ui")) c.state["ui"]=m.at("ui");
    }
    void used(const string& id){
        lock();
        auto& r=index.at("entries").at(id);
        if(r.value("last","")==c.session) return;
        r["last"]=c.session;
        r["uses"]=r.value("uses",0)+1;
        if(!r.contains("pin")) r["priority"]=r.at("uses")>=3?"P0":"P1";
        persist();
    }
    json action(json args,bool user);
};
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
    if(op=="list"||op=="search"){
        json results=json::object();
        for(auto& [key,row]:index.at("entries").items()){
            if(!visible(row)||(!user&&row.value("disabled",false))) continue;
            if((key+" "+row.value("description","")).find(args.value("query",""))==string::npos) continue;
            results[key]=row;
            results[key].erase("history");
            results[key]["loaded"]=active.contains(key);
        }
        return {{"ok",true},{"skills",results},{"ui",index.at("ui")}};
    }
    if(!user){
        static std::set<string> allowed={"inspect","load","unload","create","checkout","validate","test","diff","apply","reload","rollback"};
        requireSkill(allowed.count(op),"user action required");
    }
    if(op=="settings"){
        lock();
        if(!id.empty()){
            requireSkill(id=="create"||id=="update"||id=="persist","expected create/update/persist");
            requireSkill(arg=="on"||arg=="off","expected on/off");
            index[id]=arg=="on";
            persist();
        }
        return index;
    }
    Path source;
    if(op=="import"){
        source=fs::canonical(c.cwd/fs::u8path(args.at("path").get<string>()));
        id=source.filename().u8string();
        if(fs::exists(source/"skill.json")) id=json::parse(readText(resource(source,"skill.json"))).at("id");
    }
    validName(id);
    lock();
    auto& entries=index.at("entries");
    if(entries.contains(id)) requireSkill(visible(entries.at(id)),"id in another scope");
    auto row=entries.value(id,json{{"scope",project},{"priority","P1"},{"revision",""},{"history",json::array()}});
    if(!user) requireSkill(!row.value("disabled",false),"disabled");
    string rev=row.at("revision");
    auto repo=data/"skills"/id;
    auto draft=data/"drafts"/id;
    json out={{"ok",true},{"id",id}};
    if(op=="create"||op=="checkout"||op=="import"){
        requireSkill(op!="create"||rev.empty(),"id exists");
        requireSkill(user||!rev.empty()||index.value("create",true),"automatic creation disabled");
        requireSkill(!drafts.contains(id),"pending draft, inspect first");
        fs::create_directories(repo);
        noLink(repo);
        if(!fs::exists(repo/".git")){
            auto init=process(repo,{"git","init","-q","."});
            requireSkill(!init.code,init.err);
        }
        draft/=std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64());
        if(!source.empty()){
            for(Path p=data;!p.empty();p=p.parent_path()){
                requireSkill(!fs::equivalent(p,source),"cannot import parent of Nil data");
                if(p==p.root_path()) break;
            }
        }
        requireSkill(fs::create_directories(draft),"draft exists");
        if(!source.empty()) scan(source,draft);
        else if(!rev.empty()) scan(version(id,rev),draft);
        else{
            save(draft/"SKILL.md","# "+id+"\n\n"+args.value("description","Describe usage here.")+"\n");
            if(arg=="ui") save(draft/"skill.json",json{{"id",id},{"schemaVersion",1},
                {"ui",{{"prompt",id+"> "},{"greeting",id}}}}.dump(2));
        }
        out["baseRevision"]=rev;
        out["path"]=draft.u8string();
        drafts[id]=out;
        c.state["drafts"].push_back(draft.u8string());
        return out;
    }
    if(op=="inspect"||op=="history"){
        out["entry"]=row;
        if(drafts.contains(id)) out["draft"]=drafts.at(id);
        if(!rev.empty()&&op=="inspect") out["manifest"]=manifest(version(id,rev),id);
        return out;
    }
    if(op=="discard"){
        drafts.erase(id);
        return out;
    }
    if(op=="validate"||op=="test"||op=="diff"||op=="apply"){
        auto& info=drafts.at(id);
        draft=fs::u8path(info.at("path").get<string>());
        requireSkill(!busyPath(c,draft),"agent writing draft");
        scan(draft);
        auto m=manifest(draft,id);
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
        if(op=="test"){
            out["passed"]=test(draft,m);
            return out;
        }
        requireSkill(info.at("baseRevision")==rev,"stale draft");
        requireSkill(user||(!row.value("locked",false)&&index.value("persist",true)&&(rev.empty()||index.value("update",true))),"draft only");
        git(repo,draft,{"add","-Af","."});
        string tree=git(repo,draft,{"write-tree"});
        out["passed"]=test(draft,m);
        scan(draft);
        git(repo,draft,{"add","-Af","."});
        requireSkill(tree==git(repo,draft,{"write-tree"}),"draft changed during test");
        std::vector<string> commit={"commit-tree",tree,"-m",id+(user?" user":" agent")+" validated samples="+out.at("passed").dump()};
        if(!rev.empty()) commit.insert(commit.end(),{"-p",rev});
        rev=git(repo,draft,commit);
        git(repo,draft,{"update-ref","refs/heads/version-"+rev,rev});
        auto dest=version(id,rev);
        if(!fs::exists(dest)) scan(draft,dest);
        row["revision"]=rev;
        row["history"].push_back(rev);
        row["description"]=m.value("description",id);
    }else{
        requireSkill(!rev.empty(),"unknown skill");
        if(op=="rollback"){
            requireSkill(user||(!row.value("locked",false)&&index.value("update",true)),"locked");
            auto& history=row.at("history");
            requireSkill(std::find(history.begin(),history.end(),arg)!=history.end(),"unknown revision");
            row["revision"]=arg;
        }else if(op=="pin"){
            requireSkill(arg=="P0"||arg=="P1"||arg=="P2","expected P0/P1/P2");
            row["pin"]=row["priority"]=arg;
        }else if(op=="auto") row.erase("pin");
        else if(op=="scope"){
            requireSkill(arg=="project"||arg=="global","bad scope");
            row["scope"]=arg=="project"?project:"global";
        }else if(op=="enable"||op=="disable") row["disabled"]=op=="disable";
        else if(op=="lock"||op=="unlock") row["locked"]=op=="lock";
        else if(op=="ui"){
            out["preview"]=manifest(version(id,rev),id).at("ui");
            if(arg!="select") return out;
            index["ui"]=id;
            row["priority"]=row["pin"]="P0";
        }else if(op!="load"&&op!="reload"&&op!="unload") throw std::runtime_error("unknown skill action");
    }
    auto old=active;
    auto ui=c.state.value("ui",json::object());
    try{
        if(op=="disable"||op=="unload"){
            active.erase(id);
            if(index.at("ui")==id) c.state.erase("ui");
        }else if(op=="load"||op=="reload"||op=="apply"||op=="rollback"||op=="ui"){
            requireSkill(!row.value("disabled",false),"disabled");
            if(!c.safe) load(id,row);
        }
        entries[id]=row;
        if(op!="load"&&op!="reload"&&op!="unload") persist();
    }catch(...){
        active=old;
        c.state["ui"]=ui;
        throw;
    }
    if(op=="apply") drafts.erase(id);
    out["entry"]=row;
    out["loaded"]=active.contains(id);
    return out;
}
}

void initSkills(Context& c){
    if(c.child) return;
    Registry registry(c);
    c.state["activeSkills"]=json::object();
    c.state["skillCandidates"]=json::object();
    c.state["drafts"]=json::array();
    c.state.erase("ui");
    if(c.safe) return;
    if(registry.index.at("ui")=="nil-default")
        c.state["ui"]={{"prompt","nil> "},{"greeting","Nil  /help"}};
    for(auto& [id,row]:registry.index.at("entries").items()){
        if(!registry.visible(row)||row.value("disabled",false)||row.at("priority")!="P0") continue;
        try{registry.load(id,row);}
        catch(const std::exception& e){c.emit(id+" "+e.what()+"\n");}
    }
}

json skillTools(Context& c){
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
    add("skill","search/list, inspect/load/unload, create/checkout draft, validate/test/diff/apply, rollback by revision. Use id. Inspect and test before apply. Tools update next request.",
        "action query id revision description");
    for(auto& m:c.state["activeSkills"]) for(auto& t:m.value("tools",json::array()))
        tools.push_back({{"name",t.at("name")},{"description",t.at("description")},{"input_schema",t.at("inputSchema")}});
    return tools;
}
string skillPrompt(Context& c){
    if(c.safe||c.child) return {};
    Registry registry(c);
    string prompt;
    auto& active=c.state["activeSkills"];
    for(auto& [id,row]:registry.index.at("entries").items()){
        if(!registry.visible(row)||row.value("disabled",false)) continue;
        if(active.contains(id)){
            if(active.at(id).contains("instructions")) prompt+="\n"+active.at(id).value("instructions","");
        }else if(row.at("priority")=="P1") prompt+="\nSkill "+id+" "+row.value("description","");
    }
    return prompt;
}
json skillCall(Context& c,const string& name,const json& args){
    requireSkill(!c.child,"child denied");
    if(name=="subagent") return agentCall(c,args,false);
    requireSkill(!c.safe,"safe mode");
    Registry registry(c);
    if(name=="skill") return registry.action(args,false);
    for(auto& [id,m]:c.state["activeSkills"].items()){
        for(auto& t:m.value("tools",json::array())){
            if(t.at("name")!=name) continue;
            auto& row=registry.index.at("entries").at(id);
            auto dir=registry.version(id,row.at("revision"));
            requireSkill(registry.visible(row)&&!row.value("disabled",false)&&manifest(dir,id)==m,"reload required");
            auto result=invoke(dir,c.cwd,t,args);
            if(result.value("ok",true)) registry.used(id);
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
            Registry(c).action({{"action","load"},{"id",op}},true);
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
            registry.used(op);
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


