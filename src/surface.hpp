// Included in nil::screen after the shared terminal primitives.
// No input events, terminal handles, credentials or commands in a layout.
struct StatusWidget {
    W title,literal;
    string field;
    explicit StatusWidget(const nlohmann::json& spec){
        ui::validate(spec);
        title=flat(wide(spec.at("title")));
        literal=flat(wide(spec.value("text","")));
        field=spec.value("field","");
    }
    W format(const TuiStatus& state,bool running,size_t pending)const{
        W result=title+L" ";
        if(field=="clock"){
            SYSTEMTIME clock{};GetLocalTime(&clock);
            result+=to_wstring(clock.wHour)+L":"+(clock.wMinute<10?L"0":L"")+to_wstring(clock.wMinute);
        }else if(field=="queue")result+=to_wstring(pending);
        else if(field=="session")result+=wide(state.session);
        else if(field=="project"){
            W path=wide(state.cwd);
            result+=path.substr(path.find_last_of(L"\\/")+1);
        }else if(field=="usage")result+=wide(state.footer);
        else if(field=="model")result+=wide(state.model);
        else if(field=="thinking")result+=wide(state.thinking);
        else if(field=="activity")result+=running?wide(state.status):L"就绪";
        else result+=literal;
        return flat(result);
    }
};

struct Surface {
    using J=nlohmann::json;
    string id="nil-rescue",revision;
    W title=L"Nil",name=L"应急视图",prompt;
    W user=L"你",assistant=L"Nil",tool=L"工具";
    vector<W> welcome{L"/ui      选择主界面",L"/skills  管理本地能力",L"/help    查看命令和快捷键"};
    ui::Strings order=ui::order,fields;
    bool compact=false,left=false,native=false;
    int side=0,threshold=96,inputRows=0;
    vector<std::pair<W,W>> palette;
    vector<std::pair<int,string>> keys;
    vector<StatusWidget> sampleWidgets;

    static W rgb(const string& hex,bool background){
        auto value=std::stoul(hex.substr(1),nullptr,16);
        return (background?L"\x1b[48;2;":L"\x1b[38;2;")+to_wstring(value>>16)+
            L";"+to_wstring((value>>8)&255)+L";"+to_wstring(value&255)+L"m";
    }
    static Surface parse(const J& row){
        const auto& u=row.at("ui");
        ui::validate(u);
        Surface view;
        view.id=row.at("id");
        view.revision=row.at("revision");
        if(u.value("role","main")=="widget"){
            view.sampleWidgets.emplace_back(u);
            return view;
        }
        view.name=flat(wide(row.value("description",view.id)));
        view.title=wide(u.value("title","Nil"));
        view.prompt=wide(u.at("prompt"));
        view.order=u.value("layout",ui::order);
        view.compact=u.value("compact",false);
        view.native=u.contains("entry");
        view.inputRows=u.value("inputRows",0);
        auto labels=u.value("labels",J::object());
        view.user=wide(labels.value("user","你"));
        view.assistant=wide(labels.value("assistant","Nil"));
        view.tool=wide(labels.value("tool","工具"));
        if(u.contains("welcome")){
            view.welcome.clear();
            for(auto& line:u.at("welcome"))view.welcome.push_back(wide(line));
        }
        if(u.contains("sidebar")){
            const auto& bar=u.at("sidebar");
            view.side=bar.value("width",26);
            view.left=bar.value("side","right")=="left";
            view.threshold=max(bar.value("minColumns",96),view.side+36);
            view.fields=bar.value("fields",ui::sidebarFields);
        }
        if(u.contains("bindings"))for(const auto& [key,action]:u.at("bindings").items())
            view.keys.emplace_back(VK_F1-1+std::stoi(key.substr(1)),action.get<string>());
        if(u.contains("theme")){
            const auto& theme=u.at("theme");
            auto mapColor=[&](const string& key,const W& base,bool back=false){
                if(!theme.contains(key))return;
                auto tint=rgb(theme.at(key),back);
                if(tint!=base)view.palette.emplace_back(base,tint);
            };
            mapColor("background",bg,true);mapColor("panel",panel,true);
            mapColor("selection",selected,true);mapColor("text",ink);
            mapColor("accent",mint);mapColor("dim",muted);mapColor("secondary",sky);
            mapColor("warning",gold);mapColor("error",red);
        }
        return view;
    }

