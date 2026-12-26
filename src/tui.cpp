#include "tui.hpp"
#include "ui_spec.hpp"
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cwctype>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace nil {
namespace screen {
using W=std::wstring;
using std::string;
using std::vector;
using std::min;
using std::max;
using std::to_wstring;
W wide(const string& s){
    int n=MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),nullptr,0);
    W w(n,0);
    if(n)MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),w.data(),n);
    for(auto& ch:w)if((ch<32&&ch!=10&&ch!=13&&ch!=9)||(ch>=127&&ch<=159)||
        (ch>=0x202a&&ch<=0x202e)||(ch>=0x2066&&ch<=0x2069))ch=L'�';
    return w;
}
string utf(const W& w){
    int n=WideCharToMultiByte(CP_UTF8,0,w.data(),int(w.size()),nullptr,0,nullptr,nullptr);
    string s(n,0);
    if(n)WideCharToMultiByte(CP_UTF8,0,w.data(),int(w.size()),s.data(),n,nullptr,nullptr);
    return s;
}

// Group combining marks, surrogate pairs and joined emoji when wrapping or editing.
unsigned point(const W& w,int i){
    unsigned a=w[i];
    if(a>=0xd800&&a<0xdc00&&i+1<int(w.size())&&(w[i+1]&0xfc00)==0xdc00)
        return ((a-0xd800)<<10)+w[i+1]-0xdc00+65536;
    return a;
}
bool mark(unsigned c){
    if(c<0x300||c>=0x4e00&&c<=0x9fff)return false;
    if(c>=0x1f3fb&&c<=0x1f3ff||c==0xfe0f||c==0xfe0e)return true;
    WORD type=0;
    wchar_t a=wchar_t(c);
    return c<65536&&GetStringTypeW(CT_CTYPE3,&a,1,&type)&&(type&(C3_NONSPACING|C3_DIACRITIC|C3_VOWELMARK));
}
bool flag(unsigned c){return c>=0x1f1e6&&c<=0x1f1ff;}
int next(const W& w,int i){
    if(i>=int(w.size()))return int(w.size());
    unsigned c=point(w,i);
    i+=1+(c>65535);
    if(c==10)return i;
    bool join=false;
    while(i<int(w.size())&&w[i]!=10){
        unsigned d=point(w,i);
        if(!join&&!mark(d)&&d!=0x200d&&!(flag(c)&&flag(d)))break;
        join=d==0x200d;
        i+=1+(d>65535);c=0;
    }
    return i;
}
int prev(const W& w,int i){
    if(!i)return 0;
    int start=int(w.rfind(L'\n',i-1)+1);
    if(start==i)return i-1;
    for(int j=start;;){
        int k=next(w,j);
        if(k>=i)return j;
        j=k;
    }
}
int cells(unsigned c){
    return 1+(c>=0x1100&&(c<=0x115f||c==0x2329||c==0x232a||
        c>=0x2e80&&c<=0xa4cf||c>=0xac00&&c<=0xd7a3||c>=0xf900&&c<=0xfaff||
        c>=0xfe10&&c<=0xfe6f||c>=0xff01&&c<=0xff60||c>=0xffe0&&c<=0xffe6||
        c>=0x1f000&&c<=0x1faff||c>=0x20000&&c<=0x3fffd));
}
int width(const W& w){
    int n=0;
    for(int i=0;i<int(w.size());i=next(w,i))n+=cells(point(w,i));
    return n;
}
W clip(const W& w,int limit){
    int i=0,n=0;
    while(i<int(w.size())&&(n+=cells(point(w,i)))<=limit)i=next(w,i);
    return w.substr(0,i);
}
W flat(W w){
    for(auto& ch:w)if(ch<32)ch=' ';
    return w;
}
// Avoid showing a partial price or token count as if it were the full value.
W footerRow(W& remaining,int room,bool last){
    if(width(remaining)<=room){W row;row.swap(remaining);return row;}
    auto cut=clip(remaining,room+(last?1:3)).rfind(L" · ");
    if(cut==W::npos){W row=clip(remaining,room-1);remaining.clear();return row+L"…";}
    W row=remaining.substr(0,cut);
    remaining.erase(0,cut+3);
    return last?row+L" …":row;
}
struct Row{int begin,end;};
vector<Row> wrap(const W& w,int cols,bool editor=false){
    vector<Row> r;
    int start=0,x=0;
    for(int i=0;i<int(w.size());i=next(w,i)){
        if(w[i]==10){
            r.push_back({start,i});start=i+1;x=0;
            continue;
        }
        int n=cells(point(w,i));
        if(x&&x+n>cols){r.push_back({start,i});x=0;start=i;}
        x+=n;
    }
    int end=int(w.size());
    r.push_back({start,end});
    if(editor&&x>=cols)r.push_back({end,end});
    return r;
}
int locate(const vector<Row>& rows,int pos){
    int i=int(rows.size())-1;
    while(i&&rows[i].begin>pos)--i;
    return i;
}

struct Draft {
    W text;
    int pos=0;
    int foldBegin=0,foldEnd=0,lines=0;
    bool folded=false;
    void set(W s){*this={};text=std::move(s);pos=int(text.size());}
    void replace(int begin,int end,const W& s={}){
        int delta=int(s.size())-(end-begin);
        if(lines&&end<=foldBegin){foldBegin+=delta;foldEnd+=delta;}
        else if(lines&&begin<foldEnd){lines=0;folded=false;}
        text.replace(begin,end-begin,s);
        pos=begin+int(s.size());
    }
    void insert(const W& s){replace(pos,pos,s);}
    bool vertical(int cols,int delta){
        auto rows=wrap(text,cols,true);
        int i=locate(rows,pos);
        if(i+delta<0||i+delta>=int(rows.size()))return false;
        int x=width(text.substr(rows[i].begin,pos-rows[i].begin));
        auto row=rows[i+delta];
        pos=row.begin+int(clip(text.substr(row.begin,row.end-row.begin),x).size());
        if(i+delta+1<int(rows.size())&&rows[i+delta+1].begin==pos)pos=prev(text,pos);
        return true;
    }
};

const W reset=L"\x1b[0m",ink=L"\x1b[38;2;220;230;240m",mint=L"\x1b[38;2;94;234;201m",
    muted=L"\x1b[38;2;144;164;185m",sky=L"\x1b[38;2;137;191;255m",
    gold=L"\x1b[38;2;244;198;123m",red=L"\x1b[38;2;255;143;142m",
    bg=L"\x1b[48;2;16;22;31m",panel=L"\x1b[48;2;28;39;51m",selected=L"\x1b[48;2;26;68;70m",
    bold=L"\x1b[1m";
