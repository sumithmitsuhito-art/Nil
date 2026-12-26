#include "nil.hpp"
#include "tui.hpp"
#include "skills.hpp"
#include "workflow.hpp"
#include "auth.hpp"
#include <windows.h>
#include <iostream>
#include <fstream>
#include <mutex>
#include <sstream>
#include <chrono>
#include <vector>

namespace nil {
using std::runtime_error;
static std::atomic_bool cancelled;
static BOOL WINAPI control(DWORD code){
    if(code!=CTRL_C_EVENT&&code!=CTRL_BREAK_EVENT)return FALSE;
    cancelled=true;
    return TRUE;
}
struct Console {
    UINT in=GetConsoleCP(),out=GetConsoleOutputCP();
    HANDLE input=GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode{};
    bool interactive=GetConsoleMode(input,&mode);
    Console(){
        if(in) SetConsoleCP(CP_UTF8);
        if(out) SetConsoleOutputCP(CP_UTF8);
        SetConsoleCtrlHandler(control,TRUE);
    }
    ~Console(){
        SetConsoleCtrlHandler(control,FALSE);
        if(in) SetConsoleCP(in);
        if(out) SetConsoleOutputCP(out);
        if(interactive) SetConsoleMode(input,mode);
    }
    bool read(string& line,bool hidden=false){
        if(!interactive){
            if(hidden)throw runtime_error("/auth 需要交互终端");
            if(!std::getline(std::cin,line))return false;
            // PowerShell can prefix piped commands with a UTF-8 BOM.
            if(line.compare(0,3,"\xef\xbb\xbf")==0)line.erase(0,3);
            return true;
        }
        std::wstring w; wchar_t buf[1024];DWORD n;
        if(hidden){
            if(!SetConsoleMode(input,mode&~(ENABLE_ECHO_INPUT|ENABLE_LINE_INPUT)))throw runtime_error("无法隐藏输入");
            wchar_t ch;
            bool confirmed=false;
            while(ReadConsoleW(input,&ch,1,&n,nullptr)&&n){
                if(ch==27||cancelled)break;
                if(ch==13||ch==10){confirmed=true;break;}
                if(ch==8){if(!w.empty())w.pop_back();}
                else if(ch>=32)w+=ch;
            }
            SetConsoleMode(input,mode);
            std::cout<<"\n";
            if(confirmed)line=fs::path(w).u8string();
            SecureZeroMemory(w.data(),w.size()*sizeof(wchar_t));
            return confirmed;
        }
        while(ReadConsoleW(input,buf,1024,&n,nullptr)&&n){
            w.append(buf,n);
            if(w.back()==L'\n')break;
        }
        if(w.empty()||w.front()==26)return false;
        while(!w.empty()&&(w.back()==L'\r'||w.back()==L'\n'))w.pop_back();
        line=fs::path(w).u8string();
        return !w.empty()||!cancelled;
    }
};
static const char* help=R"(Nil 0.9.4   Windows / DeepSeek Messages
nil [--cwd DIR] [--safe] [--plain] [--trust] [--no-session | --continue | --resume [ID]] [任务]
nil [-p | --json] [--trust] [--cwd DIR] 任务
nil doctor | --storage | --version | --help
--trust 本次信任项目，允许工具与进程按当前用户权限工作。
--plain 使用逐行交互，输入或输出重定向时自动启用。
--safe 使用应急逐行界面，禁用模型工具、委派和 Skill 自动加载。--no-session 不保存对话，文件操作仍生效。
/auth 默认加密保存  /auth temp 仅本次  /auth status 查看来源  /auth clear 清除
/model [ID]  /thinking [档位]  /usage  /cache 查看前缀变化与缓存统计
/models 查看本地模型能力  /models refresh 联网更新 DeepSeek 清单
/child-model [ID|auto]  /child-thinking [档位|auto]  选择后续子任务配置
/budget 查看会话预算  /budget tokens|requests|web 数量  /budget reset|off
/storage 按目录查看本体数据用量
/context 上下文明细  /prompt [full] 指令和工具预览  /rules [reset]  /pwd  /reload  /permissions [trust|revoke]
/session  /new  /resume [ID]  /sessions [搜索词]  /view ID  /name 名称
/tree [节点]  /show 节点  /fork [节点]  /clone  /fork-from ID
/archive ID  /restore ID  /delete ID [confirm]  /export [confirm ]路径.md|路径.jsonl
/compact [重点]  /window [tokens]  /retry
全屏 Ctrl+T 切换思考显示，Ctrl+O 切换工具详情
@ 补全路径，Ctrl+R 搜索输入历史，Ctrl+P 展开或折叠大段粘贴
/skills 管理技能  /skills list  /skill ID  /agents  /jobs  /terminal  /diff  !命令  /quit
/jobs run --background --timeout 秒 -- 命令    /jobs keep|unkeep|attach|logs|status|stop ID
后台完成通知只回发起会话。/resume ID 核对未完成任务，/jobs logs ID 查看输出。
/ui 预览主界面  /ui list  /ui ID  /ui back  /ui reset   F6 热切换   F12 应急视图
/ui run ID  明确授权并运行受信任的原生界面（本机可执行程序，可见普通屏幕内容）
)";
static void fresh(Context& c){
    using namespace std::chrono;
    c.session=std::to_string(duration_cast<microseconds>(system_clock::now().time_since_epoch()).count())+"-"+std::to_string(GetCurrentProcessId());
    c.state["tokens"]=0;
}
static void trust(Context& c,bool allow){
    auto file=c.root/"data/config/trust.json";
    json grant=json::object();
    if(fs::exists(file))std::ifstream(file)>>grant;
    grant[c.state.at("project").get<string>()]=allow;
    if(!(std::ofstream(file)<<grant.dump(2)))throw runtime_error("信任设置写入失败");
}
static void openSession(Context& c,string id){
    auto next=c;
    next.session=id;
    bool other=false;
    for(auto& item:sessions(c))if(item["id"]==id){
        if(item["archived"]==true)throw runtime_error("请先 /restore "+id);
        if(item["cwd"]!=c.cwd.u8string())throw runtime_error("当前 "+c.cwd.u8string()+"，会话目录不同，可 /view ID、/fork-from ID，或 --cwd "+item["cwd"].get<string>());
        other=true;
    }
    if(!other)throw runtime_error("找不到会话");
    activate(next);c=std::move(next);
}

