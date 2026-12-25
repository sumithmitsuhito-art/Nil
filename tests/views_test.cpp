#include "skills.hpp"
#include "../src/tui.cpp"
#include <fstream>
#include <iostream>

namespace nil {
json webPost(Context&,const string&,const json&){throw std::runtime_error("offline");}
string runAgent(Context&,const string&){throw std::runtime_error("unexpected model request");}
}

using namespace nil;

template<class Fn>
static void denied(Fn fn){
    bool failed=false;
    try{fn();}catch(const std::exception&){failed=true;}
    requireSkill(failed,"expected operation to fail");
}

int main(){
    try{
        initData();
        Context c;
        wchar_t program[32768]{};
        GetModuleFileNameW(nullptr,program,32768);
        auto binaries=fs::path(program).parent_path();
        c.root=binaries/"data"/"tmp"/("view-check-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
        c.cwd=c.root/"project";
        fs::create_directories(c.cwd);
        string output;
        c.emit=[&](string s){output+=s;};
        c.session="original";
        c.checkUi=Tui::trial;
        c.state["project"]=c.cwd.u8string();
        c.state["trusted"]=true;
        auto command=[&](string op){
            output.clear();
            requireSkill(skillCommand(c,"/skills "+op),"unknown skill command");
            return json::parse(output);
        };
        initSkills(c);
        auto tools=skillTools(c);
        auto prompt=skillPrompt(c);
        installViews(c);
        auto catalog=availableViews(c);
        auto& list=catalog.at("views");
        requireSkill(list.size()==2&&catalog.at("selected")=="nil-default","missing shipped views: "+output);
        requireSkill(list[0]["id"]=="nil-default"&&list[1]["id"]=="nil-focus","seed order");
        for(auto& v:list){
            auto repo=c.root/"data/skills"/v.at("id").get<string>();
            requireSkill(fs::is_directory(repo/".git"),"expected independent repository");
            auto result=process(repo,{"git","cat-file","-e",v.at("revision").get<string>()+":skill.json"});
            requireSkill(result.code==0,"missing versioned UI manifest");
        }
        installViews(c);
        requireSkill(availableViews(c)==catalog,"startup replaced an installed profile");
        requireSkill(skillPrompt(c)==prompt&&skillTools(c)==tools,"UI entered model context");
        requireSkill(skillCall(c,"skill",{{"action","list"}}).at("skills").empty(),"UI listed to model");
        requireSkill(command("list").at("skills").size()==2,"missing UI in local manager");
        command("new timer widget");
        auto config=command("draft timer").at("ui");
        requireSkill(config.at("role")=="widget","widget template");
        config["field"]="model";
        command("write timer "+json{{"ui",config}}.dump());
        command("apply timer");
        command("pin timer P0");
        denied([&]{selectView(c,"timer");});
        initSkills(c);
        auto widgets=availableViews(c);
        requireSkill(widgets.at("widgets").size()==1&&widgets.at("views").size()==2,"widget autoload");
        requireSkill(skillPrompt(c)==prompt&&skillTools(c)==tools,"widget entered prompt");
        screen::View panel;
        panel.configure(widgets,true);
        panel.state.model="test-value";
        auto rendered=panel.draw(92,19);
        requireSkill(rendered.rows.at(16).find(L"时间 test-value")!=screen::W::npos,"no status widget");
        panel.key(VK_F12,0);
        requireSkill(panel.draw(92,19).rows.at(16).find(L"时间 test-value")==screen::W::npos,"widget in rescue");
        command("disable timer");
        requireSkill(!availableViews(c).contains("widgets"),"disabled widget visible");
        screen::View editor;
        auto& manager=editor.skillsPanel;
        manager.open(command("list"),"");
        manager.id="nil-focus";manager.last="draft";
        manager.open(command("list"),json{{"id","nil-focus"},{"ok",true},{"ui",list[1].at("ui")},{"instructions","notes"}}.dump());
        editor.key(VK_F5,0);
        requireSkill(manager.inspectLayout,"no draft preview");
        auto frame=editor.draw(117,25);
        requireSkill(frame.rows[0].find(L"Focus")!=screen::W::npos,"missing layout");
        editor.key(VK_ESCAPE,27);editor.key(VK_TAB,9);editor.key(VK_TAB,9);
        requireSkill(!manager.inspectLayout&&manager.field==2,"layout editor state lost");
        editor.key('U',21,true);editor.paste(L"{}");
        editor.key('S',19,true);
        requireSkill(!manager.note.empty()&&!manager.done,"invalid ui saved");
        auto example=list.at(1);
        auto trial=[&](json patch){
            json value=example.at("ui");
            value.update(patch);
            denied([&]{Tui::trial(value);});
        };
        trial({{"theme",{{"accent","red"}}}});
        trial({{"layout",{"input","input","keys","status","header"}}});
        trial({{"bindings",{{"F12","tools"}}}});
        trial({{"bindings",{{"F9","/permissions trust"}}}});
        trial({{"sidebar",{{"side","up"}}}});
        trial({{"prompt","\x1b[2J"}});
        trial({{"apiVersion",99}});
        trial({{"title","x\n/auth"}});
        trial({{"inputRows",4294967300LL}});
        // Simulate a user scrolling through a conversation while a command is running.
        screen::View v;
        v.state={"D:\\项目\\示例","deepseek-flash","high","执行 bash","128 tokens",true,"","session-A"};
        v.configure(catalog,true);
        v.waiting=false;v.running=true;v.started=GetTickCount64();
        v.paste(L"编辑中的草稿🙂\n另起一行");
        auto draft=v.draft;
        v.queue.push_back(L"稍后处理");
        for(int i=0;i<100;++i)v.log.add("assistant",L"记录 "+std::to_wstring(i)+L" xxxxxxxxxxxxxxxxxxxxxxxx\n");
        auto text=[](const screen::Frame& f){
            screen::W s;
            for(auto& r:f.rows)s+=r+L"\n";
            return s;
        };
        auto layout=[&](int w,int h){
            auto frame=v.draw(w,h);
            requireSkill(frame.x>=0&&frame.x<w&&frame.y>=0&&frame.y<h&&frame.rows.size()==h,"cursor bounds");
            for(auto& row:frame.rows)
                requireSkill(screen::Surface::visibleWidth(row)<=w,"row overflow "+std::to_string(w)+": "+screen::utf(row));
            return frame;
        };
        auto f=layout(118,32);
        requireSkill(f.y>24&&text(f).find(L"执行 bash")!=screen::W::npos,"default layout");
        v.key(VK_PRIOR,0);
        auto top=v.log.anchor;
        v.key(VK_F6,0);v.key(VK_RIGHT,0);
        auto preview=layout(118,32);
        requireSkill(preview.y<=3&&text(preview).find(L"session-A")!=screen::W::npos,"preview");
        v.key(VK_ESCAPE,27);
        requireSkill(layout(118,32).y==f.y&&v.log.anchor==top&&v.running,"Esc restore");
        v.key(VK_F6,0);v.key(VK_DOWN,0);v.key(VK_RETURN,13);
        v.log.add("assistant",L"继续接收\n");
        requireSkill(layout(118,32).y<=3&&v.running&&v.draft.text==draft.text&&v.draft.pos==draft.pos&&
                     v.queue.size()==1&&v.log.anchor>=0&&v.answer.empty(),"switch while busy");
        for(int w:{9,12,18,30,48,70,95,96,110,150})
            for(int h:{4,6,8,10,25,40})layout(w,h);
        v.key(VK_F2,0);requireSkill(v.searching,"function key binding");v.key(VK_ESCAPE,27);
        v.key(VK_F12,0);
        requireSkill(v.rescue&&v.surface.id=="nil-rescue"&&v.running&&v.draft.text==draft.text,"emergency switch");
        v.running=false;v.waiting=true;
        v.key(VK_F6,0);v.key(VK_DOWN,0);v.key(VK_RETURN,13);
        requireSkill(v.answer==L"/ui nil-focus "+screen::wide(example.at("revision"))&&
                     !v.waiting&&v.draft.text==draft.text,"idle pick");
        selectView(c,"nil-focus",example.at("revision"));
        requireSkill(c.state.at("uiId")=="nil-focus","select");
        initSkills(c);
        requireSkill(c.state.at("uiId")=="nil-focus"&&availableViews(c).at("selected")=="nil-focus","restore focus");
        requireSkill(c.state.at("activeSkills").empty()&&skillPrompt(c)==prompt&&skillTools(c)==tools,"changed model request");
        denied([&]{command("disable nil-focus");});
        denied([&]{command("remove nil-focus");});
        denied([&]{selectView(c,"nil-default","stale");});
        selectView(c,"back");
        requireSkill(c.state.at("uiId")=="nil-default","switch back");
        auto draftPath=fs::u8path(command("new column ui").at("path").get<string>());
        auto modified=example.at("ui");
        modified["title"]="小窗";modified["sidebar"]["side"]="left";
        json m={{"id","column"},{"schemaVersion",1},{"ui",modified}};
        std::ofstream(draftPath/"skill.json")<<m.dump();
        auto first=command("apply column")["entry"]["revision"].get<string>();
        selectView(c,"column");
        requireSkill(c.state.at("ui").at("title")=="小窗","custom view");
        draftPath=fs::u8path(command("edit column").at("path").get<string>());
        m["ui"]["prompt"]="\x1b[0m";
        std::ofstream(draftPath/"skill.json")<<m.dump();
        denied([&]{command("apply column");});
        requireSkill(c.state.at("uiRev")==first,"bad revision replaced active view");
        m["ui"]["prompt"]="new>";
        std::ofstream(draftPath/"skill.json")<<m.dump();
        command("apply column");
        requireSkill(c.state.at("ui").at("prompt")=="new>","automatic refresh");
        command("rollback column "+first);
        requireSkill(c.state.at("uiRev")==first,"UI rollback");
        std::ofstream(c.root/"data/versions/column"/first/"skill.json")<<"{";
        output.clear();initSkills(c);
        requireSkill(!c.state.contains("ui")&&!output.empty(),"corrupt UI was loaded");
        c.safe=true;initSkills(c);
        requireSkill(availableViews(c)["views"].empty(),"safe mode loaded UI");
        selectView(c,"reset");
        c.safe=false;initSkills(c);
        requireSkill(availableViews(c).at("selected")=="nil-rescue","broken view retried");
        selectView(c,"nil-default");
        initSkills(c);requireSkill(c.state.at("uiId")=="nil-default","recovered");
        auto fixture=binaries/"nil_peer_fixture.exe";
        auto presenter=[&](const fs::path& exe,const json& spec){
            auto skin=screen::Surface::parse(spec);
            auto peer=std::make_unique<screen::Presenter>(launchView(exe),skin);
            screen::View sample;
            auto frame=sample.draw(80,20);
            peer->render(frame,skin,80,sample.state,false,sample.nativeKeys,true);
            return peer;
        };
        _wputenv_s(L"DEEPSEEK_API_KEY",L"isolated-synthetic-credential");
        for(string id:{"nohello","badtrial","escape","stalled","crash","stale","inject","echo"}){
            auto entry=example;
            entry["id"]=id;entry["ui"]["entry"]="fixture.exe";
            if(id=="nohello"||id=="badtrial"||id=="escape"){
                denied([&]{presenter(fixture,entry);});continue;
            }
            screen::View window;
            window.running=true;window.started=GetTickCount64();
            window.standby=presenter(fixture,entry);
            window.configure({{"selected",id},{"views",json::array({entry})}},true);
            requireSkill(text(window.draw(82,21)).find(L"RENDERED")!=screen::W::npos,"peer startup");
            window.modal=window.hidden=true;
            window.draft.set(L"PRIVATE-DRAFT");
            auto masked=text(window.draw(82,21));
            requireSkill(masked.find(L"PRIVATE-DRAFT")==screen::W::npos&&masked.find(L"RENDERED")==screen::W::npos,"protected prompt");
            window.hidden=window.modal=false;window.draft.set(L"保留");
            if(id=="echo"){
                window.live->refresh=false;
                screen::Frame fixed;fixed.rows=window.live->last;
                window.live->render(fixed,window.surface,82,window.state,false,window.nativeKeys);
                requireSkill(text(fixed).find(L"RENDERED")!=screen::W::npos,"incremental patch");
                window.key(VK_F12,0);
            }else{
                auto start=GetTickCount64();
                window.draw(82,21);
                requireSkill(GetTickCount64()-start<2000&&window.running,"timed recovery");
            }
            requireSkill(!window.live&&window.rescue&&window.draft.text==L"保留","lost input or no recovery");
        }
        auto nd=fs::u8path(command("new injected ui").at("path").get<string>());
        fs::copy_file(fixture,nd/"fixture.exe");
        auto native=json::parse(std::ifstream(nd/"skill.json"));
        native["ui"]["entry"]="fixture.exe";std::ofstream(nd/"skill.json")<<native.dump();
        denied([&]{skillCall(c,"skill",{{"action","apply"},{"id","injected"}});});
        command("apply injected");
        int launches=0;
        c.prepareUi=[&](const fs::path& path,const json& spec){++launches;presenter(path,spec);};
        denied([&]{selectView(c,"injected");});
        requireSkill(!launches,"preview ran an executable");
        selectView(c,"injected","",true);
        requireSkill(launches==1,"no native launch");
        initSkills(c);
        requireSkill(launches==2,"missing approved startup");
        forgetViewApproval(c.root,"injected",c.state.at("uiRev"));
        initSkills(c);
        requireSkill(!c.state.contains("uiId")&&launches==2,"restarted failed program");
        selectView(c,"reset");
        std::cout<<"UI lifecycle and peer recovery passed\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