struct Command{const wchar_t* id;const wchar_t* hint;bool argument=false;};
constexpr Command commands[]={
    {L"/help",L"帮助与快捷键"},{L"/sessions",L"会话列表 · 可加搜索词"},{L"/resume",L"恢复会话 ID",true},
    {L"/new",L"新建会话"},{L"/model",L"选择模型"},{L"/thinking",L"选择推理强度"},
    {L"/models",L"查看模型能力 · refresh 联网更新"},
    {L"/child-model",L"子任务模型"},{L"/child-thinking",L"子任务推理强度"},
    {L"/cache",L"前缀变化与缓存统计"},
    {L"/budget",L"会话预算 · tokens / requests / web"},
    {L"/storage",L"本体数据目录用量"},
    {L"/auth",L"加密保存 · temp 临时 · status 状态 · clear 清除"},{L"/permissions",L"查看信任 · trust / revoke"},
    {L"/usage",L"用量统计"},{L"/context",L"上下文"},{L"/compact",L"压缩上下文"},{L"/window",L"上下文窗口"},
    {L"/session",L"当前会话"},{L"/tree",L"会话树"},{L"/show",L"查看节点",true},{L"/fork",L"从节点分支"},
    {L"/clone",L"克隆会话"},{L"/fork-from",L"从其他会话分支",true},{L"/view",L"查看会话 ID",true},
    {L"/name",L"重命名会话",true},{L"/archive",L"归档会话 ID",true},{L"/restore",L"取消归档 ID",true},
    {L"/delete",L"删除会话 ID",true},{L"/export",L"导出路径 .md / .jsonl",true},
    {L"/prompt",L"提示词 · full 显示工具定义"},{L"/pwd",L"工作目录"},{L"/rules",L"项目规则 · reset 清除局部规则"},{L"/reload",L"重新加载"},
    {L"/retry",L"重试"},{L"/skills",L"管理 Skill"},{L"/skill",L"查看 Skill 提示词",true},
    {L"/agents",L"子任务"},{L"/jobs",L"后台命令"},{L"/terminal",L"终端列表"},{L"/diff",L"文件改动"},
    {L"/ui",L"切换主界面 · F6 预览 · F12 应急视图"},
    {L"/quit",L"退出 Nil"}
};

#include "richtext.hpp"

// Only the producer inbox is shared with the transport. Parsing Markdown,
// painting the console and talking to a native view never hold its mutex.
struct Typewriter {
    using Time=ULONGLONG;
    static constexpr Time frame=16,tail=128;
    struct Part {string role;W text;};
    std::mutex gate;
    std::deque<Part> inbox;
    W pending,usage;
    string role;
    Time due=0,deadline=0;
    bool push(const string& kind,W text){
        if(text.empty())return false;
        std::lock_guard lock(gate);
        bool wake=inbox.empty();
        if(!wake&&inbox.back().role==kind)inbox.back().text+=text;
        else inbox.push_back({kind,std::move(text)});
        return wake;
    }
    void flush(Log& log){
        if(!pending.empty()){log.add(role,pending);pending.clear();}
        if(!usage.empty()){log.add("usage",usage);usage.clear();}
        role.clear();due=deadline=0;
    }
    void collect(Log& log,Time now){
        std::deque<Part> parts;
        {std::lock_guard lock(gate);parts.swap(inbox);}
        for(auto& part:parts){
            if(role!=part.role||!usage.empty())flush(log);
            role=part.role;
            pending+=part.text;
            deadline=now+tail;
        }
    }
    void write(Log& log,const string& kind,const W& text,Time now){
        collect(log,now);
        if(kind=="usage"&&!pending.empty()){usage+=text;return;}
        flush(log);log.add(kind,text);
    }
    DWORD advance(Log& log,Time now){
        collect(log,now);
        if(pending.empty())return INFINITE;
        if(now<due)return DWORD(due-now);
        // First cluster immediately. Spread bursts across the remaining frames,
        // increasing the step with backlog and catching up after a slow paint.
        if(now>=deadline||pending.size()>4096||(!log.thinking&&role=="thinking")){
            flush(log);return INFINITE;
        }
        size_t frames=1+(deadline-now-1)/frame;
        int take=due?int((pending.size()+frames-1)/frames):1;
        int end=0;
        while(end<take)end=next(pending,end);
        log.add(role,pending.substr(0,end));pending.erase(0,end);
        due=now+frame;
        if(!pending.empty())return DWORD(frame);
        if(!usage.empty())flush(log);
        return INFINITE;
    }
};

struct Frame{
    vector<W> rows;
    int x=0,y=0,historyEnd=0,statusStart=0,inputStart=0;
    W background=bg;
};
#include "surface.hpp"
#include "presenter.hpp"

bool contains(const W& line,const W& q,bool prefix=false){
    if(q.empty())return true;
    if(line.size()<q.size())return false;
    return FindNLSStringEx(LOCALE_NAME_INVARIANT,(prefix?FIND_STARTSWITH:FIND_FROMSTART)|NORM_IGNORECASE,
        line.data(),int(line.size()),q.data(),int(q.size()),nullptr,nullptr,nullptr,0)>=0;
}
int wordLeft(const W& t,int p){
    while(p&&iswspace(t[p-1]))--p;
    while(p&&!iswspace(t[p-1]))--p;
    return p;
}
int wordRight(const W& t,int p){
    while(p<int(t.size())&&!iswspace(t[p]))++p;
    while(p<int(t.size())&&iswspace(t[p]))++p;
    return p;
}
#include "skill_panel.hpp"
struct View {
    SkillPanel skillsPanel;
    Surface surface;
    std::unique_ptr<Presenter> live,standby;
    std::function<void(const string&,const string&)> onFailure;
    vector<int> nativeKeys;
    vector<Surface> library;
    vector<StatusWidget> widgets;
    bool showClock=false;
    int preview=-1;
    bool rescue=false;
    string persisted;
    void configure(const nlohmann::json& catalog,bool force){
        vector<Surface> next;
        int selectedIndex=-1;
        for(auto& row:catalog.at("views")){
            auto entry=Surface::parse(row);
            if(entry.id==catalog.at("selected"))selectedIndex=int(next.size());
            next.push_back(std::move(entry));
        }
        string version=selectedIndex<0?"":next[selectedIndex].id+"@"+next[selectedIndex].revision;
        if(force||version!=persisted||standby){
            surface=selectedIndex<0?Surface{}:next[selectedIndex];
            persisted=version;rescue=false;
            if(!surface.native)live.reset();
            else if(standby&&standby->id==surface.id&&standby->revision==surface.revision)
                live=std::move(standby);
            else if(!live||live->id!=surface.id||live->revision!=surface.revision)
                recover(L"原生界面未通过试绘 · F6 选择其他界面");
            nativeKeys.clear();
        }
        standby.reset();
        widgets.clear();showClock=false;
        if(catalog.contains("widgets"))for(auto& widget:catalog.at("widgets")){
            widgets.emplace_back(widget);
            if(widgets.back().field=="clock")showClock=true;
        }
        library=std::move(next);
        preview=-1;
    }
    void pickView(){
        if(library.empty()){note=L"暂无已验收界面 · 请先检查 /permissions 或 /skills";return;}
        preview=0;
        for(int i=0;i<int(library.size());++i)if(library[i].id==surface.id)preview=i;
    }
    void recover(const W& reason){
        if(live&&onFailure){
            try{onFailure(live->id,live->revision);}
            catch(...){log.add("error",L"无法保存应急状态，请使用 /ui reset\n");}
        }
        live.reset();standby.reset();nativeKeys.clear();
        surface=Surface{};preview=-1;rescue=true;
        note=reason;
    }
    bool viewKey(int k){
        if(k==VK_F12){
            recover(L"应急视图 · F6 重新选择   /ui reset 固定应急视图");
            return true;
        }
        if(preview<0)return false;
        int size=int(library.size());
        if(k==VK_ESCAPE||k=='C')preview=-1;
        else if(k==VK_LEFT||k==VK_UP)preview=(preview+size-1)%size;
        else if(k==VK_RIGHT||k==VK_DOWN||k==VK_TAB||k==VK_F6)preview=(preview+1)%size;
        else if(k==VK_RETURN){
            auto next=library[preview];
            preview=-1;
            if(next.native){
                note=L"原生程序需显式启动：/ui run "+wide(next.id);
                return true;
            }
            if(waiting&&!running){
                // A user-selected, revalidated ID and revision, never a command
                // supplied by a layout. Leave the draft and viewport untouched.
                answer=L"/ui "+wide(next.id)+L" "+wide(next.revision);
                waiting=false;
            }else{
                live.reset();nativeKeys.clear();
                surface=std::move(next);rescue=false;
                note=L"本次临时切换 · 空闲时按 F6 确认保存";
            }
        }
        return true;
    }
    TuiStatus state;
    Log log;
    Typewriter flow;
    Draft draft,saved,stash;
    vector<W> history;
    std::deque<W> queue;
    int back=0,choice=0,cols=50;
    bool dismissed=false,hidden=false,modal=false,running=false,waiting=false,quit=false,pause=false;
    W answer,note;
    W picker,current;
    ULONGLONG started=0;
    std::function<void()> cancel;
    Tui::Paths paths;
    Tui::Remember remember;
    Draft original;
    bool searching=false;
    int mention=-1,ignored=-1;
    vector<W> matches;