static void refreshViews(Context& c,Tui* screen,bool force=false){
    if(!screen||c.safe||!c.state.value("trusted",false))return;
    auto data=availableViews(c);
    screen->views(data,force);
    if(data.contains("errors"))c.emit("部分界面版本未通过校验，请在 /skills 中回滚。\n");
}
static void manageSkills(Context& c,Tui& screen){
    string command,feedback;
    screen.busy(false);
    while(true){
        auto items=skillCatalog(c);
        items["session"]=c.session;
        items["cwd"]=c.cwd.u8string();
        items["project"]=c.state.at("project");
        if(!screen.skills(items,command,feedback))return;
        feedback.clear();
        // Keep editor contents out of the transcript and input history.
        auto emit=std::exchange(c.emit,[&](string s){feedback+=s;});
        try{
            if(command.rfind("/skills ",0)!=0||!skillCommand(c,command))
                throw runtime_error("无效 Skill 操作");
        }catch(const std::exception& e){feedback=e.what();}
        c.emit=std::move(emit);
        refreshViews(c,&screen,command.rfind("/skills ui ",0)==0);
        feedback=redact(feedback,c.key);
        command.clear();
    }
}
int cli(int argc,wchar_t** argv){
    Context c;
    wchar_t exe[32768];auto n=GetModuleFileNameW(nullptr,exe,32768);
    if(!n||n==32768)throw runtime_error("无法获取本体路径");
    c.root=fs::canonical(exe).parent_path();
    if(argc==3&&std::wstring(argv[1])==L"--nil-watch")return watchJob(fs::path(argv[2]).u8string());
    Console console;
    c.cancel=std::shared_ptr<std::atomic_bool>(&cancelled,[](auto*){});
    c.cwd=fs::current_path();
    c.model="deepseek-v4-pro";c.thinking="high";
    bool plain=false,single=false,events=false,doctor=false,remember=false,resume=false,latest=false,temp=false;
    string first,id;
    for(int i=1;i<argc;++i){
        string a=fs::path(argv[i]).u8string();
        if(a=="--storage"&&argc==2){
            std::cout<<storageReport(c);return 0;
        }
        if(a=="--help"||a=="--version"){
            std::cout<<(a=="--help"?help:"Nil 0.9.4\n")<<(c.root/"data").u8string()<<"\n";return 0;
        }else if(a=="--cwd"&&i+1<argc)c.cwd=argv[++i];
        else if(a=="--plain")plain=true;
        else if(a=="--safe")c.safe=true;
        else if(a=="--trust")remember=true;
        else if(a=="--no-session")temp=true;
        else if(a=="--continue")latest=true;
        else if(a=="--resume"){
            resume=true;
            if(i+1<argc&&argv[i+1][0]!=L'-')id=fs::path(argv[++i]).u8string();
        }else if(a=="-p")single=true;
        else if(a=="--json")events=true;
        else if(a=="doctor"&&argc==2)doctor=true;
        else if(a.empty()||a.front()=='-'||!first.empty()){std::cerr<<help;return 2;}
        else first=a;
    }
    if((single&&events)||((single||events)&&first.empty())||(int(temp)+resume+latest>1)||!fs::is_directory(c.cwd)){
        std::cerr<<"参数或工作目录无效\n";return 2;
    }
    single|=events;
    c.cwd=fs::canonical(c.cwd);
    if(authPrefix(first)){std::cerr<<"/auth 仅支持交互命令，请勿附带密钥。\n";return 2;}
    initData();
    if(doctor){
        auto git=process(c.root,{"git","--version"}),bash=process(c.root,{"bash","--version"});
        std::cout<<"Nil "<<c.root.u8string()<<"\ncwd "<<c.cwd.u8string()<<"\ndata 可写 / UTF-8\n"<<git.out<<git.err<<bash.out<<bash.err;
        return git.code||bash.code;
    }
    if(auto key=_wgetenv(L"DEEPSEEK_API_KEY"))c.key=fs::path(key).u8string();
    _wputenv_s(L"DEEPSEEK_API_KEY",L"");
    auth::Access credentials{c.root};
    auto warning=credentials.start(c.key);
    auto project=projectRoot(c.cwd).u8string();
    c.state["boundRoot"]=c.state["project"]=project;c.state["temporary"]=temp;
    auto file=c.root/"data/config/trust.json";
    json grants=json::object();
    if(fs::exists(file))std::ifstream(file)>>grants;
    bool trusted=remember||grants.value(project,false);
    std::unique_ptr<Tui> screen;
    DWORD outMode{};
    bool terminal=!single&&console.interactive&&GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE),&outMode);
    if(terminal&&!plain&&!c.safe){
        screen=std::make_unique<Tui>([]{cancelled=true;});
        if(!screen->active())screen.reset();
    }
    if(screen){
        screen->sources(pathSource(c.cwd,fs::u8path(project),c.root),[snapshot=c]{return projectInputs(snapshot);},rememberInput);
        c.display=[&](const string& s,const string& role){screen->write(s,role);};
        c.streamText=[&](const string& s,const string& role){screen->stream(s,role);};
        c.progress=[&](string status){
            string info=usageFooter(c);
            if(temp)info+=" · 临时";
            if(c.safe)info+=" · safe";
            if(c.key.empty())info+=" · /auth";
            TuiStatus view{c.cwd.u8string(),c.model,c.thinking,status,info,trusted,
                            c.state.value("ui",json::object()).value("prompt",""),c.session};
            for(auto& id:modelOptions(c))view.models.push_back(fs::u8path(id).wstring());
            for(auto& level:effortOptions(c))view.efforts.push_back(fs::u8path(level).wstring());
            view.childModel=c.childModel;view.childEffort=c.childEffort;
            for(auto& level:effortOptions(c,true))view.childEfforts.push_back(fs::u8path(level).wstring());
            screen->update(view);
        };
        c.progress("");
    }
    auto ask=[&](const string& prompt,string& line,bool hidden=false){
        if(screen){screen->write(prompt+"\n");return screen->read(line,hidden,true);}
        std::cout<<prompt<<std::flush;
        return console.read(line,hidden);
    };
    if(!trusted&&!grants.contains(project)&&console.interactive&&!single){
        string s;if(!ask("项目 "+project+"\n信任后将加载项目规则、Skill，允许按当前用户权限执行命令，任务上下文会发送到 DeepSeek。\n[y] 记住信任 / [n] 记住跳过 / [q] 退出 / 回车仅本次跳过 > ",s)||s=="q")return 3;
        if(s=="y"||s=="n")trust(c,trusted=s=="y");
    }
    if(!trusted&&single){std::cerr<<"需要项目授权 --trust\n";return 3;}
    c.state["trusted"]=trusted;
    std::mutex output;
    if(events)c.display=[&](const string& text,const string& role){
        std::lock_guard guard(output);
        std::cout<<json{{"event","output"},{"role",role},{"text",text}}.dump(-1,' ',false,json::error_handler_t::replace)<<"\n"<<std::flush;
    };
    c.emit=[&](string s){
        std::lock_guard guard(output);
        for(char& ch:s)if((unsigned char)ch<32&&ch!='\n'&&ch!='\r'&&ch!='\t')ch='?';
        if(events)std::cout<<json{{"event","output"},{"text",s}}.dump(-1,' ',false,json::error_handler_t::replace)<<"\n"<<std::flush;
        else if(screen)screen->write(s);
        else if(!single)std::cout<<s<<std::flush;
    };
    if(!warning.empty()){
        if(screen)c.emit(warning);
        else std::cerr<<warning;
    }
    loadModels(c);
    fresh(c);
    if(latest||resume){
        auto list=sessions(c);
        if(latest)for(auto& item:list)if(!item.at("archived").get<bool>()&&!item.at("busy").get<bool>()&&item.at("cwd")==c.cwd.u8string()){id=item.at("id");break;}
        if(id.empty()){
            if(screen)c.emit(list.dump(2)+"\n");
            else std::cerr<<list.dump(2)<<"\n";
            if(single||!console.interactive)return 3;
            if(!ask("ID（回车新建）> ",id))return 3;
        }
        if(!id.empty())openSession(c,id);
    }
    struct Cleanup {Context& c;~Cleanup(){if(c.state.value("trusted",false))shutdownSkills(c);}} cleanup{c};
    c.checkUi=Tui::trial;
    if(screen){
        screen->onViewFailure([root=c.root](const string& id,const string& rev){
            forgetViewApproval(root,id,rev);
        });
        c.prepareUi=[&](const fs::path& path,const json& m){
            screen->prepare(launchView(path),m);
        };
    }
    auto initialize=[&]{
        initRuntime(c);
        if(!trusted)return;
        if(!single&&!c.safe&&screen){
            json initial;
            initSkills(c,&initial);
            screen->views(initial,true);
            if(initial.contains("errors"))c.emit("部分界面版本未通过校验，请在 /skills 中回滚。\n");
        }else initSkills(c);
    };
    initialize();
    if(!id.empty())restoreReport(c);
    if(!single)reportKeptJobs(c);
    auto ui=c.state.value("ui",json::object());
    if(screen){
        string greeting=ui.value("greeting","");
        if(!greeting.empty()&&greeting!="Nil  /help")c.emit(greeting+"\n");
        if(!trusted)c.emit("项目未信任，工具已禁用。/permissions trust 可授权。\n");
        if(c.key.empty())c.emit("输入 /auth 加密保存 DeepSeek API Key，或 /auth temp 仅本次使用。\n");
    }else if(!single)c.emit(ui.value("greeting","Nil")+" · "+c.cwd.u8string()+" · "+c.model+
        (trusted?"":" · 未信任 /permissions trust")+(temp?" · 不保存会话":"")+(c.key.empty()?" · /auth 输入密钥":"")+" · /help\n");
    for(;;){
        cancelled=false;
        string line;
        bool task=!first.empty();
        if(c.progress)c.progress("");
        if(task){
            line=std::exchange(first,string{});
            if(screen)screen->write(line+"\n","user");
        }else if(screen){
            std::function<bool()> poll;
            if(pendingJobs(c))poll=[&]{return deliverJobs(c);};
            if(!screen->read(line,false,false,std::move(poll)))break;
        }
        else{
            c.emit(c.state.value("ui",json::object()).value("prompt","> "));
            if(!console.read(line))break;
        }
        if(line.empty())continue;
        if(authPrefix(line)&&(line.rfind("/auth",0)!=0||(line.size()>5&&line[5]!=' '))){
            c.emit("请单独输入 /auth，不要附带密钥。\n");continue;
        }
        try{
            if(screen){screen->busy(true);c.progress("处理中");}
            if(trusted)deliver(c);
            if(!task&&(line[0]=='/'||line[0]=='!')){
                auto space=line.find(' ');
                auto cmd=line.substr(0,space),arg=space==string::npos?"":line.substr(space+1);
                if(cmd=="/quit"||cmd=="/exit")break;
                if(cmd=="/help")c.emit(help);
                else if(cmd=="/storage")c.emit(storageReport(c));
                else if(cmd=="/auth"){
                    if(arg=="clear")c.emit(credentials.clear(c.key));
                    else if(arg=="status")c.emit(credentials.status());
                    else if(arg.empty()||arg=="temp"){
                        if(!terminal){std::cerr<<"密钥输入需要交互终端。\n";return 3;}
                        string key;
                        if(!ask(arg.empty()?"DeepSeek API Key（当前 Windows 用户加密保存）> ":"DeepSeek API Key（仅本次）> ",key,true)||key.empty())continue;
                        c.emit(credentials.set(c.key,std::move(key),arg.empty()));
                    }
                    else throw runtime_error("请单独输入 /auth，不要附带密钥。");
                }else if(cmd=="/models")modelsCommand(c,arg);
                else if(cmd=="/model"||cmd=="/thinking"||cmd=="/child-model"||cmd=="/child-thinking"){
                    bool child=cmd.rfind("/child-",0)==0;
                    bool model=cmd=="/model"||cmd=="/child-model";
                    auto& field=child?(model?c.childModel:c.childEffort):(model?c.model:c.thinking);
                    if(arg.empty()&&terminal&&!screen){
                        auto options=model?modelOptions(c):effortOptions(c,child);
                        if(child&&model)options.insert(options.begin(),"auto");
                        string menu="当前 "+field+"\n";
                        for(size_t i=0;i<options.size();++i)
                            menu+=std::to_string(i+1)+". "+options[i]+(options[i]==field?" ✓\n":"\n");
                        string choice;
                        if(!ask(menu+"输入编号，回车保留当前设置 > ",choice))break;
                        if(!choice.empty()){
                            if(choice.size()>3||choice.find_first_not_of("0123456789")!=string::npos||
                               std::stoi(choice)<1||size_t(std::stoi(choice))>options.size())
                                throw runtime_error("编号无效，已保留当前设置");
                            arg=options[std::stoi(choice)-1];
                        }
                    }
                    auto levels=effortOptions(c,child);
                    if(!model&&!arg.empty()&&std::find(levels.begin(),levels.end(),arg)==levels.end())
                        throw runtime_error("当前模型可选档位 "+json(levels).dump());
                    if(model&&!arg.empty()&&(arg.size()>96||arg.rfind("sk-",0)==0||
                        arg.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")!=string::npos))
                        throw runtime_error("模型 ID 无效");
                    if(!arg.empty()){field=arg;conversationCommand(c,cmd,arg);}
                    c.emit(field+"\n");
                    levels=effortOptions(c,child);
                    if(std::find(levels.begin(),levels.end(),child?c.childEffort:c.thinking)==levels.end())
                        c.emit(child?"请用 /child-thinking 重新选择档位。\n":"请用 /thinking 重新选择档位。\n");
                }else if(cmd=="/permissions"){
                    if(arg=="trust"||arg=="revoke"){
                        trust(c,arg=="trust");
                        if(arg=="revoke"){c.emit("授权已撤销，退出当前会话\n");break;}
                        if(!trusted){c.state["trusted"]=true;trusted=true;initialize();}
                    }
                    c.emit(project+(trusted?" 已信任\n":" 未信任\n"));
                }else if(cmd=="/new"||cmd=="/resume"||cmd=="/clone"||cmd=="/fork"||cmd=="/fork-from"){
                    if(cmd=="/resume"&&arg.empty()){c.emit(sessions(c).dump(2)+"\n");continue;}
                    if(temp&&(cmd=="/resume"||cmd=="/fork-from"))throw runtime_error("临时会话不支持恢复");
                    auto next=c;
                    next.state={{"project",project},{"boundRoot",project},{"temporary",temp},{"trusted",trusted}};
                    if(c.state.contains("agentPolicies"))next.state["agentPolicies"]=c.state["agentPolicies"];
                    fresh(next);
                    next.childModel=next.childEffort="auto";
                    if(cmd=="/resume")openSession(next,arg);
                    else if(cmd!="/new")duplicate(c,cmd=="/fork-from"?arg:c.session,next.session,cmd=="/fork"?arg:"");
                    c=std::move(next);
                    activate(c);
                    initialize();
                    restoreReport(c);
                    c.emit(c.session+"\n");
                }else if(cmd=="/tree"||cmd=="/context"||cmd=="/prompt"||cmd=="/compact"||cmd=="/name"||
                         cmd=="/sessions"||cmd=="/view"||cmd=="/archive"||cmd=="/restore"||cmd=="/delete"||
                         cmd=="/window"||cmd=="/export"||cmd=="/show"||cmd=="/usage"||cmd=="/cache"||
                         cmd=="/budget"||cmd=="/session")
                    conversationCommand(c,cmd,arg);
                else if(cmd=="/retry")line.clear();
                else if(cmd=="/ui"){
                    if(!trusted)throw runtime_error("请先检查 /permissions");
                    if(!screen&&!c.safe)installViews(c);
                    if(arg.empty()||arg=="list"){
                        auto list=availableViews(c);
                        for(auto& entry:list.at("views"))entry.erase("ui");
                        c.emit(list.dump(2)+"\n");
                    }else{
                        std::istringstream args(arg);
                        auto name=nextWord(args);
                        bool run=name=="run";
                        if(run)name=nextWord(args);
                        auto expected=nextWord(args);
                        if(name.empty()||!nextWord(args).empty())throw runtime_error("/ui ID | run ID | back | reset");
                        auto selected=selectView(c,name,expected,run);
                        refreshViews(c,screen.get(),true);
                        c.emit("当前界面 "+selected+"\n");
                    }
                }
                else if(cmd=="/skills"&&arg.empty()&&screen){
                    if(!trusted)throw runtime_error("项目未信任，使用 /permissions trust 后可管理 Skill");
                    manageSkills(c,*screen);
                }
                else if(trusted&&line.front()=='!'){
                    if(c.progress)c.progress("执行 bash");
                    runtimeCommand(c,line);
                }
                else if(!trusted||(!runtimeCommand(c,line)&&!skillCommand(c,line)))throw runtime_error("命令不可用，请检查 /permissions 和 /help");
                else if(cmd=="/skills"||cmd=="/reload")refreshViews(c,screen.get(),cmd=="/reload"||arg.rfind("ui ",0)==0);
                if(cmd!="/retry")continue;
            }
            auto answer=runAgent(c,line);
            if(!single&&screen&&c.state.value("viewsChanged",false)){
                refreshViews(c,screen.get());
                c.state.erase("viewsChanged");
            }
            if(events)std::cout<<json{{"event","done"},{"answer",answer},{"session",c.session},
                {"meter",c.state.value("meter",json::object())}}.dump()<<"\n";
            else if(single)std::cout<<answer<<"\n";
            else if(!screen)c.emit("\n");
            if(single)return 0;
        }catch(const std::exception& e){
            if(screen)screen->write((cancelled?string("已中止"):redact(e.what(),c.key))+"\n","error");
            else std::cerr<<redact(e.what(),c.key)<<"\n";
            if(single)return cancelled?130:(c.key.empty()?3:1);
        }
    }
    return 0;
}
}
int wmain(int argc,wchar_t** argv){
    try{return nil::cli(argc,argv);}
    catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
