#include "tui.hpp"
#include <windows.h>
#include <algorithm>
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
    {L"/auth",L"加密保存 · temp 临时 · status 状态 · clear 清除"},{L"/permissions",L"查看信任 · trust / revoke"},
    {L"/usage",L"用量统计"},{L"/context",L"上下文"},{L"/compact",L"压缩上下文"},{L"/window",L"上下文窗口"},
    {L"/session",L"当前会话"},{L"/tree",L"会话树"},{L"/show",L"查看节点",true},{L"/fork",L"从节点分支"},
    {L"/clone",L"克隆会话"},{L"/fork-from",L"从其他会话分支",true},{L"/view",L"查看会话 ID",true},
    {L"/name",L"重命名会话",true},{L"/archive",L"归档会话 ID",true},{L"/restore",L"取消归档 ID",true},
    {L"/delete",L"删除会话 ID",true},{L"/export",L"导出路径 .md / .jsonl",true},
    {L"/prompt",L"提示词"},{L"/pwd",L"工作目录"},{L"/rules",L"项目规则"},{L"/reload",L"重新加载"},
    {L"/retry",L"重试"},{L"/skills",L"管理 Skill"},{L"/skill",L"查看 Skill 提示词",true},
    {L"/agents",L"子任务"},{L"/jobs",L"后台命令"},{L"/terminal",L"终端列表"},{L"/diff",L"文件改动"},
    {L"/quit",L"退出 Nil"}
};

#include "richtext.hpp"