    bool selecting() const{return searching||mention>=0;}
    void closeList(){
        if(searching){draft=std::move(original);searching=false;}
        ignored=mention;
        matches.clear();mention=-1;choice=0;dismissed=true;note.clear();
    }
    void refresh(){
        matches.clear();mention=-1;choice=0;
        const W& t=draft.text;
        if(modal||hidden||!picker.empty())return;
        if(searching){
            if(!authPrefix(t))for(auto i=history.rbegin();i!=history.rend();++i)
                if(contains(*i,t))matches.push_back(*i);
            return;
        }
        if(!paths||dismissed||!draft.pos||t[0]=='/'||t[0]=='!'||authPrefix(t))return;
        int p=draft.pos;
        auto at=t.rfind(L'@',p-1);
        if(at==W::npos||int(at)==ignored||p-at>1024)return;
        // Keep email addresses literal, but allow a mention directly after Chinese text.
        if(at&&((t[at-1]<128&&iswalnum(t[at-1]))||t[at-1]=='_'||t[at-1]=='@'))return;
        W q=t.substr(at+1,p-at-1);
        if(!q.empty()&&q.front()=='"')q.erase(0,1);
        if(q.find_first_of(L"\"\r\n\t")!=W::npos)return;
        std::replace(q.begin(),q.end(),L'\\',L'/');
        mention=int(at);
        for(auto& path:paths(utf(q)))if(!path.empty())matches.push_back(wide(path));
    }
    void complete(){
        if(matches.empty()){note=L"没有匹配项 · Esc 返回";return;}
        W item=matches[choice];
        if(searching){
            closeList();draft.set(std::move(item));back=0;
            return;
        }
        bool directory=item.back()=='/';
        bool quote=item.find(L' ')!=W::npos||draft.text[mention+1]=='"';
        int end=draft.pos;
        if(draft.text[end]=='"')++end;
        W ref=quote?L"@\""+item:L"@"+item;
        if(!directory)ref+=quote?L"\" ":L" ";
        draft.replace(mention,end,ref);
        if(directory)changed();
        else closeList();
    }

