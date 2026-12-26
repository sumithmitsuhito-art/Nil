// Included inside nil::screen after the grapheme helpers and palette.
namespace rich {
using Text=std::wstring_view;
struct Block {
    wchar_t marker=0;
    size_t count=0;
    int number=0;
    W language;
};
Block advance(const Block& before,Text s){
    Block after=before;
    if(before.marker)++after.number;
    auto start=s.find_first_not_of(L' ');
    if(start>3||(s[start]!='`'&&s[start]!='~'))return after;
    s.remove_prefix(start);
    size_t n=1;
    while(n<s.size()&&s[n]==s.front())++n;
    if(n<3)return after;
    auto name=s.substr(n);
    name.remove_prefix(min(name.size(),name.find_first_not_of(L' ')));
    if(before.marker){
        if(s.front()==before.marker&&n>=before.count&&name.empty())return {};
        return after;
    }
    if(s.front()=='`'&&name.find(L'`')!=Text::npos)return {};
    W language(name.substr(0,min(size_t(32),name.find(L' '))));
    for(auto& c:language)if(c>='A'&&c<='Z')c+=32;
    return {s.front(),n,1,language};
}

// Keep escapes out of the string measured by wrap(). Each run owns its
// foreground and weight so a viewport can begin on any continuation row.
struct Styled {
    W text;
    struct Run {size_t end;W color;};
    vector<Run> runs;
    void add(Text s,const W& color){
        if(s.empty())return;
        text+=s;
        if(!runs.empty()&&runs.back().color==color)runs.back().end=text.size();
        else runs.push_back({text.size(),color});
    }
    void emit(vector<W>& cache,int room,const W& prefix,const W& continuation)const{
        size_t run=0;
        for(auto row:wrap(text,room)){
            W out=row.begin&&!continuation.empty()?continuation:prefix;
            for(size_t i=row.begin;i<size_t(row.end);){
                while(runs[run].end<=i)++run;
                auto end=min(runs[run].end,size_t(row.end));
                out+=L"\x1b[22m";
                out+=runs[run].color;
                out.append(text,i,end-i);
                i=end;
            }
            cache.push_back(std::move(out));
        }
    }
};
void inlineText(Styled& out,Text s,const W& base){
    // Leave unfinished spans literal until the closing delimiter streams in.
    size_t plain=0;
    for(size_t i=0;i<s.size();){
        bool code=s[i]=='`';
        if(!code&&s.substr(i,2)!=L"**"){++i;continue;}
        size_t length=code?1:2;
        while(code&&i+length<s.size()&&s[i+length]=='`')++length;
        auto close=s.find(s.substr(i,length),i+length);
        if(close==Text::npos||close==i+length){i+=length;continue;}
        out.add(s.substr(plain,i-plain),base);
        out.add(s.substr(i+length,close-i-length),code?gold:bold+ink);
        plain=i=close+length;
    }
    out.add(s.substr(plain),base);
}
bool digit(wchar_t c){return c>='0'&&c<='9';}
bool word(wchar_t c){
    return digit(c)||c=='_'||(c>='a'&&c<='z')||(c>='A'&&c<='Z');
}
void syntax(Styled& out,Text s,const W& language){
    static constexpr Text keywords=L" if else for while do break continue switch case default return "
        L"let def fn var const static import from as include using class struct enum namespace "
        L"true false null nullptr True False None try catch except finally throw new public private "
        L"function async await yield export void int string bool auto echo print param ";
    bool hash=language==L"py"||language==L"python"||language==L"sh"||language==L"bash"||
              language==L"yaml"||language==L"ps1"||language==L"powershell";
    for(size_t i=0;i<s.size();){
        auto begin=i;
        auto c=s[i++];
        const W* color=&ink;
        if((hash&&c=='#')||(!hash&&c=='/'&&i<s.size()&&s[i]=='/')){
            color=&muted;i=s.size();
        }else if(c=='"'||c=='\''){
            color=&mint;
            while(i<s.size()){
                auto ch=s[i++];
                if(ch==c)break;
                if(ch=='\\'&&i<s.size())++i;
            }
        }else if(word(c)){
            while(i<s.size()&&word(s[i]))++i;
            if(digit(c))color=&gold;
            else if(i-begin<=12&&keywords.find(L" "+W(s.substr(begin,i-begin))+L" ")!=Text::npos)color=&sky;
        }
        out.add(s.substr(begin,i-begin),*color);
    }
}

W diffColor(Text s,const W& base){
    if(s.substr(0,2)==L"@@"||s.substr(0,5)==L"diff ")return bold+sky;
    if(!s.empty()&&s.front()=='+')return mint;
    if(!s.empty()&&s.front()=='-')return red;
    return base;
}
void answer(vector<W>& cache,const Block& block,const W& line,int pad,int cols){
    Text s=line;
    auto after=advance(block,s);
    int room=max(2,cols-pad-1);
    W prefix(pad,' ');
    W continuation;
    Styled out;
    if(block.marker||after.marker){
        prefix=panel+prefix+muted;
        if(!block.marker||!after.marker){
            out.add(s,sky+bold);
        }else{
            if(room>=32){
                W number=to_wstring(block.number);
                W gutter=W(max(0,3-int(number.size())),' ')+number+L" │ ";
                prefix+=gutter;
                continuation=panel+W(pad+gutter.size()-2,' ')+muted+L"│ ";
                room-=int(gutter.size());
            }else if(room>=6){prefix+=L"│ ";room-=2;}
            if(block.language==L"diff"||block.language==L"patch")out.add(s,diffColor(s,ink));
            else if(s.size()>8192||block.language==L"text"||block.language==L"txt")out.add(s,ink);
            else syntax(out,s,block.language);
        }
    }else{
        W color=ink;
        auto heading=s.find_first_not_of(L'#');
        if(heading>=1&&heading<=6&&heading<s.size()&&s[heading]==' '){
            color=bold+(heading==1?mint:sky);
            s.remove_prefix(heading+1);
        }else if(s.substr(0,2)==L"> "&&room>=5){
            prefix+=muted+L"│ ";room-=2;color=muted;s.remove_prefix(2);
        }else{
            auto start=s.find_first_not_of(L' ');
            if(start<s.size()){
                Text item=s.substr(start);
                size_t n=0;
                while(n<item.size()&&digit(item[n]))++n;
                bool bullet=item.substr(0,2)==L"- "||item.substr(0,2)==L"* "||item.substr(0,2)==L"+ ";
                if(bullet||(n&&item.substr(n,2)==L". ")){
                    int indent=int(start+n+2);
                    if(indent+3<=room){
                        W label=bullet?L"• ":W(item.substr(0,n+2));
                        prefix+=mint+W(start,' ')+label;
                        continuation=W(pad+indent,' ');
                        room-=indent;s.remove_prefix(indent);
                    }
                }else if(start==0)color=diffColor(s,ink);
            }
        }
        if(s.size()>8192)out.add(s,color);
        else inlineText(out,s,color);
    }
    out.emit(cache,room,prefix,continuation);
}
}

