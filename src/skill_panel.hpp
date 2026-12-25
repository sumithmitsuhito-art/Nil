// Included inside nil::screen. The console thread owns all navigation and emits
// one command at a time. Only the main thread talks to the skill registry.
struct SkillPanel {
    using J=nlohmann::json;
    enum Page {List,Actions,Tools,Templates,Name,Import,Editor,Confirm,Report,Versions};
    struct Action {W title;string op;W warning;};
    Page page=List,previous=List,returnTo=List;
    bool active=false,done=false,yes=false;
    J entries,settings;
    string id,request,last;
    W heading,report,note;
    Action pending;
    vector<Action> actions;
    vector<string> ids;
    Draft search,entry;
    vector<Draft> fields;
    bool uiEditor=false,inspectLayout=false;
    Surface sample;
    J layoutValue(){
        auto config=J::parse(utf(fields.at(2).text));
        ui::validate(config);
        return config;
    }
    int index=0,choice=0,field=0,scroll=0,limit=0,pageSize=1,cols=20;

    static W text(const J& data,const string& key){
        auto i=data.find(key);
        if(i==data.end()||i->is_null())return {};
        return wide(i->is_string()?i->get<string>():i->dump(-1,' ',false,J::error_handler_t::replace));
    }
    static W status(const J& row){
        W s=row.value("revision","").empty()?L"未发布":row.value("disabled",false)?L"禁用":
            row.value("isWidget",false)?(row.value("loaded",false)?L"挂件开启":L"挂件关闭"):
            row.value("isUI",false)?(row.value("selected",false)?L"主界面":L"可选界面"):
            row.value("loaded",false)?L"已加载":L"已保存";
        if(row.contains("draft"))s+=L" · 草稿";
        if(row.value("locked",false))s+=L" · 锁定";
        return s;
    }
    static W level(const J& row){
        if(row.value("revision","").empty())return L"";
        return text(row,"priority")+(row.contains("pin")?L" 固定":L" 自动");
    }
    static W scope(const J& row){return row.value("scope","")=="global"?L"全局":L"项目";}
    W detail(const J& row) const{
        W s=wide(id)+L"   "+level(row)+L"   "+status(row)+L"\n";
        s+=text(row,"description")+L"\n";
        if(!row.value("revision","").empty()){
            s+=L"启动  ";
            s+=row.value("disabled",false)?L"已禁用":row.value("priority","")=="P0"?L"自动加载":
                row.value("priority","")=="P1"?L"可按需加载":L"手动加载";
            s+=L"    使用 "+text(row,"uses")+L" 次   近十会话 "+text(row,"recent")+
                L" 次   闲置 "+text(row,"idle")+L" 个会话\n";
            s+=text(row,"reason")+L"\n版本  "+text(row,"revision")+L"\n";
        }
        s+=L"范围  "+scope(row)+L"  "+text(row,"scope");
        if(row.contains("source"))s+=L"\n来源  "+text(row,"source");
        if(row.contains("draft"))s+=L"\n草稿  "+text(row,"draft");
        return s;
    }
    void filter(){
        ids.clear();index=0;
        for(auto it=entries.begin();it!=entries.end();++it){
            const auto& r=*it;
            W hay=wide(it.key())+L" "+level(r)+L" "+status(r)+L" "+scope(r)+L" "+
                text(r,"description")+L" "+text(r,"scope")+L" "+text(r,"source")+L" "+text(r,"reason");
            if(r.value("recent",0)>0)hay+=L" 最近使用";
            if(!contains(hay,search.text))continue;
            if(it.key()==id)index=int(ids.size());
            ids.push_back(it.key());
        }
        id=ids.empty()?"":ids[index];
    }
    void menu(Page target){
        page=target;actions.clear();choice=scroll=0;note.clear();
        auto add=[&](W title,string op,W warning={}){
            actions.push_back({std::move(title),std::move(op),std::move(warning)});
        };
        if(target==Tools){
            add(L"新建 Skill",":new");add(L"导入本地目录",":import");
            for(auto key:{"create","update","persist","grading"}){
                bool on=settings.value(key,true);
                W label=string(key)=="create"?L"自动创建":string(key)=="update"?L"自动改版":
                    string(key)=="persist"?L"自动持久化":L"按频率分级";
                add((on?L"关闭":L"开启")+label,"settings "+string(key)+(on?" off":" on"),L"修改本体的自主策略");
            }
            return;
        }
        if(target==Templates){
            auto cmd="new "+utf(entry.text);
            add(L"提示词 · 支持 {{args}}",cmd+" prompt");add(L"说明 · SKILL.md",cmd);
            add(L"工具 · 包含可执行脚本",cmd+" tool");add(L"界面 · 主布局和主题",cmd+" ui");
            add(L"挂件 · 状态栏",cmd+" widget");return;
        }
        const auto& r=entries.at(id);
        if(target==Versions){
            for(auto& rev:r.at("history")){
                auto hash=rev.get<string>();
                bool current=hash==r.value("revision","");
                add((current?L"当前  ":L"回滚  ")+wide(hash),current?"":"rollback "+id+" "+hash,
                    L"切换到此版本，保留历史记录");
            }
            std::reverse(actions.begin(),actions.end());return;
        }
        bool published=!r.value("revision","").empty(),draft=r.contains("draft");
        bool loaded=r.value("loaded",false),locked=r.value("locked",false),disabled=r.value("disabled",false);
        if(draft){
            add(L"编辑内容与界面","draft "+id);
            add(L"检查草稿","check "+id);add(L"比较差异","diff "+id);
            add(L"运行测试","test "+id,L"将执行草稿里的本地测试，请先核对来源与代码");
            add(L"应用草稿","apply "+id,L"将执行本地测试，发布并切换版本，请先核对差异");
        }
        add(L"查看详情",":details");
        if(published){
            add(L"查看说明与清单","inspect "+id);
            bool view=r.value("isUI",false)&&!r.value("isWidget",false),current=r.value("selected",false);
            if(!disabled&&!view)add(loaded?L"本次卸载":L"本次加载",(loaded?"unload ":"load ")+id);
            if(!view){
            add(L"固定 P0 · 启动加载","pin "+id+" P0",L"下次启动将自动加载");
            add(L"固定 P1 · 按需加载","pin "+id+" P1");add(L"固定 P2 · 手动加载","pin "+id+" P2");
            add(L"恢复自动分级","auto "+id);
            }
            if(!draft)add(L"编辑 · 创建草稿","edit "+id);
            add(L"历史与回滚",":versions");
            add(locked?L"解除版本锁":L"锁定版本",(locked?"unlock ":"lock ")+id,locked?L"允许自动改版":L"");
            if(!current)add(disabled?L"启用":L"禁用",(disabled?"enable ":"disable ")+id,disabled?L"恢复此范围的可用性":L"撤下此范围的能力");
            bool global=r.value("scope","")=="global";
            add(global?L"仅当前项目使用":L"设为全局","scope "+id+(global?" project":" global"),L"将改变其他项目可见的 Skill");
            if(view&&!disabled){
                add(L"查看界面定义 · F6 可预览","ui "+id);
                if(!current&&!r.value("nativeView",false))add(L"切换界面","ui "+id+" select",L"将启用该界面并固定为 P0");
                if(r.value("nativeView",false))add(L"原生程序 · 使用 /ui run "+wide(id),":details");
            }
            if(!draft){
                add(L"从本地来源更新","update "+id,L"将读取原目录并建立候选版本");
                if(!current)add(L"解除登记","remove "+id,L"从列表移除，保留仓库与历史");
            }
        }
        if(draft)add(L"撤下草稿","discard "+id,L"将解除当前草稿关联");
    }
    void show(W title,W body,Page back){
        heading=std::move(title);report=std::move(body);scroll=0;returnTo=back;page=Report;
    }
    void open(const J& data,const string& feedback){
        entries=data.value("skills",J::object());settings=data.value("settings",J::object());
        active=true;done=false;note.clear();request.clear();
        auto result=J::parse(feedback,nullptr,false);
        if(last.empty()){filter();return;}
        bool ok=result.is_object()&&result.value("ok",true);
        if(ok&&result.contains("id"))id=result.value("id",id);
        if(ok&&page!=Tools)search={};
        filter();
        if(!ok){
            show(L"操作未完成",wide(feedback),page);return;
        }
        if(last=="draft"){
            uiEditor=result.contains("ui");
            inspectLayout=false;
            fields.assign(uiEditor||result.contains("prompt")?3:2,Draft{});
            field=0;int i=0;
            for(string key:{"description","instructions","prompt"})
                if(i<int(fields.size()))fields[i++].set(text(result,key));
            if(uiEditor)fields[2].set(wide(result.at("ui").dump(2)));
            page=Editor;return;
        }
        if(page==Tools)menu(Tools);
        else if(!id.empty())menu(Actions);
        else page=List;
        if(last=="diff")show(L"草稿差异",text(result,"diff").empty()?L"无差异":text(result,"diff"),page);
        else if(last=="inspect"||last=="check"||last=="test"||last=="ui"){
            W body;
            if(result.contains("manifest"))body=text(result.at("manifest"),"instructions")+L"\n";
            show(heading,body+wide(feedback),page);
        }else note=heading+L" · 已完成";
    }
    void send(const Action& a){
        heading=a.title;
        if(a.op==":back"){menu(Actions);return;}
        last=a.op.substr(0,a.op.find(' '));
        request="/skills "+a.op;done=true;
    }
    void run(const Action& a){
        if(a.op.empty())return;
        if(a.op==":new"||a.op==":import"){entry={};page=a.op==":new"?Name:Import;return;}
        if(a.op==":details"){show(a.title,detail(entries.at(id)),Actions);return;}
        if(a.op==":versions"){menu(Versions);return;}
        if(!a.warning.empty()){
            pending=a;previous=page;page=Confirm;yes=false;return;
        }
        send(a);
    }
    Draft* editor(){
        if(page==List)return &search;
        if(page==Name||page==Import)return &entry;
        return page==Editor?&fields[field]:nullptr;
    }
    void paste(const W& value){
        if(done||inspectLayout)return;
        if(auto d=editor()){
            d->insert(page==Editor&&field>0?value:flat(value));
            if(page==List)filter();
            note.clear();
        }
    }
    void back(){
        switch(page){
        case List: if(search.text.empty())done=true;else{search={};filter();}break;
        case Templates: page=Name;break;
        case Versions: menu(Actions);break;
        case Editor: run({L"退出编辑",":back",L"放弃尚未写入草稿的内容"});break;
        case Confirm: page=previous;break;
        case Report: page=returnTo;break;
        default: page=List;break;
        }
    }
    void key(int k,wchar_t c,bool ctrl=false,bool shift=false){
        if(done)return;
        if(inspectLayout){
            if(k==VK_ESCAPE||k==VK_F5||k==VK_RETURN||ctrl&&k=='C')inspectLayout=false;
            return;
        }
        note.clear();
        if(k==VK_ESCAPE||ctrl&&k=='C'){back();return;}
        int dir=k==VK_UP?-1:k==VK_DOWN?1:k==VK_PRIOR?-pageSize:k==VK_NEXT?pageSize:0;
        bool enter=k==VK_RETURN&&!ctrl&&!shift&&c!=10;
        if(page==Report){
            if(enter)back();
            else scroll=std::clamp(scroll+dir,0,limit);
            return;
        }
        if(page==Confirm){
            if(k==VK_LEFT||k==VK_RIGHT||k==VK_TAB)yes=!yes;
            if(enter){page=previous;if(yes)send(pending);}
            return;
        }
        if(page==List){
            if(ctrl&&k=='N'||k==VK_F2){entry={};page=Name;return;}
            if(k==VK_TAB){menu(Tools);return;}
            if(dir&&!ids.empty()){
                index=std::clamp(index+dir,0,int(ids.size())-1);id=ids[index];return;
            }
            if(enter){
                if(id.empty()){page=Name;entry=search;}
                else menu(Actions);
                return;
            }
        }else if(page==Name&&enter){
            const auto& s=entry.text;
            if(s.empty()||s.size()>63||s[0]<'a'||s[0]>'z'||
               s.find_first_not_of(L"abcdefghijklmnopqrstuvwxyz0123456789_-")!=W::npos){
                note=L"请以小写字母开头，仅使用 a-z 0-9 _ -，最多 63 字符";return;
            }
            if(entries.contains(utf(s))){note=L"此名称已存在";return;}
            menu(Templates);return;
        }else if(page==Import&&enter){
            if(entry.text.empty()){note=L"请输入本地目录";return;}
            run({L"导入本地目录","import "+utf(entry.text),L"复制到本体草稿目录，不修改原目录"});return;
        }else if(page==Editor){
            if(k==VK_TAB){field=(field+(shift?-1:1)+int(fields.size()))%int(fields.size());return;}
            if(uiEditor&&k==VK_F5){
                try{
                    auto value=layoutValue();
                    sample=Surface::parse({{"id",id},{"revision","draft"},{"ui",value}});
                    inspectLayout=true;
                }catch(const std::exception& e){note=wide(e.what());field=2;}
                return;
            }
            if(ctrl&&k=='S'){
                J obj={{"description",utf(fields[0].text)},{"instructions",utf(fields[1].text)}};
                if(uiEditor){
                    try{obj["ui"]=layoutValue();}
                    catch(const std::exception& e){note=wide(e.what());field=2;return;}
                }else if(fields.size()==3)obj["prompt"]=utf(fields[2].text);
                run({L"保存草稿","write "+id+" "+obj.dump(),L"保存到草稿，尚不发布"});return;
            }
            if(k==VK_RETURN||ctrl&&k=='J'){
                if(field)paste(L"\n");else field=1;
                return;
            }
            if(dir){fields[field].vertical(cols,dir);return;}
        }else if(!editor()){
            if(actions.empty())return;
            choice=std::clamp(choice+dir,0,int(actions.size())-1);
            if(enter)run(actions[choice]);
            return;
        }
        auto& d=*editor();
        int& p=d.pos;auto& t=d.text;
        if(k==VK_HOME||ctrl&&k=='A')p=!p||ctrl?0:int(t.rfind(L'\n',p-1)+1);
        else if(k==VK_END||ctrl&&k=='E'){
            auto e=t.find(L'\n',p);p=ctrl||e==W::npos?int(t.size()):int(e);
        }
        else if(k==VK_LEFT)p=ctrl?wordLeft(t,p):prev(t,p);
        else if(k==VK_RIGHT)p=ctrl?wordRight(t,p):next(t,p);
        else if(k==VK_BACK)d.replace(ctrl?wordLeft(t,p):prev(t,p),p);
        else if(k==VK_DELETE)d.replace(p,ctrl?wordRight(t,p):next(t,p));
        else if(ctrl&&k=='U')d={};
        else if(c>=32&&c!=127)paste(W(1,c));
        if(page==List)filter();
    }
    Frame draw(int w,int h){
        Frame f;f.rows.resize(h);
        if(w<12||h<6){f.rows[0]=mint+clip(L"请放大窗口",w);return f;}
        int room=w-2,bottom=h-2;
        auto row=[&](int y,const W& label,W style=ink){
            f.rows[y]=style+L" "+clip(flat(label),room);
        };
        auto item=[&](int y,bool sel,W label){
            row(y,(sel?L"› ":L"  ")+label,sel?selected+mint:ink);
        };
        auto edit=[&](int y,int height,W hint){
            auto& d=*editor();cols=room-2;
            W value=d.text;
            std::replace(value.begin(),value.end(),L'\t',L'→');
            auto rows=wrap(value,cols,true);
            int at=locate(rows,d.pos),start=max(0,at-height+1);
            for(int j=start;j<min(start+height,int(rows.size()));++j){
                auto r=rows[j];
                row(y+j-start,W(j==at?L"› ":L"  ")+(value.empty()?hint:value.substr(r.begin,r.end-r.begin)),
                    panel+(value.empty()?muted:ink));
            }
            f.y=y+at-start;f.x=3+width(value.substr(rows[at].begin,d.pos-rows[at].begin));
        };
        W title=L"Skill 管理",help=L"↑↓ 选择   Enter 打开   Esc 返回",footer;
        if(page==List){
            title+=L"   "+to_wstring(ids.size())+L" 项";
            edit(1,1,L"搜索名称、用途、来源、范围、状态或等级");
            help=L"Enter 操作  Ctrl+N 新建  Tab 更多  Esc 返回";
            int end=bottom;
            if(h>=10&&!id.empty()){
                auto& r=entries.at(id);
                end-=2;
                row(end,wide(id)+L"  "+status(r)+L"  "+level(r)+L"  "+scope(r),panel+mint);
                row(end+1,text(r,"description"),panel+ink);
                footer=text(r,"reason")+L"   Tab 导入与设置";
            }else footer=L"Tab 新建、导入、自动策略";
            pageSize=end-2;
            if(ids.empty())row(2,search.text.empty()?L"暂无 Skill，Enter 创建":L"无匹配，Esc 清空搜索",gold);
            int start=max(0,index-pageSize+1);
            for(int j=start;j<min(start+pageSize,int(ids.size()));++j){
                auto& r=entries.at(ids[j]);int col=std::clamp(w/3,8,28);
                W name=clip(wide(ids[j]),col);
                item(2+j-start,j==index,name+W(col-width(name)+1,' ')+text(r,"priority")+L"  "+status(r)+
                    L"  "+scope(r)+L"  "+text(r,"description"));
            }
        }else if(page==Report){
            title=heading+L"  "+wide(id);
            auto rows=wrap(report,room);
            pageSize=bottom-1;limit=max(0,int(rows.size())-pageSize);scroll=min(scroll,limit);
            for(int j=0;j<pageSize&&scroll+j<int(rows.size());++j){
                auto r=rows[scroll+j];W s=report.substr(r.begin,r.end-r.begin);
                row(j+1,s,!s.empty()&&s[0]=='+'?mint:!s.empty()&&s[0]=='-'?red:ink);
            }
            footer=to_wstring(scroll+1)+L" / "+to_wstring(rows.size());
            help=L"↑↓ 滚动  PgUp/PgDn 翻页  Esc 返回";
        }else if(page==Confirm){
            title=L"确认 · "+pending.title;
            W target=previous==Import?entry.text:previous==Tools?L"本体设置":wide(id);
            if(previous==Versions)target+=L"  "+wide(pending.op.substr(pending.op.rfind(' ')+1));
            row(1,target,sky);
            auto rows=wrap(pending.warning,room);
            for(int j=0;j<min(bottom-2,int(rows.size()));++j){
                auto r=rows[j];row(2+j,pending.warning.substr(r.begin,r.end-r.begin),gold);
            }
            footer=yes?L" 取消›确认":L"›取消 确认";
            help=L"←→ 切换  Enter 选择  Esc 返回";
        }else if(page==Name||page==Import){
            title=page==Name?L"新建 Skill · 名称":L"导入本地 Skill · 目录";
            edit(2,bottom-2,page==Name?L"例如 review-notes":L"输入或粘贴本地目录，不带引号");
            footer=page==Name?L"小写字母开头，支持数字、短横线和下划线":L"请先核对来源，导入后检查草稿";
            help=L"Enter 下一步  Esc 返回";
        }else if(page==Editor){
            title=L"编辑 · "+wide(id);
            row(1,W(field==0?L"[用途]":L" 用途 ")+(field==1?L" [说明]":L"  说明 ")+
                (fields.size()<3?L"":uiEditor?(field==2?L" [界面 JSON]":L"  界面 JSON "):field==2?L" [提示词]":L"  提示词 "),sky);
            edit(2,bottom-2,field==0?L"输入用途":field==1?L"输入说明":uiEditor?L"输入 ui 对象":L"输入提示词，{{args}} 代入调用参数");
            footer=uiEditor?L"F5 预览布局   Ctrl+U 清空当前字段":L"Ctrl+U 清空当前字段  Enter 换行";
            help=L"Tab 切换  Ctrl+S 保存  Esc 返回";
        }else{
            title=page==Tools?L"更多 · 本体管理":page==Templates?L"新建 · "+entry.text:
                (page==Versions?L"版本历史 · ":L"操作 · ")+wide(id);
            int y=1;
            if(page==Actions&&h>=9){
                const auto& r=entries.at(id);
                row(y++,status(r)+L"   "+level(r)+L"   "+scope(r),sky);
                row(y++,text(r,"description"),muted);
            }
            pageSize=bottom-y;
            int start=max(0,choice-pageSize+1);
            for(int j=start;j<min(start+pageSize,int(actions.size()));++j)
                item(y+j-start,j==choice,actions[j].title);
            if(!actions.empty())footer=to_wstring(choice+1)+L"/"+to_wstring(actions.size())+L"  "+actions[choice].warning;
            else footer=L"暂无历史版本";
        }
        row(0,title,panel+mint+bold);
        row(bottom,note.empty()?footer:note,page==Confirm||!note.empty()?gold:muted);
        row(h-1,done?L"处理中…":help,mint);
        return f;
    }
};
