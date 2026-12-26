#include "../src/tui.cpp"
#include <iostream>
#include <stdexcept>
using namespace nil::screen;
W plain(const W& row){
    W out;
    for(size_t i=0;i<row.size();++i){
        if(row[i]==27){
            i=row.find(L'm',i);
            if(i==W::npos)throw std::runtime_error("unterminated escape");
        }
        else out+=row[i];
    }
    return out;
}
W transcript(const Frame& f){
    W all;
    for(auto& row:f.rows)all+=plain(row)+L"\n";
    return all;
}
static int frames(){
    using namespace std::chrono;
    auto bench=[](const char* name,auto frame){
        vector<double> samples;
        for(int i=0;i<550;i++){
            auto start=steady_clock::now();
            auto f=frame(i);
            double elapsed=duration<double,std::milli>(steady_clock::now()-start).count();
            if(f.rows.size()!=32)throw std::runtime_error("invalid frame");
            if(i>=50)samples.push_back(elapsed);
        }
        std::sort(samples.begin(),samples.end());
        std::cout<<name<<" n=500 p50="<<samples[249]<<" ms p95="<<samples[474]<<" ms\n";
    };
    View v;v.waiting=true;
    for(int i=0;i<17000;i++)v.log.add("assistant",L"中文输出与 **Markdown** 示例\n");
    v.log.add("assistant",W(128000,L'长'));
    v.draft.set(W(3000,L'文'));
    bench("edit after long response",[&](int i){
        if(i%2)v.key(VK_BACK,8);else v.paste(L"字");
        return v.draw(112,32);
    });
    v.log.add("assistant",L"\n");
    bench("stream Chinese markdown",[&](int i){
        v.log.add("assistant",i%16==15?L"\n":L"**新内容** ");
        return v.draw(112,32);
    });
    return 0;
}
static void typingTest(){
    auto check=[](bool ok){if(!ok)throw std::runtime_error("stream pacing");};
    View view;
    auto& flow=view.flow;auto& log=view.log;
    W sample=L"👩‍💻中文e\u0301一次到达的整段内容不会整段跳出。";
    flow.push("assistant",sample);
    check(flow.advance(log,100)==16&&log.lines.back().text==L"👩‍💻");
    check(flow.advance(log,105)==11&&log.lines.back().text==L"👩‍💻");
    flow.write(log,"usage",L"结束",106);
    for(int now=116;now<=244;now+=16)flow.advance(log,now);
    check(log.lines.size()==2&&log.lines.front().text==sample&&log.lines.back().text==L"结束");
    flow.push("thinking",L"隐藏思考");log.thinking=false;
    check(flow.advance(log,300)==INFINITE&&log.lines.back().text==L"隐藏思考");
    flow.push("assistant",W(5000,L'文'));
    check(flow.advance(log,400)==INFINITE&&log.lines.back().text.size()==5000);
    flow.push("assistant",L"尾部");
    flow.write(log,"tool_start",L"执行",401);
    check(log.lines.back().text==L"执行"&&log.lines[log.lines.size()-2].text.size()==5002);
    W expected;
    for(int i=0;i<150;++i){
        auto burst=i%3?L"字":L"🙂同时追加";
        expected+=burst;flow.push("assistant",burst);flow.advance(log,500+i*5);
    }
    flow.advance(log,1400);
    check(log.lines.back().text==expected);
    View home;
    home.surface.welcome={L"@    文件",L"Ctrl+R  历史",L"/jobs   查看后台任务",L"/resume 继续会话"};
    home.state={"D:/work/中文","deepseek-v4-pro","high","","0 tokens",true};
    for(int w=12;w<135;++w){
        auto f=home.draw(w,24);
        for(auto& row:f.rows)check(width(plain(row))<=w);
        if(w==112)std::cout<<utf(transcript(f));
    }
    home.log.add("user",L"任务");
    check(transcript(home.draw(112,24)).find(L"常用操作")==W::npos);
}
int main(int argc,char** argv){
    if(argc==2&&string(argv[1])=="--frames")return frames();
    if(argc==2&&string(argv[1])=="--typing"){typingTest();return 0;}
    if(argc==4&&string(argv[3])=="--stream-fixture"){
        nil::Tui ui([]{});
        ui.write("STREAM-READY\n");
        string line;
        while(ui.read(line)&&line!="/quit"){
            ui.busy(true);
            ui.stream("首字到达后逐步显示一整句中文，持续输出直到末尾。","assistant");
            ui.write("STREAM-END\n","usage");
        }
        return 0;
    }
    {
        View v;
        auto& panel=v.skillsPanel;
        using J=nlohmann::json;
        J catalog={{"skills",J::object()}};
        v.draft.set(L"原始草稿");
        auto enter=[&]{v.key(VK_RETURN,13);};
        auto esc=[&]{v.key(VK_ESCAPE,27);};
        auto down=[&](int n){while(n--)v.key(VK_DOWN,0);};
        auto layout=[&]{
            for(int w:{10,12,17,20,34,66,99})for(int h:{4,6,7,9,10,18,30}){
                auto f=v.draw(w,h);
                if(f.x>=w||f.y>=h||f.rows.size()!=h)throw std::runtime_error("panel cursor");
                for(auto& row:f.rows)if(width(plain(row))>w)throw std::runtime_error("panel overflow");
            }
        };
        panel.open(catalog,{});layout();
        v.key('N',14,true);v.paste(L"review-notes");layout();enter();layout();enter();
        if(!panel.done||panel.request!="/skills new review-notes prompt")return 60;
        auto& row=catalog["skills"]["review-notes"];
        row={{"revision",""},{"scope","D:/项目 中文"},{"draft","D:/候选 目录"}};
        panel.open(catalog,R"({"ok":true,"id":"review-notes"})");layout();enter();
        if(panel.request!="/skills draft review-notes")return 61;
        panel.open(catalog,R"({"ok":true,"description":"旧","instructions":"","prompt":""})");
        v.key('U',21,true);v.paste(L"代码审查😀");
        v.key(VK_TAB,9);v.paste(L"逐行检查\n中文");
        v.key(VK_TAB,9);v.paste(L"请检查 {{args}}");layout();
        v.key('S',19,true);layout();enter();
        if(panel.done||panel.page!=SkillPanel::Editor)return 62;
        auto save=[&]{v.key('S',19,true);v.key(VK_RIGHT,0);enter();};
        save();
        if(panel.request.find("请检查 {{args}}")==string::npos)return 63;
        panel.open(catalog,"cannot write");layout();esc();save();
        panel.open(catalog,R"({"ok":true})");down(4);enter();
        if(panel.done)return 64;
        v.key(VK_RIGHT,0);enter();
        if(panel.request!="/skills apply review-notes")return 65;
        row.erase("draft");row["description"]=utf(W(2000,L'检')+L"末尾");
        row["revision"]="abcd";row["priority"]="P1";row["history"]={"1234","abcd"};
        row["recent"]=2;
        panel.open(catalog,R"({"ok":true})");enter();layout();
        v.draw(30,10);down(99);
        if(transcript(v.draw(30,10)).find(L"目录")==W::npos&&panel.scroll==0)return 66;
        esc();esc();v.paste(L"最近使用");layout();enter();
        for(auto& a:panel.actions)if(a.op==":versions"){enter();break;}else down(1);
        layout();down(1);enter();v.key(VK_RIGHT,0);enter();
        if(panel.request!="/skills rollback review-notes 1234")return 67;
        panel.open(catalog,R"({"ok":true})");esc();v.key(VK_TAB,9);layout();esc();esc();
        if(!panel.done||!panel.request.empty()||v.draft.text!=L"原始草稿"||!v.queue.empty())return 68;
    }
    View burst;
    burst.waiting=true;
    for(auto c:W(L"一\r二\r三\r四\r五\r六\r七\r八\r")){
        KEY_EVENT_RECORD event{};
        event.uChar.UnicodeChar=c;
        event.wVirtualKeyCode=c==13?VK_RETURN:0;
        burst.input(event);
    }
    burst.flushBurst();
    if(!burst.waiting||!burst.draft.folded||burst.draft.text!=L"一\n二\n三\n四\n五\n六\n七\n八\n")return 56;
    View editor;
    editor.waiting=true;
    editor.paths=[](const std::string& q)->std::vector<std::string>{
        if(q=="中文 目录/")return {"中文 目录/例子 1.cpp"};
        if(q.empty()||q=="中文")return {"src/","中文 目录/"};
        return {};
    };
    editor.paste(L"请看后文");
    editor.key(VK_LEFT,0);editor.key(VK_LEFT,0);
    editor.paste(L"@\"中文");
    if(transcript(editor.draw(50,15)).find(L"中文 目录/")==W::npos)return 40;
    editor.key(VK_DOWN,0);editor.key(VK_TAB,9);
    if(editor.draft.text!=L"请看@\"中文 目录/后文"||editor.matches.size()!=1)return 41;
    editor.key(VK_RETURN,13);
    if(editor.draft.text!=L"请看@\"中文 目录/例子 1.cpp\" 后文"||!editor.waiting)return 42;
    editor.paste(L"更多");
    if(editor.selecting())return 43;
    editor.paste(L" @missing");
    editor.key(VK_RETURN,13);
    if(!editor.waiting||!editor.matches.empty())return 44;
    editor.key(VK_ESCAPE,27);
    editor.history={L"旧记录",L"写 README\n下一行",L"写 Readme.md"};
    Draft before=editor.draft;
    editor.key('R',18,true);
    editor.paste(L"readme");
    if(editor.matches.size()!=2||transcript(editor.draw(44,15)).find(L"下一行")==W::npos)return 45;
    editor.key(VK_ESCAPE,27);
    if(editor.draft.text!=before.text||editor.draft.pos!=before.pos)return 46;
    editor.key('R',18,true);editor.key(VK_DOWN,0);editor.key(VK_RETURN,13);
    if(editor.draft.text!=editor.history[1]||!editor.waiting)return 47;
    editor.key('U',21,true);editor.paste(L"写");
    editor.key(VK_UP,0);editor.key(VK_UP,0);editor.key(VK_UP,0,true);
    if(editor.draft.text!=editor.history[1])return 48;
    editor.key(VK_DOWN,0,true);editor.key(VK_DOWN,0,true);
    if(editor.draft.text!=L"写")return 49;
    editor.key('U',21,true);
    editor.paste(L"前言");
    W raw=L"\t片段😀\r\n2\r\n3\n4\n5\n6\n7\n8\n";
    W normalized=L"\t片段😀\n2\n3\n4\n5\n6\n7\n8\n";
    for(auto c:L"\x1b[200~"+raw+L"\x1b[201~"){
        KEY_EVENT_RECORD event{};
        event.uChar.UnicodeChar=c;
        event.wVirtualKeyCode=c==13?VK_RETURN:0;
        editor.process(event);
        if(c=='['){event.uChar.UnicodeChar=0;event.wVirtualKeyCode=VK_SHIFT;editor.process(event);}
    }
    if(!editor.waiting||!editor.draft.folded||editor.draft.text!=L"前言"+normalized)return 50;
    editor.paste(L" 后记");
    if(transcript(editor.draw(60,28)).find(L"粘贴 9 行")==W::npos)return 51;
    editor.key('P',16,true);
    if(transcript(editor.draw(60,32)).find(L"片段😀")==W::npos)return 52;
    editor.key('P',16,true);
    editor.key(VK_LEFT,0);editor.key(VK_BACK,0);
    if(editor.draft.folded||editor.draft.text!=L"前言"+normalized.substr(0,normalized.size()-2)+L"\n 后记")return 53;
    editor.key('U',21,true);
    editor.paste(L"hello 中文😀");
    editor.key(VK_LEFT,0,true);editor.key(VK_DELETE,0,true);
    if(editor.draft.text!=L"hello ")return 54;
    editor.modal=editor.hidden=true;
    editor.key('R',18,true);editor.paste(L"@中文");
    if(editor.selecting()||transcript(editor.draw(60,16)).find(L"@中文")!=W::npos)return 55;
    View auth;
    auth.waiting=true;
    auth.paste(L"  /AUTH sk-FAKE-CREDENTIAL");
    if(transcript(auth.draw(88,25)).find(L"FAKE")!=W::npos)return 30;
    auth.key(VK_RETURN,13);
    if(!auth.waiting||!auth.history.empty()||auth.draft.text!=L"/auth")return 31;
    auth.paste(L" temp");auth.key(VK_RETURN,13);
    if(!auth.pause||auth.answer!=L"/auth temp")return 32;
    auth.waiting=auth.modal=auth.hidden=true;
    auth.paste(L"sk-FAKE-CREDENTIAL");
    if(transcript(auth.draw(88,25)).find(L"FAKE")!=W::npos)return 33;
    auth.key(VK_RETURN,13);
    if(auth.history.size()!=1||auth.answer!=L"sk-FAKE-CREDENTIAL"||
        transcript(auth.draw(88,25)).find(L"FAKE")!=W::npos)return 34;
    View selectView;
    selectView.state.model="deepseek-v4-pro";
    selectView.state.thinking="high";
    selectView.waiting=true;
    selectView.paste(L"/model");
    selectView.key(VK_RETURN,13);
    auto models=transcript(selectView.draw(60,12));
    if(models.find(L"› 当前  deepseek-v4-pro")==W::npos||!selectView.waiting)return 13;
    std::cout<<utf(models);
    selectView.key(VK_UP,0);
    selectView.key(VK_RETURN,13);
    if(selectView.waiting||selectView.answer!=L"/model deepseek-flash")return 14;
    selectView.waiting=true;
    selectView.paste(L"/推理");
    selectView.key(VK_RETURN,13);
    if(transcript(selectView.draw(12,4)).find(L"› ✓ high")==W::npos)return 15;
    selectView.key(VK_DOWN,0);
    if(transcript(selectView.draw(12,4)).find(L"max")==W::npos)return 16;
    selectView.key(VK_ESCAPE,27);
    if(!selectView.waiting||!selectView.picker.empty()||selectView.history.size()!=1)return 17;
    selectView.paste(L"/thinking ");
    selectView.key(VK_RETURN,13);
    selectView.key(VK_DOWN,0);
    selectView.key(VK_RETURN,13);
    if(selectView.answer!=L"/thinking max")return 18;
    View discovered;
    discovered.waiting=true;
    discovered.state.models={L"small",L"large",L"other"};
    discovered.state.model="large";
    discovered.paste(L"/model");
    discovered.key(VK_RETURN,13);
    discovered.key(VK_DOWN,0);
    discovered.key(VK_RETURN,13);
    if(discovered.answer!=L"/model other")return 46;
    discovered.waiting=true;
    discovered.state.efforts={L"off",L"high"};
    discovered.state.thinking="high";
    discovered.paste(L"/thinking");
    discovered.key(VK_RETURN,13);
    discovered.key(VK_DOWN,0);
    discovered.key(VK_RETURN,13);
    if(discovered.answer!=L"/thinking off")return 47;
    selectView.waiting=true;
    selectView.paste(L"/model local");
    selectView.key(VK_RETURN,13);
    if(selectView.answer!=L"/model local")return 19;
    selectView.waiting=true;
    selectView.state.model="local";
    selectView.paste(L"/model");
    selectView.key(VK_RETURN,13);
    if(transcript(selectView.draw(45,12)).find(L"› 当前  local")==W::npos)return 20;
    View v;
    v.waiting=true;
    v.paste(L"中文😀a\u0301\r\nabc");
    if(v.draft.text!=L"中文😀a\u0301\nabc"||width(L"中文😀a\u0301")!=7)return 1;
    v.key(VK_UP,0);
    v.key(VK_END,0);
    v.key(VK_BACK,0);
    v.key(VK_BACK,0);
    if(v.draft.text!=L"中文\nabc")return 2;
    v.key(VK_RETURN,13);
    if(v.answer!=L"中文\nabc")return 3;
    v.key(VK_UP,0);
    if(v.draft.text!=v.answer)return 4;
    v.key(VK_DOWN,0,true);
    v.paste(L"/推理");v.key(VK_TAB,9);
    if(v.draft.text!=L"/thinking ")return 5;
    for(int i=0;i<100;++i)v.log.add("assistant",to_wstring(i)+L"\n");
    v.draw(45,15);
    v.key(VK_PRIOR,0);
    auto first=v.draw(45,15).rows[1];
    v.log.add("assistant",L"more\n");
    if(v.draw(45,15).rows[1]!=first)return 6;
    v.draft.set(L"/");
    for(int w=12;w<96;++w)for(int h=4;h<26;++h){
        auto f=v.draw(w,h);
        if(f.x>=w||f.y>=h||f.rows.size()!=h)return 7;
    }
    View example;
    example.state={"D:\\dev\\示例","deepseek-v4-pro","high","","32.4 tok/s · 命中 95.5% · ≈¥0.123456 · 12345 tokens",true};
    auto& log=example.log;
    log.add("user",L"配置文件的端口是多少？");
    log.add("thinking",L"检查");
    example.draw(78,28);
    log.add("thinking",L"本地配置。\n");
    log.add("tool_start",L"→ read\n");
    log.add("tool_input",L"path: config.ini\n");
    log.add("tool_ok",L"✓ read 12 ms\n");
    log.add("tool_result",L"[server]\nport=8080\n");
    log.add("assistant",L"服务监听端口为 8080。\n");
    log.add("usage",L"输入 200 · 输出 40 · 32.4 tok/s\n");
    auto shown=transcript(example.draw(78,28));
    std::cout<<utf(shown);
    for(auto s:{L"检查本地配置",L"config.ini",L"port=8080",L"✓ read 12 ms",L"服务监听",L"命中 95.5%",L"≈¥0.123456"})
        if(shown.find(s)==W::npos)return 8;
    example.running=true;
    example.paste(L"再查一次");
    example.key('T',20,true);
    example.key('O',15,true);
    example.key(VK_RETURN,13);
    auto folded=transcript(example.draw(78,28));
    if(example.queue.size()!=1||folded.find(L"检查本地")!=W::npos||folded.find(L"port=")!=W::npos||
       folded.find(L"config.ini")!=W::npos||folded.find(L"✓ read 12 ms")==W::npos)return 9;
    example.key('O',15,true);
    example.key('T',20,true);
    log.add("tool_start",L"→ read\n");
    log.add("tool_fail",L"✗ read 2 ms\n");
    log.add("tool_result",wide("missing\x1b[2J\n"));
    auto narrow=transcript(example.draw(35,44));
    for(auto s:{L"检查本地配置",L"port=8080",L"✗ read",L"missing�[2J",L"命中 95.5%",L"≈¥0.123456"})
        if(narrow.find(s)==W::npos)return 10;
    for(int w=12;w<96;++w){
        auto f=example.draw(w,15);
        for(auto& row:f.rows)if(width(plain(row))>w)return 11;
    }
    log.add("assistant",L"FIRST\n");
    for(int i=0;i<17000;++i)log.add("assistant",L"line\n");
    example.draw(78,20);
    log.scroll(-20000);
    if(transcript(example.draw(78,48)).find(L"FIRST")==W::npos)return 12;
    std::cout<<"OK\n";
}