struct Frame{vector<W> rows;int x=0,y=0;};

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
    TuiStatus state;
    Log log;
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
            log.add("user",answer);
            pause=answer==L"/auth"||answer==L"/auth temp";
        }
        log.anchor=-1;
    }
    void submit(){
        auto& t=draft.text;
        if(waiting&&!modal&&t.size()&&t[0]=='/'){
            auto cmd=t.substr(0,t.find_last_not_of(L" ")+1);
            if(cmd==L"/model"||cmd==L"/thinking"){
                picker=cmd;
                current=flat(wide(cmd==L"/model"?state.model:state.thinking));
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
        if(!picker.empty())return;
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
        if(skillsPanel.active&&!(ctrl&&k=='V'||shift&&k==VK_INSERT)){
            skillsPanel.key(k,c,ctrl,shift);
            return;
        }
        auto& t=draft.text;auto& p=draft.pos;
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
            if(k==VK_RETURN&&waiting&&(W(cmd.id)==L"/model"||W(cmd.id)==L"/thinking")){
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
    Frame draw(int w,int h){
        if(skillsPanel.active)return skillsPanel.draw(w,h);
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
        W right=activity;
        if(w>=44)right=clip(model,w/3)+(w>=62&&!level.empty()?L" · "+clip(level,8):L"")+L"    "+right;
        int space=w-2*margin-3-width(right);
        if(space>=9){
            if(width(path)>space-5)path=L"…"+path.substr(path.find_last_of(L"\\/")+1);
            path=L"   "+clip(path,space-5);
        }else path.clear();
        f.rows[0]=panel+gap+mint+bold+L"Nil\x1b[22m"+ink+path+
            W(max(0,space-width(path)),' ')+ (running?gold:mint)+right;
        W prompt=flat(wide(state.prompt));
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
        int start=max(0,cursor-count+1);
        int edit=h-1-count;
        W remaining=flat(wide(state.footer));
        int room=w-margin;
        W info=footerRow(remaining,room,h<10);
        W rest=h>=10?footerRow(remaining,room,true):L"";
        int bar=picker.empty()?edit-(h>=7)-!rest.empty():edit;
        auto opts=menu();
        int total=selecting()?max(1,int(matches.size())):int(opts.size());
        int popup=min({total,5,max(0,bar-2)});
        if(!popup&&total&&bar>1)popup=1;
        log.page=bar-popup-1;
        log.invalidateTail();log.layout(w);
        int end=max(0,int(log.cache.size())-log.page);
        int top=log.anchor<0?end:min(log.anchor,end);
        for(int n=0;n<log.page&&top+n<int(log.cache.size());++n)f.rows[1+n]=log.cache[top+n];
        if(!end&&log.page>=9+int(log.cache.size())&&!modal&&!running&&!selecting()){
            int y=3+int(log.cache.size());
            f.rows[y]=gap+mint+clip(L"从这里开始",w-margin);
            int i=0;
            for(auto s:{L"/sessions    查找最近会话",L"@            引用项目路径",L"Ctrl+R       搜索输入历史",L"/help        查看命令和快捷键"})
                f.rows[y+2+i++]=gap+muted+clip(s,w-margin);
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
                if(picker==L"/model"&&room<24&&offset+i<2)label=offset+i?L"Pro":L"Flash";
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
            W title=picker==L"/model"?L"模型":L"推理";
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
            f.rows[edit+n]=panel+gap+mint+(n?W(width(prompt),' '):prompt)+(empty?muted:ink)+s;
        }
        f.y=edit+cursor-start;f.x=margin+width(prompt)+width(input.substr(rows[cursor].begin,pos-rows[cursor].begin));
        W help=modal?L"Enter 确认   Esc 取消":running?L"Esc 中断   Enter 排队   Ctrl+J 换行":
            !opts.empty()?L"↑↓ 选择   Tab 补全   Esc 关闭   "+to_wstring(choice+1)+L"/"+to_wstring(opts.size()):
            L"Enter 发送   Ctrl+J 换行   Ctrl+R 历史   PgUp/PgDn 翻页   Ctrl+D 退出";
        if(draft.lines)help=W(L"Ctrl+P ")+(draft.folded?L"展开":L"折叠")+L"   "+help;
        if(selecting()){
            flags.clear();
            help=W(searching?L"历史 ":L"路径 ")+to_wstring(matches.empty()?0:choice+1)+L"/"+to_wstring(matches.size())+
                L"  ↑↓ 选择   Tab/Enter 插入   Esc 取消";
        }
        f.rows.back()=gap+(note.empty()?muted:gold)+clip(note.empty()?flags+help:note,w-margin);
        return f;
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
        if(!dirty&&!resize)return true;
        auto f=view.draw(w,h);
        W diff;
        for(int i=0;i<h;++i)if(resize||last.rows[i]!=f.rows[i])
            diff+=at(i,0)+reset+bg+f.rows[i]+L"\x1b[K";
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
    std::thread worker;
    explicit Impl(std::function<void()> fn){
        cancel=std::move(fn);
        if(term.active)worker=std::thread([this]{
            try{loop();}catch(...){}
            std::lock_guard lock(mu);quit=true;ready.notify_one();
        });
    }
    ~Impl(){
        {std::lock_guard lock(mu);stop=true;}
        if(worker.joinable())worker.join();
    }
    void loop(){
        ULONGLONG tick=0,retry=0;
        while(true){
            DWORD event=WaitForSingleObject(term.in,12);
            std::unique_lock lock(mu);
            if(stop||quit||event==WAIT_FAILED)break;
            if(pause){
                ready.notify_one();
                ready.wait_for(lock,std::chrono::milliseconds(16));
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
                        if(skillsPanel.active||!picker.empty()||selecting())key(up?VK_UP:VK_DOWN,0);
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
            if(!burst.empty()&&now-burstTime>=16){flushBurst();dirty=true;}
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
            if(!term.paint(*this,dirty||running&&now/200!=tick))break;
            tick=now/200;dirty=false;
        }
    }
};
Tui::Tui(std::function<void()> fn):p(std::make_unique<Impl>(std::move(fn))){}
Tui::~Tui()=default;
bool Tui::active()const{return p->term.active;}
void Tui::sources(Paths paths,std::vector<std::string> history,Remember remember){
    std::lock_guard lock(p->mu);
    p->paths=std::move(paths);p->remember=std::move(remember);
    for(auto& line:history)if(!line.empty()&&!authPrefix(line)&&(!p->remember||p->remember(line)))
        p->history.push_back(screen::wide(line));
    if(p->history.size()>200)p->history.erase(p->history.begin(),p->history.end()-200);
    if(p->picker.empty())p->refresh();
    p->dirty=true;
}
void Tui::update(const TuiStatus& state){
    std::lock_guard lock(p->mu);p->state=state;p->dirty=true;
}
void Tui::busy(bool running){
    std::lock_guard lock(p->mu);
    p->running=running;p->started=GetTickCount64();p->dirty=true;
}
void Tui::write(const std::string& text,const std::string& role){
    auto w=screen::wide(text);
    std::lock_guard lock(p->mu);
    p->log.add(role,w);p->dirty=true;
}
bool Tui::skills(const nlohmann::json& catalog,std::string& command,const std::string& feedback){
    std::unique_lock lock(p->mu);
    if(!active()||p->quit)return false;
    auto& ui=p->skillsPanel;
    ui.open(catalog,feedback);
    p->running=false;p->dirty=true;p->waiting=true;
    p->ready.wait(lock,[&]{return ui.done||p->quit;});
    command=std::move(ui.request);
    if(command.empty()||p->quit){ui={};p->dirty=true;return false;}
    return true;
}
bool Tui::read(std::string& line,bool hidden,bool modal){
    std::unique_lock lock(p->mu);
    if(!active()||p->quit)return false;
    p->pause=false;p->running=false;p->waiting=true;p->dirty=true;
    p->modal=modal||hidden;p->hidden=hidden;p->note.clear();
    if(p->modal){
        p->closeList();
        p->saved=std::move(p->draft);p->draft={};p->log.anchor=-1;
    }else if(!p->queue.empty()){
        p->receive(std::move(p->queue.front()));p->queue.pop_front();
    }
    p->ready.wait(lock,[&]{return !p->waiting||p->quit;});
    if(p->modal){p->draft=std::move(p->saved);p->modal=p->hidden=false;p->dirty=true;}
    if(p->quit)return false;
    line=screen::utf(p->answer);p->answer.clear();
    return true;
}
}