    vector<Command> menu() const{
        vector<Command> v;
        auto& levels=picker==L"/child-thinking"?state.childEfforts:state.efforts;
        if((picker==L"/thinking"||picker==L"/child-thinking")&&!levels.empty()){
            for(auto& e:levels)v.push_back({e.c_str(),e==L"auto"?L"按委派或继承":e==L"off"?L"关闭推理":e==L"low"?L"轻量推理":
                e==L"max"?L"最高强度":e==L"high"?L"深入推理":L"中等推理"});
            return v;
        }
        if(picker==L"/child-thinking")return {{L"auto",L"按委派或继承"}};
        if(picker==L"/child-model")v.push_back({L"auto",L"按委派或继承"});
        if(picker==L"/child-model"||(picker==L"/model"&&!state.models.empty())){
            for(auto& m:state.models)v.push_back({m.c_str(),m==L"deepseek-flash"?L"快速响应":
                m==L"deepseek-v4-pro"?L"复杂任务":L"查看 /models"});
            return v;
        }
        if(picker==L"/thinking")return {
            {L"off",L"关闭推理"},{L"low",L"轻量推理"},
            {L"high",L"深入推理"},{L"max",L"最高强度"}};
        if(picker==L"/model"){
            v={{L"deepseek-flash",L"快速响应"},{L"deepseek-v4-pro",L"复杂任务"}};
            if(!current.empty()&&current!=v[0].id&&current!=v[1].id)
                v.push_back({current.c_str(),L"自定义模型"});
            return v;
        }
        const auto& t=draft.text;
        if(modal||hidden||selecting()||dismissed||t.empty()||t[0]!='/'||t.find_first_of(L" \n\t")!=W::npos)return v;
        W q=t.substr(1);
        for(auto c:commands)if(W(c.id).find(q)==1)v.push_back(c);
        for(auto c:commands)if(W(c.id).find(q)!=1&&(W(c.id).find(q)!=W::npos||W(c.hint).find(q)!=W::npos))v.push_back(c);
        return v;
    }
    void changed(){
        if(ignored>=0&&(draft.pos<=ignored||draft.text[ignored]!='@'))ignored=-1;
        dismissed=false;note.clear();back=0;refresh();
    }
    void browse(int dir){
        if(modal||hidden)return;
        if(!back)stash=draft;
        int index=back+dir;
        while(index>0&&index<=int(history.size())&&
              !contains(history[history.size()-index],stash.text,true))index+=dir;
        if(index<0||index>int(history.size()))return;
        back=index;
        if(index)draft.set(history[history.size()-index]);
        else draft=stash;
        closeList();
    }
    void receive(W line){
        answer=std::move(line);waiting=false;
        if(!modal&&!answer.empty()){
            if((history.empty()||history.back()!=answer)&&(!remember||remember(utf(answer))))history.push_back(answer);
            if(history.size()>200)history.erase(history.begin());
            flow.write(log,"user",answer,GetTickCount64());
            pause=answer==L"/auth"||answer==L"/auth temp";
        }
        log.anchor=-1;
    }
    void submit(){
        auto& t=draft.text;
        if(waiting&&!modal&&t.size()&&t[0]=='/'){
            auto cmd=t.substr(0,t.find_last_not_of(L" ")+1);
            if(cmd==L"/ui"&&!library.empty()){
                draft={};back=0;changed();pickView();return;
            }
            if(cmd==L"/model"||cmd==L"/thinking"||cmd==L"/child-model"||cmd==L"/child-thinking"){
                picker=cmd;
                current=flat(wide(cmd==L"/child-model"?state.childModel:cmd==L"/child-thinking"?state.childEffort:
                                  cmd==L"/model"?state.model:state.thinking));
                choice=0;
                draft={};back=0;changed();
                auto opts=menu();
                for(int i=0;i<int(opts.size());++i)if(current==opts[i].id)choice=i;
                return;
            }
        }
        if(!modal&&authPrefix(t)&&t!=L"/auth"&&t!=L"/auth clear"&&t!=L"/auth status"&&t!=L"/auth temp"){
            draft.set(L"/auth");note=L"请先提交 /auth，再单独输入密钥";return;
        }
        if(waiting)receive(t);
        else if(!t.empty()){
            if(t[0]=='!'||t[0]=='/'){note=L"请等待当前任务结束再执行命令";return;}
            if(queue.size()>=8){note=L"队列已满";return;}
            queue.push_back(t);
        }
        draft={};back=0;changed();
    }
    void paste(const W& s){
        if(!picker.empty()||preview>=0)return;
        W w;
        wchar_t last=0;
        for(auto c:s){
            if(c==13||c==10){
                if(!hidden&&!(last==13&&c==10))w+='\n';
            }else if(c==9)w+=L'\t';
            else if(c>=32&&(c<127||c>=160))w+=c;
            last=c;
        }
        if(w.empty())return;
        if(skillsPanel.active){skillsPanel.paste(w);return;}
        draft.insert(w);
        if(!modal&&!searching&&!hidden&&!authPrefix(draft.text)){
            int lines=1+int(std::count(w.begin(),w.end(),L'\n'));
            if(lines>=8||w.size()>=800){
                draft.foldEnd=draft.pos;draft.foldBegin=draft.pos-int(w.size());
                draft.folded=true;draft.lines=lines;
            }
        }
        changed();
        if(!searching&&(draft.folded||w.find(L'\n')!=W::npos))closeList();
    }
    void key(int k,wchar_t c,bool ctrl=false,bool shift=false){
        if(!hidden&&!modal&&k==VK_F12){
            if(skillsPanel.active){skillsPanel.done=true;skillsPanel.request.clear();}
            viewKey(k);
            return;
        }
        if(skillsPanel.active&&!(ctrl&&k=='V'||shift&&k==VK_INSERT)){
            skillsPanel.key(k,c,ctrl,shift);
            return;
        }
        auto& t=draft.text;auto& p=draft.pos;
        if(!hidden&&!modal){
            if(viewKey(k))return;
            if(k==VK_F6&&picker.empty()&&!selecting()){pickView();return;}
            if(k>=VK_F2&&k<=VK_F11&&!ctrl&&!shift&&picker.empty()&&!selecting()){
                for(const auto& [code,action]:surface.keys)if(code==k){
                    if(action=="tools")key('O',15,true);
                    if(action=="thinking")key('T',20,true);
                    if(action=="history")key('R',18,true);
                    if(action=="pageUp")key(VK_PRIOR,0);
                    if(action=="pageDown")key(VK_NEXT,0);
                    if(action=="follow")log.anchor=-1;
                    if(action=="commands"&&t.empty())paste(L"/");
                    if(action=="lineBreak")key('J',10,true);
                    if(action=="native"&&live&&nativeKeys.size()<32)nativeKeys.push_back(k-VK_F1+1);
                    return;
                }
            }
        }
        auto options=menu();
        note.clear();
        if(!picker.empty()){
            if(k==VK_ESCAPE||(ctrl&&k=='C')){
                picker.clear();changed();
            }else if(k==VK_UP||k==VK_DOWN){
                int n=int(options.size());
                choice=(choice+n+(k==VK_UP?-1:1))%n;
            }else if(k==VK_RETURN&&!ctrl&&!shift){
                receive(picker+L" "+options[choice].id);
                picker.clear();changed();
            }
            return;
        }
        if(ctrl&&k=='R'&&!modal&&!hidden){
            if(!searching){
                original=std::move(draft);draft={};searching=true;changed();
            }else if(!matches.empty())choice=(choice+1)%int(matches.size());
            return;
        }
        if(ctrl&&k=='P'&&draft.lines){
            draft.folded=!draft.folded;
            if(draft.folded)draft.pos=draft.foldEnd;
            closeList();return;
        }
        if(selecting()){
            if(k==VK_ESCAPE||(ctrl&&k=='C')){closeList();return;}
            if((k==VK_RETURN||k==VK_TAB)&&!shift&&!ctrl&&c!=10){complete();return;}
            if(k==VK_UP||k==VK_DOWN){
                int n=int(matches.size());
                if(n)choice=(choice+n+(k==VK_UP?-1:1))%n;
                return;
            }
        }
        if(ctrl&&(k=='T'||k=='O')){
            bool& visible=k=='T'?log.thinking:log.details;
            log.toggle(visible);
            note=W(k=='T'?L"思考":L"工具详情")+(visible?L"已展开":L"已折叠");
            return;
        }
        if(k==VK_PRIOR||k==VK_NEXT){
            log.scroll(max(1,log.page-1)*(k==VK_PRIOR?-1:1));return;
        }
        if(ctrl&&k=='C'||k==VK_ESCAPE){
            if(!options.empty()&&k==VK_ESCAPE){dismissed=true;return;}
            if(modal){receive({});draft={};return;}
            if(running){cancel();note=L"正在中断…";return;}
            if(ctrl){draft={};back=0;changed();}
            else if(!queue.empty()&&t.empty()){draft.set(queue.back());queue.pop_back();}
            else log.anchor=-1;
            return;
        }
        if(ctrl&&k=='D'&&t.empty()&&!modal&&!searching&&!running&&waiting){quit=true;waiting=false;return;}
        if(ctrl&&k=='V'||shift&&k==VK_INSERT){
            if(OpenClipboard(nullptr)){
                HANDLE h=GetClipboardData(CF_UNICODETEXT);
                if(h)if(auto data=static_cast<const wchar_t*>(GlobalLock(h))){
                    paste(data);GlobalUnlock(h);
                }
                CloseClipboard();
            }
            return;
        }
        if(k==VK_UP||k==VK_DOWN){
            if(!ctrl)draft.folded=false;
            int d=k==VK_UP?-1:1;
            if(!options.empty()&&!ctrl)choice=(choice+d+int(options.size()))%int(options.size());
            else if(ctrl||!draft.vertical(cols,d))browse(-d);
            return;
        }
        if((k==VK_RETURN||k==VK_TAB)&&!shift&&!ctrl&&!options.empty()){
            auto cmd=options[choice];
            if(k==VK_RETURN&&waiting&&(W(cmd.id)==L"/model"||W(cmd.id)==L"/thinking"||W(cmd.id)==L"/ui"||
                                      W(cmd.id)==L"/child-model"||W(cmd.id)==L"/child-thinking")){
                draft.set(cmd.id);submit();return;
            }
            if(k==VK_TAB||cmd.argument||t!=cmd.id){
                draft.set(W(cmd.id)+(cmd.argument||k==VK_TAB&&W(cmd.id)!=L"/auth"?L" ":L""));changed();dismissed=true;return;
            }
        }
        if(k==VK_RETURN&&!shift&&!ctrl&&c!=10){submit();return;}
        if(k==VK_RETURN||c==10||ctrl&&k=='J'){
            if(!hidden){draft.insert(L"\n");changed();}
            return;
        }
        if(k==VK_END&&log.anchor>=0){log.anchor=-1;return;}
        if(k==VK_HOME||k==VK_END||k==VK_LEFT||k==VK_RIGHT||ctrl&&(k=='A'||k=='E')){
            draft.folded=false;
            if(k==VK_HOME||k=='A')p=ctrl||!p?0:int(t.rfind(L'\n',p-1)+1);
            else if(k==VK_LEFT)p=ctrl?wordLeft(t,p):prev(t,p);
            else if(k==VK_RIGHT)p=ctrl?wordRight(t,p):next(t,p);
            else{
                auto e=t.find(L'\n',p);p=ctrl||e==W::npos?int(t.size()):int(e);
            }
            if(mention>=0)closeList();
            return;
        }
        if(ctrl&&k=='U'){draft={};back=0;}
        else if(k==VK_BACK||ctrl&&k=='W'){
            if(draft.folded&&p==draft.foldEnd){draft.folded=false;return;}
            draft.replace(ctrl?wordLeft(t,p):prev(t,p),p);
        }
        else if(k==VK_DELETE)draft.replace(p,ctrl?wordRight(t,p):next(t,p));
        else if(k==VK_TAB&&!hidden)draft.insert(L"    ");
        else if(c>=32&&(c<127||c>=160))draft.insert(W(1,c));
        else return;
        changed();
    }
    bool pasting=false;
    screen::W marker,pasted;
    ULONGLONG escapeTime=0;
    // Some ConPTY versions consume both paste delimiters. Collect contiguous
    // text events until a short idle gap so embedded returns cannot submit.
    W burst;
    ULONGLONG burstTime=0;
    void flushBurst(){
        if(burst.empty())return;
        W text;burst.swap(text);
        auto cr=text.find(L'\r');
        if(cr!=W::npos&&cr+1==text.size()){
            text.pop_back();
            if(!text.empty())paste(text);
            key(VK_RETURN,13);
        }else paste(text);
    }
    void input(KEY_EVENT_RECORD e){
        wchar_t c=e.uChar.UnicodeChar;
        if(!c&&(e.wVirtualKeyCode==VK_SHIFT||e.wVirtualKeyCode==VK_MENU||
                e.wVirtualKeyCode==VK_CONTROL))return;
        if(marker.empty()&&!pasting&&((c>=32&&c!=127)||
           (c==13&&!(e.dwControlKeyState&(SHIFT_PRESSED|LEFT_CTRL_PRESSED|RIGHT_CTRL_PRESSED))))){
            burst+=c;burstTime=GetTickCount64();return;
        }
        flushBurst();
        if(!pause)process(e);
    }
    void process(KEY_EVENT_RECORD e){
        wchar_t c=e.uChar.UnicodeChar;
        bool ctrl=(e.dwControlKeyState&(LEFT_CTRL_PRESSED|RIGHT_CTRL_PRESSED))!=0;
        bool shift=(e.dwControlKeyState&SHIFT_PRESSED)!=0;
        // Modifier key-downs can be interleaved with the paste delimiters by ConPTY.
        if(!c&&(pasting||e.wVirtualKeyCode==VK_SHIFT||e.wVirtualKeyCode==VK_CONTROL||
                e.wVirtualKeyCode==VK_MENU))return;
        if(!marker.empty()||c==27){
            marker+=c;escapeTime=GetTickCount64();
            screen::W target=pasting?L"\x1b[201~":L"\x1b[200~";
            if(marker==target){
                if(pasting){paste(pasted);pasted.clear();}
                pasting=!pasting;marker.clear();return;
            }
            if(target.find(marker)==0)return;
            if(pasting)pasted+=marker.substr(0,marker.size()-1);
            else key(VK_ESCAPE,27);
            marker.clear();
        }
        if(pasting){pasted+=c;return;}
        key(e.wVirtualKeyCode,c,ctrl,shift);
    }
    Frame drawBody(int w,int h,const Surface& skin){
        Frame f;
        f.rows.resize(h);
        if(w<12||h<4){f.rows[0]=mint+clip(L" Nil · 请放大窗口",w);return f;}
        int margin=w>=30?2:1;
        W gap(margin,' ');
        W path=flat(wide(state.cwd)),model=flat(wide(state.model)),level=flat(wide(state.thinking));
        W activity=running?flat(wide(state.status)):L"就绪";
        if(activity.empty())activity=L"运行中";
        if(running){
            auto ms=GetTickCount64()-started;
            activity=W(1,L"◐◓◑◒"[(ms/200)%4])+L" "+activity+L" "+to_wstring(ms/1000)+L"s";
        }
        activity=clip(activity,max(4,w/3));
        W identity;
        if(w>=44&&!model.empty())identity=clip(model,w/3)+(w>=62&&!level.empty()?L" · "+clip(level,8):L"")+L"   ";
        auto title=clip(skin.title,min(16,max(3,w/4)));
        int space=w-2*margin-width(title)-width(identity)-width(activity);
        if(space<1){space+=width(identity);identity.clear();}
        if(space>=9){
            if(width(path)>space-5)path=L"…"+path.substr(path.find_last_of(L"\\/")+1);
            if(!path.empty())path=L"  /  "+clip(path,space-6);
        }else path.clear();
        f.rows[0]=panel+gap+mint+bold+title+L"\x1b[22m"+muted+path+
            W(max(0,space-width(path)),' ')+ink+identity+(running?gold:mint)+activity;
        W prompt=skin.prompt;
        if(prompt.empty()||prompt==L"nil> "||modal)prompt=hidden?L"密钥  ":L"› ";
        if(searching)prompt=L"历史 › ";
        prompt=clip(prompt,w/3);
        cols=w-margin-width(prompt)-1;
        W input=hidden?W(draft.text.size(),L'•'):draft.text;
        int pos=draft.pos;
        if(draft.folded&&!hidden&&!authPrefix(input)){
            W tag=L"[粘贴 "+to_wstring(draft.lines)+L" 行 · Ctrl+P 展开]";
            input.replace(draft.foldBegin,draft.foldEnd-draft.foldBegin,tag);
            pos+=int(tag.size())-(draft.foldEnd-draft.foldBegin);
        }
        std::replace(input.begin(),input.end(),L'\t',L'→');
        if(!hidden&&authPrefix(input)&&input.size()>5){
            bool command=false;
            for(W option:{L"/auth clear",L"/auth status",L"/auth temp"})
                if(option.rfind(input,0)==0)command=true;
            if(!command)input.replace(5,W::npos,W(input.size()-5,L'•'));
        }
        auto rows=wrap(input,cols,true);
        int cursor=locate(rows,pos);
        int count=min(max(1,h/3),int(rows.size()));
        if(skin.inputRows)count=min(count,skin.inputRows);
        int start=max(0,cursor-count+1);
        int edit=h-1-count;
        W remaining=flat(wide(state.footer));
        int room=w-margin;
        if(!modal&&!hidden&&!widgets.empty()&&!rescue&&h>=8){
            W extra;
            for(auto& widget:widgets){
                W label=widget.format(state,running,queue.size());
                if(width(extra)+width(label)>room-5){extra+=L"…";break;}
                if(!extra.empty())extra+=L" · ";
                extra+=label;
            }
            remaining=extra+(remaining.empty()?L"":L" · "+remaining);
        }
        W info=footerRow(remaining,room,h<10);
        W rest=h>=10?footerRow(remaining,room,true):L"";
        int bar=picker.empty()?edit-(h>=7)-!rest.empty():edit;
        auto opts=menu();
        int total=selecting()?max(1,int(matches.size())):int(opts.size());
        int popup=min({total,5,max(0,bar-2)});
        if(!popup&&total&&bar>1)popup=1;
        log.page=bar-popup-1;
        f.historyEnd=bar-popup;f.statusStart=bar;f.inputStart=edit;
        skin.style(log);
        log.layout(w);
        int end=max(0,int(log.cache.size())-log.page);
        int top=log.anchor<0?end:min(log.anchor,end);
        for(int n=0;n<log.page&&top+n<int(log.cache.size());++n)f.rows[1+n]=log.cache[top+n];
        bool welcome=!skin.welcome.empty()&&!modal&&!running&&!selecting()&&opts.empty()&&!end&&
            std::all_of(log.lines.begin(),log.lines.end(),[](auto& line){return line.role=="system";});
        if(welcome){
            int columns=w>=84&&!skin.compact&&skin.welcome.size()>=4?2:1;
            int rows=(int(skin.welcome.size())+columns-1)/columns;
            int available=log.page-int(log.cache.size());
            if(available>=rows+4){
                int colWidth=min(columns==2?38:44,w-2*margin);
                W inset(max(margin,(w-columns*colWidth)/2),' ');
                int y=1+int(log.cache.size())+max(1,(available-rows-2)/3);
                f.rows[y]=inset+mint+bold+clip(L"常用操作",colWidth);
                for(int i=0;i<int(skin.welcome.size());++i){
                    auto& row=f.rows[y+2+i/columns];
                    auto item=clip(skin.welcome[i],colWidth-1);
                    auto split=item.find(L' ');
                    if(i%columns==0)row=inset;
                    row+=sky+item.substr(0,split)+muted+(split==W::npos?L"":item.substr(split));
                    if(columns==2&&i%2==0)row+=W(colWidth-width(item),' ');
                }
            }
        }
        int offset=max(0,choice-popup+1);
        for(int i=0;i<popup;++i){
            bool sel=offset+i==choice;
            if(selecting()){
                W line=matches.empty()?L"无匹配 · Esc 返回":flat(matches[offset+i]);
                if(!searching&&width(line)>room-2){
                    auto slash=line.rfind(L'/',line.size()-2);
                    if(slash!=W::npos)line=L"…/"+line.substr(slash+1);
                }
                f.rows[bar-popup+i]=(sel?selected:panel)+gap+(sel?mint+L"› ":ink+L"  ")+clip(line,room-2);
                continue;
            }
            auto cmd=opts[offset+i];
            W id=cmd.id;
            if(!picker.empty()){
                W label=id;
                if(picker==L"/model"&&room<24){
                    if(id==L"deepseek-flash")label=L"Flash";
                    if(id==L"deepseek-v4-pro")label=L"Pro";
                }
                W marker=id==current?(room>=24?L"当前  ":L"✓ "):(room>=24?L"      ":L"  ");
                W name=(sel?L"› ":L"  ")+marker+label;
                f.rows[bar-popup+i]=(sel?selected:panel)+gap+(sel?mint:ink)+clip(name,room)
                    +muted+clip(W(L"  ")+cmd.hint,room-width(name));
                continue;
            }
            W name=id+W(max(1,14-int(id.size())),' ');
            f.rows[bar-popup+i]=(sel?selected:panel)+gap+(sel?mint:ink)+clip(name,w-margin)
                +muted+clip(cmd.hint,w-margin-width(name));
        }
        if(!picker.empty()){
            W title=picker==L"/model"?L"模型":picker==L"/child-model"?L"子任务模型":
                    picker==L"/child-thinking"?L"子任务推理":L"推理";
            title+=L"  "+to_wstring(choice+1)+L"/"+to_wstring(opts.size())+L"   当前 "+current;
            f.rows[edit]=panel+gap+mint+clip(title,room);
            f.rows.back()=gap+muted+clip(L"↑↓ 选择   Enter 应用   Esc 取消",room);
            f.y=edit;
            return f;
        }
        W flags;
        if(log.anchor>=0)flags+=L"↓ "+to_wstring(end-top)+L" 行  End 跟随   ";
        if(!queue.empty())flags+=L"排队 "+to_wstring(queue.size())+L"   ";
        if(!state.trusted)flags+=L"未信任 · /permissions trust   ";
        if(width(flags)+width(info)<=room){info=flags+info;flags.clear();}
        if(bar!=edit)f.rows[bar]=gap+muted+clip(info,room);
        if(!rest.empty())f.rows[bar+1]=gap+muted+clip(rest,room);
        for(int n=0;n<count;++n){
            auto r=rows[start+n];
            W s=input.substr(r.begin,r.end-r.begin);
            bool empty=input.empty();
            if(empty)s=clip(hidden?L"输入已隐藏":modal?L"请输入回复":searching?L"输入关键词搜索历史":running?
                L"继续输入，Enter 排队…":L"输入任务，/ 查找命令，@ 引用路径…",cols);
            W lead=margin==2&&!modal&&!hidden?mint+L"▏ ":gap;
            f.rows[edit+n]=panel+lead+mint+(n?W(width(prompt),' '):prompt)+(empty?muted:ink)+s;
        }
        f.y=edit+cursor-start;f.x=margin+width(prompt)+width(input.substr(rows[cursor].begin,pos-rows[cursor].begin));
        W help=modal?L"Enter 确认   Esc 取消":running?L"Esc 中断   Enter 排队   Ctrl+J 换行":
            !opts.empty()?L"↑↓ 选择   Tab 补全   Esc 关闭   "+to_wstring(choice+1)+L"/"+to_wstring(opts.size()):
            L"Enter 发送   Ctrl+J 换行   Ctrl+R 历史   F6 界面   F12 应急   Ctrl+D 退出";
        if(draft.lines)help=W(L"Ctrl+P ")+(draft.folded?L"展开":L"折叠")+L"   "+help;
        if(selecting()){
            flags.clear();
            help=W(searching?L"历史 ":L"路径 ")+to_wstring(matches.empty()?0:choice+1)+L"/"+to_wstring(matches.size())+
                L"  ↑↓ 选择   Tab/Enter 插入   Esc 取消";
        }
        f.rows.back()=gap+(note.empty()?muted:gold)+clip(note.empty()?flags+help:note,w-margin);
        if(!modal&&note.empty()&&flags.empty()&&!draft.lines&&!selecting()&&opts.empty()&&w>=40){
            W keys=gap;
            int left=w-2*margin;
            auto hint=[&](W key,W label){
                int n=width(key)+1+width(label);
                if(n>left)return;
                keys+=sky+key+muted+L" "+label;
                left-=n;
                if(left>=3){keys+=L"   ";left-=3;}
            };
            if(running)hint(L"Esc",L"中断");
            hint(L"Enter",running?L"排队":L"发送");hint(L"Ctrl+J",L"换行");
            if(!running)hint(L"Ctrl+R",L"历史");
            else{hint(L"Ctrl+T",L"思考");hint(L"Ctrl+O",L"工具");}
            hint(L"F6",L"界面");hint(L"F12",L"应急");
            if(!running)hint(L"Ctrl+D",L"退出");
            f.rows.back()=keys;
        }
        return f;
    }
    Frame draw(int w,int h){
        if(live&&(skillsPanel.active||modal||hidden||!picker.empty()||authPrefix(draft.text)||preview>=0))
            live->refresh=true;
        if(skillsPanel.active&&skillsPanel.inspectLayout){
            View sample;
            sample.surface=skillsPanel.sample;
            sample.widgets=sample.surface.sampleWidgets;
            sample.state={"D:\\Projects\\Example","deepseek-flash","high","","1,024 tokens",true,"","demo"};
            sample.draft.set(L"下一步…");
            sample.log.add("user",L"检查工作目录");
            sample.log.add("tool_start",L"→ read  hello.cpp");
            sample.log.add("tool_ok",L"✓ read  3 ms");
            sample.log.add("assistant",L"示例结果\n```cpp\nint main() { return 0; }\n```");
            auto frame=sample.draw(w,h);
            frame.rows[frame.y==h-1?0:h-1]=selected+mint+clip(L"  草稿预览 · 示例数据 · 未运行外部程序    Esc 返回",w);
            return frame;
        }
        if(skillsPanel.active)return skillsPanel.draw(w,h);
        // A layout cannot reorder, recolor or replace trust / credential prompts.
        if(modal||hidden||!picker.empty()||authPrefix(draft.text)){
            return drawBody(w,h,Surface{});
        }
        const auto& skin=preview>=0?library[preview]:surface;
        int side=w>=skin.threshold&&h>=10?skin.side:0;
        auto body=drawBody(w-side,h,skin);
        auto frame=skin.compose(std::move(body),w-side,side,state,running,queue.size());
        if(preview>=0&&h>=4){
            int y=frame.y==h-1?0:h-1;
            W heading=L"  "+to_wstring(preview+1)+L"/"+to_wstring(library.size())+L" "+wide(skin.id);
            W controls=skin.native?L"  仅预览布局 · /ui run "+wide(skin.id):
                running?L"  ←→  Enter 临时使用  Esc 返回":L"  ←→  Enter 保存  Esc 返回";
            W desc=L"  "+skin.name;
            frame.rows[y]=selected+mint+bold+clip(heading+controls+desc,w);
        }else if(live&&!selecting()&&menu().empty()){
            try{live->render(frame,skin,w,state,running,nativeKeys);}
            catch(...){
                recover(L"界面程序已停止 · F6 选择其他界面");
                log.add("error",L"外部界面异常、超时或退出，已恢复应急视图。任务和输入保留。\n");
                return drawBody(w,h,surface);
            }
        }else if(live)live->refresh=true;
        return frame;
    }
};
W at(int y,int x){
    return L"\x1b["+to_wstring(y+1)+L";"+to_wstring(x+1)+L"H";
}
struct Terminal {
    HANDLE in=GetStdHandle(STD_INPUT_HANDLE),out=GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD oldIn{},oldOut{};
    CONSOLE_CURSOR_INFO cursor{};
    bool active=false;
    Frame last;
    int cols=0;
    bool send(const W& w){
        DWORD n;
        return WriteConsoleW(out,w.data(),DWORD(w.size()),&n,nullptr)&&n==w.size();
    }
    Terminal(){
        if(!GetConsoleMode(in,&oldIn)||!GetConsoleMode(out,&oldOut))return;
        GetConsoleCursorInfo(out,&cursor);
        if(!SetConsoleMode(out,oldOut|ENABLE_PROCESSED_OUTPUT|ENABLE_VIRTUAL_TERMINAL_PROCESSING))return;
        if(!SetConsoleMode(in,ENABLE_EXTENDED_FLAGS|ENABLE_WINDOW_INPUT|ENABLE_MOUSE_INPUT)){
            SetConsoleMode(out,oldOut);return;
        }
        active=true;
        if(!send(L"\x1b[?1049h\x1b[?2004h\x1b[?1000h\x1b[?1006h"))restore();
    }
    void restore(){
        if(!active)return;
        send(L"\x1b[0m\x1b[?1006l\x1b[?1000l\x1b[?2004l\x1b[?25h\x1b[?1049l");
        SetConsoleMode(in,oldIn);SetConsoleMode(out,oldOut);
        if(cursor.dwSize)SetConsoleCursorInfo(out,&cursor);
        active=false;
    }
    ~Terminal(){restore();}
    bool paint(View& view,bool dirty){
        CONSOLE_SCREEN_BUFFER_INFO info;
        if(!GetConsoleScreenBufferInfo(out,&info))return false;
        auto r=info.srWindow;
        int w=max(1,r.Right-r.Left),h=max(1,1+r.Bottom-r.Top);
        bool resize=w!=cols||h!=int(last.rows.size());
        if(!dirty&&!resize&&(!view.live||GetTickCount64()-view.live->lastRequest<2000||
           view.skillsPanel.active||view.modal||view.hidden||view.preview>=0||view.selecting()||
           !view.picker.empty()||authPrefix(view.draft.text)||!view.menu().empty()))return true;
        auto f=view.draw(w,h);
        W diff;
        for(int i=0;i<h;++i)if(resize||last.background!=f.background||last.rows[i]!=f.rows[i])
            diff+=at(i,0)+reset+f.background+f.rows[i]+L"\x1b[K";
        bool changed=!diff.empty()||last.x!=f.x||last.y!=f.y;
        last=std::move(f);cols=w;
        return !changed||send(L"\x1b[?25l"+diff+reset+at(last.y,last.x)+L"\x1b[?25h");
    }
};
} // screen