struct Line {
    string role;
    W text;
    bool first=false;
    rich::Block block;
    size_t row=0;
};
struct Log {
    std::deque<Line> lines;
    vector<W> cache;
    int cols=0,anchor=-1,page=1;
    size_t cached=0,units=0,turn=0;
    bool changed=true;
    bool thinking=true,details=true;
    bool compact=false;
    W userLabel=L"你",assistantLabel=L"Nil",toolLabel=L"工具";
    void toggle(bool& visible){
        visible=!visible;
        cols=0;
    }
    void add(const string& role,const W& text){
        if(text.empty())return;
        changed=true;
        if(lines.empty()||lines.back().role!=role||role=="user"||role=="tool_start"){
            if(!lines.empty()&&lines.back().text.empty())lines.pop_back();
            if(role=="user")turn=lines.size();
            lines.push_back({role,L"",true});
        }
        for(auto c:text){
            auto& l=lines.back();
            if(c==13)continue;
            if(c==10){
                auto nextBlock=role=="assistant"?rich::advance(l.block,l.text):rich::Block{};
                lines.push_back({role,L"",false,std::move(nextBlock)});
            }else if(c==9){l.text+=L"    ";units+=4;}
            else{l.text+=c;++units;}
        }
        // Only trim prior turns. A single streamed response can exceed the history budget.
        if(turn&&(lines.size()>16000||units>2000000)){
            while(turn&&(lines.size()>12000||units>1500000)){
                units-=lines.front().text.size();lines.pop_front();
                --turn;
            }
            lines.front().first=true;
            cached=0;cache.clear();
            if(anchor>=0)anchor=0;
        }
    }
    // Cache complete logical lines. Only the unfinished tail changes while streaming.
    void layout(int w){
        if(!changed&&w==cols)return;
        invalidateTail();
        size_t pinned=lines.size();
        if(w!=cols){
            // Preserve the logical line under the viewport when folding or resizing.
            if(anchor>=0&&cached){
                pinned=0;
                while(pinned<cached&&lines[pinned+1].row<=size_t(anchor))++pinned;
            }
            cols=w;cached=0;cache.clear();
        }
        int pad=cols>=30?3:1;
        for(size_t i=cached;i<lines.size();++i){
            auto& l=lines[i];
            l.row=cache.size();
            if(i==pinned)anchor=int(l.row);
            render(l,pad,i+1<lines.size());
            if(i+1<lines.size()){cached=i+1;fixed=cache.size();}
        }
        changed=false;
    }
    void render(const Line& l,int pad,bool complete){
        const auto& role=l.role;
        bool thought=role=="thinking",detail=role=="tool_input"||role=="tool_result";
        bool status=role=="tool_ok"||role=="tool_fail";
        if(detail&&!details)return;
        W indent(pad,' ');
        if(l.first&&!status&&role!="usage"){
            if(!compact&&!cache.empty()&&!detail&&role!="usage")cache.emplace_back();
            int labelRoom=max(1,cols-pad-1);
            W label=role=="user"?sky+clip(userLabel,labelRoom):role=="assistant"?mint+clip(assistantLabel,labelRoom):
                thought?muted+(thinking?L"思考":L"思考 · 已折叠"):
                role=="tool"||role=="tool_start"?gold+clip(toolLabel,cols>=30?max(1,labelRoom-20):labelRoom):
                detail?muted+(role=="tool_input"?L"参数":L"结果"):
                role=="error"?red+L"错误":muted+L"系统";
            W hint=thought?L"Ctrl+T":role=="tool_start"?L"Ctrl+O":L"";
            W action=thought?(thinking?L"折叠":L"展开"):(details?L"折叠详情":L"展开详情");
            if(!hint.empty()&&cols>=30)label+=muted+L"   "+hint+L" "+action;
            if(thought&&!thinking&&cols<30)label=muted+L"思考 …";
            W lead=indent;
            if(!compact&&cols>=30&&(role=="assistant"||role=="user"))
                lead=(role=="assistant"?mint:sky)+L" ▌ ";
            cache.push_back(lead+bold+label);
        }
        if((thought&&!thinking)||(!complete&&l.text.empty()))return;
        if(role=="assistant")return rich::answer(cache,l.block,l.text,pad,cols);
        W color=ink;
        if(role=="error"||role=="tool_fail")color=red+bold;
        else if(role=="tool_ok")color=mint+bold;
        else if(role=="tool_start")color=gold+bold;
        else if(role=="usage")color=sky;
        else if(thought||role=="system"||role=="tool")color=muted;
        if(role=="system"||role=="tool_result")color=rich::diffColor(l.text,color);
        if(thought||detail){indent+=muted+L"│ ";pad+=2;}
        W prefix=(detail?panel:L"")+indent+color;
        for(auto r:wrap(l.text,max(2,cols-pad-1)))cache.push_back(prefix+l.text.substr(r.begin,r.end-r.begin));
    }
    size_t fixed=0;
    void invalidateTail(){changed=true;cache.resize(cached?fixed:0);}
    void scroll(int amount){
        int end=max(0,int(cache.size())-page);
        anchor=max(0,(anchor<0?end:anchor)+amount);
        if(anchor>=end)anchor=-1;
    }
};