    void style(Log& log)const{
        if(log.compact==compact&&log.userLabel==user&&log.assistantLabel==assistant&&log.toolLabel==tool)return;
        log.compact=compact;log.userLabel=user;log.assistantLabel=assistant;log.toolLabel=tool;
        log.cols=0;
    }

    W colorize(const W& line)const{
        if(palette.empty())return line;
        W out;size_t start=0;
        for(auto pos=line.find(27);pos!=W::npos;pos=line.find(27,pos+1)){
            for(const auto& [source,dest]:palette)if(line.compare(pos,source.size(),source)==0){
                out.append(line,start,pos-start).append(dest);
                start=pos+source.size();
                break;
            }
        }
        return out.append(line,start,W::npos);
    }
    static int visibleWidth(const W& line){
        int cellsUsed=0;
        for(int i=0;i<int(line.size());){
            if(line[i]==27){
                auto end=line.find(L'm',i);
                if(end==W::npos)break;
                i=int(end+1);
            }else{cellsUsed+=cells(point(line,i));i=next(line,i);}
        }
        return cellsUsed;
    }
    vector<W> rail(int height,const TuiStatus& status,bool busy,size_t queued)const{
        vector<W> rows(height,panel+W(side,' '));
        auto line=[&](int y,const W& s,const W& color){
            if(y>=height)return;
            W value=clip(flat(s),side-4);
            rows[y]=panel+L"  "+color+value+W(max(0,side-width(value)-2),' ');
        };
        line(0,title,mint+bold);
        int n=2;
        for(auto& field:fields){
            if(n>=height-1)break;
            W key,value;
            if(field=="project"){
                key=L"项目";value=wide(status.cwd);
                value=value.substr(value.find_last_of(L"\\/")+1);
            }else if(field=="model"){key=L"模型";value=wide(status.model);}
            else if(field=="thinking"){key=L"推理";value=wide(status.thinking);}
            else if(field=="session"){key=L"会话";value=wide(status.session);}
            else if(field=="activity"){key=L"状态";value=busy?wide(status.status):L"就绪";}
            else if(field=="queue"){key=L"待发送";value=to_wstring(queued);}
            else if(field=="clock"){
                SYSTEMTIME t{};GetLocalTime(&t);key=L"本地时间";
                value=to_wstring(t.wHour)+L":"+(t.wMinute<10?L"0":L"")+to_wstring(t.wMinute);
            }else{key=L"用量";value=wide(status.footer);}
            line(n++,key,muted);
            if(field=="usage"){
                while(!value.empty()&&n<height){
                    auto part=footerRow(value,side-4,n+1==height);
                    line(n++,part,ink);
                }
            }else line(n++,value,ink);
            ++n;
        }
        return rows;
    }

    Frame compose(Frame body,int mainWidth,int sideWidth,const TuiStatus& state,bool busy,size_t queued)const{
        int h=int(body.rows.size());
        if(!body.historyEnd)return body;
        Frame frame;
        frame.background=colorize(bg);frame.x=body.x;
        frame.rows.reserve(h);
        auto append=[&](int first,int last){
            if(first<=body.y&&body.y<last)frame.y=int(frame.rows.size())+body.y-first;
            for(int i=first;i<last;++i)
                frame.rows.emplace_back(palette.empty()?std::move(body.rows[i]):colorize(body.rows[i]));
        };
        for(const auto& region:order){
            if(region=="header")append(0,1);
            if(region=="history")append(1,body.historyEnd);
            if(region=="status")append(body.statusStart,body.inputStart);
            if(region=="input"){append(body.historyEnd,body.statusStart);append(body.inputStart,h-1);}
            if(region=="keys")append(h-1,h);
        }
        if(sideWidth){
            auto bar=rail(h,state,busy,queued);
            for(int i=0;i<h;++i){
                auto& row=frame.rows[i];
                if(left)row=colorize(bar[i])+reset+frame.background+row;
                else row+=W(max(0,mainWidth-visibleWidth(row)),' ')+reset+colorize(bar[i]);
            }
            if(left)frame.x+=side;
        }
        return frame;
    }
};