struct Tui::Impl:screen::View {
    screen::Terminal term;
    std::mutex mu;
    std::condition_variable ready;
    bool stop=false,dirty=true;
    HANDLE wake=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    void repaint(){
        dirty=true;
        if(wake)SetEvent(wake);
    }
    std::thread worker,historyReader;
    explicit Impl(std::function<void()> fn){
        cancel=std::move(fn);
        if(term.active)worker=std::thread([this]{
            try{loop();}catch(...){}
            std::lock_guard lock(mu);quit=true;ready.notify_one();
        });
    }
    ~Impl(){
        {std::lock_guard lock(mu);stop=true;repaint();ready.notify_all();}
        if(worker.joinable())worker.join();
        if(historyReader.joinable())historyReader.join();
        if(wake)CloseHandle(wake);
    }
    void loop(){
        ULONGLONG tick=0,retry=0,minute=0;
        HANDLE events[]={term.in,wake};
        DWORD delay=0;
        while(true){
            DWORD event=wake?WaitForMultipleObjects(2,events,FALSE,delay):WaitForSingleObject(term.in,12);
            std::unique_lock lock(mu);
            if(stop||quit||event==WAIT_FAILED)break;
            if(pause){
                ready.notify_one();
                ready.wait(lock,[&]{return !pause||stop;});
                if(stop)break;
                delay=0;
                continue;
            }
            if(event==WAIT_OBJECT_0){
                for(int i=0;i<512&&!pause;++i){
                    DWORD n;
                    INPUT_RECORD record{};
                    if(!PeekConsoleInputW(term.in,&record,1,&n)||!n)break;
                    if(!ReadConsoleInputW(term.in,&record,1,&n)||!n)return;
                    auto& mouse=record.Event.MouseEvent;
                    if(record.EventType==MOUSE_EVENT&&mouse.dwEventFlags==MOUSE_WHEELED){
                        bool up=short(HIWORD(mouse.dwButtonState))>0;
                        if(skillsPanel.active||!picker.empty()||selecting()||preview>=0)key(up?VK_UP:VK_DOWN,0);
                        else log.scroll(up?-3:3);
                        dirty=true;
                    }else if(record.EventType==KEY_EVENT){
                        auto e=record.Event.KeyEvent;
                        if(e.bKeyDown||e.wVirtualKeyCode==VK_MENU&&e.uChar.UnicodeChar){
                            bool fromInput=waiting;
                            for(int j=0;j<e.wRepeatCount&&!pause;++j)input(e);
                            if(fromInput&&!waiting){dirty=true;break;}
                            dirty=true;
                        }
                    }
                }
            }
            auto now=GetTickCount64();
            // Echo a single printable keystroke immediately. Keep grouping CRs,
            // surrogate pairs and paste bursts until input is briefly quiet.
            bool simple=burst.size()==1&&burst[0]>=32&&!(burst[0]>=0xd800&&burst[0]<=0xdfff);
            if(simple||(!burst.empty()&&now-burstTime>=16)){flushBurst();dirty=true;}
            // Index construction runs in the background and may trail the first keystroke.
            if(mention>=0&&matches.empty()&&now>=retry){
                retry=now+500;refresh();
                if(!matches.empty()){note.clear();dirty=true;}
            }
            if(!pasting&&!marker.empty()&&now-escapeTime>45){
                key(VK_ESCAPE,27);
                marker.clear();dirty=true;
            }
            if(!waiting||skillsPanel.done)ready.notify_one();
            // Quiet declarative screens wait for user input or a producer event.
            delay=flow.advance(log,now);
            if(log.changed)dirty=true;
            if(!burst.empty())delay=std::min<DWORD>(delay,16);
            if(!pasting&&!marker.empty())delay=std::min<DWORD>(delay,46);
            if(mention>=0&&matches.empty())delay=std::min<DWORD>(delay,500);
            if(running)delay=std::min<DWORD>(delay,DWORD(200-now%200));
            if(live)delay=std::min<DWORD>(delay,2000);
            if(showClock||std::find(surface.fields.begin(),surface.fields.end(),"clock")!=surface.fields.end()){
                FILETIME file;GetSystemTimeAsFileTime(&file);
                auto millis=((ULONGLONG(file.dwHighDateTime)<<32)|file.dwLowDateTime)/10000;
                auto current=millis/60000;
                if(current!=minute){minute=current;dirty=true;}
                delay=std::min<DWORD>(delay,DWORD(60001-millis%60000));
            }
            if(!term.paint(*this,dirty||running&&now/200!=tick))break;
            tick=now/200;dirty=false;
        }
    }
};
Tui::Tui(std::function<void()> fn):p(std::make_unique<Impl>(std::move(fn))){}
Tui::~Tui()=default;
bool Tui::active()const{return p->term.active;}
void Tui::trial(const nlohmann::json& config){
    screen::View candidate;
    candidate.surface=screen::Surface::parse({{"id","preview"},{"revision","0"},{"ui",config}});
    candidate.widgets=candidate.surface.sampleWidgets;
    candidate.draft.set(L"中文试绘\ntext");
    for(const auto& [w,h]:{std::pair<int,int>{18,5},{80,24},{146,40}}){
        auto f=candidate.draw(w,h);
        ui::check(int(f.rows.size())==h&&f.x>=0&&f.x<w&&f.y>=0&&f.y<h,"首帧试绘失败");
    }
}
void Tui::views(const nlohmann::json& catalog,bool reset){
    std::lock_guard lock(p->mu);
    p->configure(catalog,reset);
    p->repaint();
}
void Tui::prepare(std::unique_ptr<ViewPeer> peer,const nlohmann::json& manifest){
    // Preflight a synthetic frame outside the input lock, before committing
    // the new revision. Never use the live draft for a trial.
    screen::View trial;
    trial.surface=screen::Surface::parse(manifest);
    auto worker=std::make_unique<screen::Presenter>(std::move(peer),trial.surface);
    auto f=trial.draw(80,24);
    worker->render(f,trial.surface,80,trial.state,false,trial.nativeKeys,true);
    std::lock_guard lock(p->mu);
    p->standby=std::move(worker);
}
void Tui::onViewFailure(std::function<void(const std::string&,const std::string&)> fn){
    std::lock_guard lock(p->mu);
    p->onFailure=std::move(fn);
}
void Tui::sources(Paths paths,std::function<std::vector<std::string>()> history,Remember remember){
    std::lock_guard lock(p->mu);
    p->paths=std::move(paths);p->remember=std::move(remember);
    // Load older entries without holding the input lock. Anything typed while
    // loading stays at the recent end, including a partially browsed draft.
    if(!history||p->historyReader.joinable())return;
    p->historyReader=std::thread([self=p.get(),history=std::move(history)]{
        try{
            std::vector<std::wstring> prior;
            for(auto& line:history())if(!line.empty()&&!authPrefix(line)&&(!self->remember||self->remember(line)))
                prior.push_back(screen::wide(line));
            if(prior.empty())return;
            std::lock_guard guard(self->mu);
            if(self->stop||self->history.size()>=200)return;
            auto n=std::min(prior.size(),200-self->history.size());
            self->history.insert(self->history.begin(),std::make_move_iterator(prior.end()-n),
                                 std::make_move_iterator(prior.end()));
            if(self->searching){
                int old=self->choice;
                self->refresh();
                if(old>=0&&old<int(self->matches.size()))self->choice=old;
                self->repaint();
            }
        }catch(const std::exception&){/* History suggestions are optional. */}
    });
}
void Tui::update(const TuiStatus& state){
    std::lock_guard lock(p->mu);p->state=state;p->repaint();
}
void Tui::busy(bool running){
    std::lock_guard lock(p->mu);
    p->running=running;p->started=GetTickCount64();p->repaint();
}
void Tui::write(const std::string& text,const std::string& role){
    auto w=screen::wide(text);
    std::lock_guard lock(p->mu);
    p->flow.write(p->log,role,w,GetTickCount64());p->repaint();
}
void Tui::stream(const std::string& text,const std::string& role){
    if(p->flow.push(role,screen::wide(text))&&p->wake)SetEvent(p->wake);
}
bool Tui::skills(const nlohmann::json& catalog,std::string& command,const std::string& feedback){
    std::unique_lock lock(p->mu);
    if(!active()||p->quit)return false;
    auto& ui=p->skillsPanel;
    ui.open(catalog,feedback);
    p->running=false;p->repaint();p->waiting=true;
    p->ready.wait(lock,[&]{return ui.done||p->quit;});
    command=std::move(ui.request);
    if(command.empty()||p->quit){ui={};p->repaint();return false;}
    return true;
}
bool Tui::read(std::string& line,bool hidden,bool modal,std::function<bool()> poll){
    std::unique_lock lock(p->mu);
    if(!active()||p->quit)return false;
    p->pause=false;p->running=false;p->waiting=true;p->repaint();p->ready.notify_all();
    p->modal=modal||hidden;p->hidden=hidden;p->note.clear();
    if(p->modal){
        p->preview=-1;
        p->closeList();
        p->saved=std::move(p->draft);p->draft={};p->log.anchor=-1;
    }else if(!p->queue.empty()){
        p->receive(std::move(p->queue.front()));p->queue.pop_front();
    }
    auto done=[&]{return !p->waiting||p->quit;};
    while(poll&&!p->ready.wait_for(lock,std::chrono::milliseconds(400),done)){
        // Poll on the session thread. Emitting a notice takes the UI lock again.
        lock.unlock();
        if(!poll())poll={};
        lock.lock();
    }
    p->ready.wait(lock,done);
    if(p->modal){p->draft=std::move(p->saved);p->modal=p->hidden=false;p->repaint();}
    if(p->quit)return false;
    line=screen::utf(p->answer);p->answer.clear();
    return true;
}
}

