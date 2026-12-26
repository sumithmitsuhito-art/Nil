// Exercise the production parser and loop without a network transport or API key.
#include "model.cpp"
#include <iostream>

using namespace nil;
static void expect(bool ok){
    if(!ok)throw std::runtime_error("offline assertion failed");
}
static void transportTest(){
    Context c;
    Transfer io;
    Transfer::notify(nullptr,reinterpret_cast<DWORD_PTR>(&io),WINHTTP_CALLBACK_STATUS_READ_COMPLETE,nullptr,42);
    io.wait(c,TRUE);
    expect(io.count==42);
    *c.cancel=true;
    bool interrupted=false;
    try{io.wait(c,TRUE);}
    catch(const std::runtime_error& e){interrupted=string(e.what())=="已中止";}
    expect(interrupted);
}
static void meterTest(){
    Context c;
    string output;
    c.emit=[&](string s){output+=s;};
    c.model="deepseek-v4-pro";c.session="meter";
    c.state={{"temporary",true},{"project","offline"}};
    Stream s{c};
    // 1970-01-01 was a Thursday. Use UTC, independent of the host zone.
    expect(!peakTime(0)&&peakTime(3600)&&!peakTime(4*3600)&&peakTime(6*3600)&&!peakTime(10*3600));
    expect(!peakTime(49*3600));
    s.requested=0;s.finalUsage=true;
    s.usage={{"input_tokens",10},{"cache_read_input_tokens",80},{"cache_creation_input_tokens",10},{"output_tokens",5}};
    s.begin=steady_clock::now()-seconds(1);
    expect(recordUsage(c,s,false,false)==105);
    expect(fee(c.state["meter"])=="≈¥0.00016950");
    c.model="deepseek-v4-flash";
    s.requested=3600;
    expect(recordUsage(c,s,true,false)==105);
    expect(fee(c.state["meter"])=="≈¥0.00025270");
    expect(c.state["meter"]["groups"].size()==2);
    expect(usageFooter(c).find("80.0%")!=string::npos);
    auto& meter=c.state["meter"];
    expect(meter.at("turn").at("requests")==2);
    meter["children"]["a"]=meter.at("last");
    meter["children"]["a"]["web"]=2;
    expect(combinedUsage(meter).at("requests")==3&&combinedUsage(meter).at("web")==2);
    expect(fee(combinedUsage(meter))=="≈¥0.01033590");
    expect(measuredInput(json{{"input_tokens",50},{"cache_creation_input_tokens",nullptr}})==-1);
    expect(measuredInput(json{{"input_tokens",-1}})==-1);
    expect(measuredInput(json{{"input_tokens",5000000000LL}})==-1);
    Stream partial{c};
    partial.usage={{"input_tokens",20},{"output_tokens",5}};
    partial.finalUsage=true;
    expect(recordUsage(c,partial,false,false)==25&&fee(meter)=="费用未知");
    partial.usage["output_tokens"]=-1;
    expect(recordUsage(c,partial,false,true)==0&&meter.at("missing")==1);
    Conversation h;
    expect(h.messageBytes()==2);
    for(int i=0;i<6;i++){
        h.messages.push_back({{"role","user"},{"content","中文 🧪\n\"\\\t"}});
        expect(h.messageBytes()==h.messages.dump().size());
    }
    h.replaceMessages(json::array());
    expect(h.messageBytes()==2);
    json old={{"model",c.model},{"thinking","high"},{"tokens",0},{"id",1},{"window",128000}};
    h.apply(c,old);
    expect(h.outputLimit(c,200)==393216);
    old["event"]="window";h.apply(c,old);
    expect(h.outputLimit(c,200)==128000-8192-200-h.estimate(h.messages));
    c.state["tokenBudget"]=30000;
    expect(h.outputLimit(c,200)==30000);
    Stream clipped{c};
    bool blocked=false;
    try{
        json clippedBody={{"max_tokens",30000}};
        h.request(c,clippedBody,clipped,[](const json&,Stream& r){
            r.event({{"type","message_start"},{"message",json::object()}});
            r.event({{"type","content_block_start"},{"index",0},{"content_block",{{"type","tool_use"},{"name","write"},{"id","partial"}}}});
            r.event({{"type","content_block_delta"},{"index",0},{"delta",{{"type","input_json_delta"},{"partial_json","{"}}}});
            r.event({{"type","content_block_stop"},{"index",0}});
            r.event({{"type","message_delta"},{"delta",{{"stop_reason","max_tokens"}}},
                     {"usage",{{"input_tokens",200},{"output_tokens",30000}}}});
            r.event({{"type","message_stop"}});
        },false);
    }catch(const std::runtime_error& e){blocked=string(e.what()).find("max_tokens")!=string::npos;}
    expect(blocked&&h.messages.empty()&&c.state["tokens"]==30200);
}
static void modelTest(){
    Context c;
    c.model="fast";c.thinking="high";c.key="mock-value";
    auto sample=json::parse(R"({"data":[{"id":"fast","context_window":65536,"max_output_tokens":20480,
        "input_modalities":["text","image"],"effort":{"supported_levels":["low","high"]},
        "api_capabilities":{"anthropic_messages":{"system_prompt_update":"in-history","tool_update":"addition-only"}}},
        {"id":"other","api_capabilities":{"other_protocol":{"tool_update":"addition-only"}}}]})");
    auto now=std::time(nullptr);
    installModels(c,sample,now,false);
    expect(profile(c).image&&profile(c).inHistory&&profile(c).addition);
    expect(modelOptions(c)==std::vector<string>({"fast","other"}));
    expect(effortOptions(c)==std::vector<string>({"off","low","high"}));
    Conversation h;
    expect(h.effective(c)==65536&&h.outputLimit(c,0)==20480);
    h.customWindow=true;h.window=25000;
    expect(h.effective(c)==25000&&h.outputLimit(c,0)==25000-8192-h.estimate(h.messages));
    c.thinking="max";
    bool rejected=false;
    try{checkEffort(c);}catch(...){rejected=true;}
    expect(rejected);
    c.model="other";checkEffort(c);
    expect(!profile(c).addition&&!profile(c).image);
    c.model="fast";
    for(auto bad:{json(nullptr),json::array(),json("mock-value"),json("fast"),json("bad\nname")}){
        auto wrong=sample;wrong["data"][1]["id"]=bad;
        rejected=false;
        try{installModels(c,wrong,now,false);}catch(...){rejected=true;}
        expect(rejected&&c.models.size()==2&&profile(c).addition);
    }
    c.modelsTime=now-modelLifetime-1;
    expect(!profile(c).addition&&!profile(c).inHistory);
    c.modelsTime=now;
    SkillText parts;
    RequestPrefix p;
    json tools=json::array({json{{"name","read"}}}),revs=json::object();
    json messages=json::array({json{{"role","user"},{"content","go"}}});
    auto prepare=[&]{p.prepare(c,"base",parts,tools,revs,messages);};
    prepare();
    messages.push_back({{"role","assistant"},{"content",json::array({json{{"type","tool_use"},{"id","1"}}})}});
    messages.push_back({{"role","user"},{"content",json::array({json{{"type","tool_result"},{"tool_use_id","1"}}})}});
    tools.push_back({{"name","probe"},{"description","v1"}});
    revs["demo"]="r1";parts.instructions["demo"]="example";
    prepare();
    auto wire=p.render(messages);
    expect(p.system=="base"&&p.tools.back().at("defer_loading")==true);
    expect(wire.size()==4&&wire[2]==messages[2]&&wire[3].at("role")=="system");
    expect(wire[3]["content"][1]["tool"]["name"]=="probe");
    prepare();expect(wire==p.render(messages)&&messages.size()==3);
    messages.push_back({{"role","assistant"},{"content","ok"}});
    messages.push_back({{"role","user"},{"content","again"}});
    parts.instructions["extra"]="next";
    prepare();
    expect(p.events.size()==2&&p.render(messages).back()==messages.back());
    revs["demo"]="r2";prepare();
    expect(p.events.empty()&&!p.tools.back().contains("defer_loading"));
    tools.back()["description"]="v2";prepare();
    expect(p.tools==tools&&p.render(messages)==messages);
    tools.erase(1);revs.clear();parts.instructions.clear();prepare();
    expect(p.tools.size()==1&&p.system=="base"&&p.events.empty());
    c.model="other";prepare();tools.push_back({{"name","probe"}});prepare();
    expect(p.tools==tools&&p.events.empty());
    c.model="unknown";prepare();
    expect(!p.incremental&&p.tools==tools);
}
static void budgetTest(){
    Context c;
    c.model="deepseek-v4-pro";c.thinking="high";c.session="budget-test";
    c.cwd=c.root=fs::current_path();
    c.state={{"temporary",true},{"project","mock"}};
    string log;
    c.emit=[&](const string& line){log+=line;};
    auto configure=[&](string s){conversationCommand(c,"/budget",s);};
    auto denied=[&](auto fn){
        bool blocked=false;
        try{fn();}catch(const std::runtime_error&){blocked=true;}
        expect(blocked);
    };
    configure("tokens 10000");
    configure("web 1");
    configure("requests 4");
    denied([&]{configure("web -1");});
    denied([&]{configure("tokens 5x");});
    denied([&]{configure("requests 1 extra");});
    auto ledger=c.budget;
    int a=7000,b=5000;
    auto first=ledger->begin(1000,a);
    auto second=ledger->begin(500,b);
    expect(b==1500&&ledger->snapshot().at("running")==2);
    denied([&]{ledger->begin(1,b);});
    denied([&]{configure("reset");});
    ledger->finish(first,3000,false);
    ledger->finish(second,1000,false);
    expect(!ledger->web().empty());
    denied([&]{ledger->web();});
    configure("reset");
    configure("requests 1");
    configure("tokens 0");
    int preview=10;
    denied([&]{ledger->begin(1,preview);});
    configure("tokens 10000");
    int sent=0;
    auto send=[&](const json& body,Stream& r){
        ++sent;expect(body.at("max_tokens")<10000&&body.at("max_tokens")>1);
        r.started=r.done=r.finalUsage=true;r.reason="end_turn";r.text="ok";
        r.blocks.push_back({{"type","text"},{"text","ok"}});
        r.usage={{"input_tokens",100},{"cache_creation_input_tokens",1},{"cache_read_input_tokens",50},{"output_tokens",10}};
    };
    expect(loop(c,"go",send)=="ok"&&sent==1&&log.find("预算提醒")!=string::npos);
    expect(ledger->snapshot()["tokens"]["used"]==161);
    denied([&]{loop(c,"stop",send);});
    expect(sent==1);
    conversationCommand(c,"/tree","1");
    denied([&]{loop(c,"still stopped",send);});
    expect(sent==1);
    Budget restored(history.tree.at(history.id).at("budget"));
    denied([&]{restored.begin(1,a);});
    configure("requests 3");
    expect(loop(c,"",send)=="ok"&&sent==2);
    configure("tokens 100000");
    auto held=ledger->begin(55,a);
    Budget interrupted(ledger->snapshot());
    denied([&]{interrupted.begin(1,b);});
    ledger->finish(held,0,true);
    configure("requests 9");
    denied([&]{ledger->begin(1,b);});
    configure("reset");
    denied([&]{loop(c,"disconnect",[](const json&,Stream& r){
        r.started=true;throw std::runtime_error("offline");
    });});
    expect(ledger->snapshot().at("uncertain")==true&&ledger->snapshot().at("running")==0);
    configure("off");
    expect(ledger->snapshot().is_null()&&!history.tree.at(history.id).contains("budget"));
    expect(ledger->begin(0,b)==-1);
    configure("web 0");
    denied([&]{webPost(c,"/v1/tools/search",json::object());});
    expect(ledger->snapshot()["web"]["used"]==0);
}
static void rulesTest(){
    initData();
    Context c;
    c.session="rules-"+std::to_string(GetTickCount64());
    c.root=fs::current_path()/c.session;
    expect(fs::create_directory(c.root));
    auto root=c.root/"work";
    c.cwd=root/"src";
    auto child=c.cwd/fs::u8path("测试目录");
    fs::create_directories(child);
    fs::create_directories(root/".git");
    c.state={{"trusted",true},{"temporary",true}};
    c.model="offline";c.thinking="high";
    c.key="test-only-value";
    string output;
    c.emit=[&](string s){output+=s;};
    std::ofstream(root/"AGENT.md")<<"ignored instructions";
    std::ofstream(root/"AGENTS.md")<<"root instructions";
    std::ofstream(c.cwd/"AGENT.md")<<"source instructions";
    std::ofstream(child/"AGENTS.md")<<"nested instructions\n"<<c.key;
    initRuntime(c);initSkills(c);
    expect(c.state.at("project")==root.u8string()&&c.cwd==root/"src");
    expect(c.rules.find("root instructions")<c.rules.find("source instructions"));
    expect(c.rules.find("ignored instructions")==string::npos&&c.rules.find("nested instructions")==string::npos);
    auto write=[&](string file,bool ok){
        bool success=false;
        try{
            runtimeCall(c,"write",{{"path","测试目录/"+file},{"content","body"}});
            success=true;
        }catch(const std::exception& ex){
            if(ok)throw;
            expect(string(ex.what()).find("AGENTS.md")!=string::npos);
        }
        expect(success==ok&&fs::exists(child/file)==ok);
    };
    write("blocked",false);write("same-batch",false);
    conversationCommand(c,"/context","");
    expect(output.find("工具 8 个")!=string::npos&&output.find("已忽略同目录")!=string::npos);
    expect(output.find("source instructions")==string::npos&&output.find("input_schema")==string::npos);
    output.clear();
    conversationCommand(c,"/prompt","full");
    expect(output.find("input_schema")!=string::npos&&output.find("nested instructions")!=string::npos);
    expect(output.find(c.key)==string::npos&&history.id==0&&history.prefix.model.empty());
    write("preview-not-approval",false);
    initRuntime(c);
    expect(c.rules.find("nested instructions")!=string::npos&&c.rules.find(c.key)==string::npos);
    write("approved",true);
    std::ofstream(child/"AGENTS.md")<<"updated instructions";
    write("changed",false);write("twice",false);
    initRuntime(c);write("updated",true);
    runtimeCommand(c,"/rules reset");
    expect(c.rules.find("updated instructions")==string::npos);
    write("recheck",false);
    c.state["boundRoot"]=root.u8string();
    fs::create_directory(c.cwd/".git");
    bool refused=false;
    try{initRuntime(c);}catch(const std::exception&){refused=true;}
    expect(refused);
    c.state.erase("boundRoot");c.state.erase("ruleScopes");
    c.safe=true;output.clear();
    conversationCommand(c,"/prompt","full");
    expect(output.find("工具 0 个")!=string::npos&&output.find("root instructions")==string::npos);
    shutdownSkills(c);
}
// Compare just the work before transport. Both paths must produce identical JSON.
static void prepareBench(){
    Context c;
    c.root=fs::current_path()/("prepare-"+std::to_string(GetTickCount64()));
    expect(fs::create_directory(c.root));
    fs::create_directories(c.root/"data/skills");
    c.cwd=c.root;c.model="offline";c.state["trusted"]=true;
    json index={{"entries",json::object()}};
    for(int i=0;i<1000;++i)index["entries"]["demo-"+std::to_string(i)]={
        {"scope","global"},{"priority",i<10?"P1":"P2"},{"description","offline"},{"revision",string(40,'a')}};
    std::ofstream(c.root/"data/skills/index.json")<<index;
    json messages=json::array();
    for(int i=0;i<1024;++i)messages.push_back({{"role",i%2?"assistant":"user"},{"content",string(512,'x')}});
    auto prepare=[&](bool shared){
        SkillText skills;
        auto tools=catalog(c,shared?&skills:nullptr);
        if(!shared)skills=skillText(c);
        json body={{"tools",std::move(tools)},{"system",skills.full()}};
        if(shared)body["messages"].swap(messages);
        else body["messages"]=messages;
        auto wire=body.dump();
        if(shared)body["messages"].swap(messages);
        return wire;
    };
    auto reference=prepare(false);
    std::vector<double> samples[2];
    for(int i=0;i<55;i++)for(int n=0;n<2;n++){
        int mode=(n+i)%2;
        auto begin=steady_clock::now();
        auto wire=prepare(mode!=0);
        auto elapsed=duration<double,std::milli>(steady_clock::now()-begin).count();
        expect(wire==reference&&messages.size()==1024);
        if(i>=5)samples[mode].push_back(elapsed);
    }
    for(int i=0;i<2;++i){
        auto& ms=samples[i];std::sort(ms.begin(),ms.end());
        std::cout<<(i?"shared":"separate")<<" n=50 bytes="<<reference.size()
                 <<" p50="<<(ms[24]+ms[25])/2<<" ms p95="<<ms[47]<<" ms\n";
    }
}
static void jobSessionTest(){
    Context c;
    _wputenv_s(L"DEEPSEEK_API_KEY",L"");
    wchar_t exe[32768];GetModuleFileNameW(nullptr,exe,32768);
    c.root=fs::canonical(exe).parent_path();
    c.session="job-session-"+std::to_string(GetTickCount64());
    c.cwd=fs::current_path()/c.session;fs::create_directories(c.cwd/".git");
    c.model="offline";c.thinking="high";c.state["trusted"]=true;
    string shown;
    c.emit=[&](string s){shown+=s;};
    initData();initRuntime(c);initSkills(c);activate(c);
    history.user(c,string(12000,'a'));
    auto task=runtimeCall(c,"bash",{{"action","run"},{"background",true},{"timeoutMs",10000},
        {"command","echo agent >> marker; while [[ ! -f go ]]; do sleep 0.05; done; echo RAW-OUTPUT; exit 6"}});
    auto id=task.at("jobId").get<string>();
    expect(pendingJobs(c)&&history.watching.count(id));
    runtimeCommand(c,"/jobs run --background --timeout 10 -- echo LOCAL-SECRET; sleep 0.3");
    expect(history.watching.size()==2);
    history.user(c,"recent");
    history.compact(c,"",[](const json& body,Stream& s){
        expect(body.dump().find("LOCAL-SECRET")==string::npos);
        s.text="旧摘要，后台仍在运行";s.blocks.push_back({{"type","text"},{"text",s.text}});
        s.done=s.finalUsage=true;s.reason="end_turn";s.usage={{"input_tokens",1},{"output_tokens",1}};
    },50,true);
    auto original=c.session;
    duplicate(c,original,original+"-fork",std::to_string(history.parent));
    c.session+="-fork";activate(c);
    std::ofstream(c.cwd/"go")<<"go";
    expect(!pendingJobs(c)&&!deliverJobs(c)&&history.jobUpdates.empty());
    bool denied=false;
    try{runtimeCall(c,"bash",{{"action","status"},{"jobId",id}});}catch(const std::exception&){denied=true;}
    expect(denied);
    c.session=original;activate(c);
    expect(runtimeCall(c,"bash",{{"action","wait"},{"jobId",id},{"waitMs",3000}}).at("exitCode")==6);
    c.safe=true;shown.clear();restoreReport(c);expect(shown.find(id)==string::npos);
    c.safe=false;shown.clear();restoreReport(c);
    for(int i=0;i<100&&pendingJobs(c);++i){Sleep(15);deliverJobs(c);}
    expect(!pendingJobs(c)&&history.jobUpdates.size()==1&&shown.find("后台任务结果 "+id)!=string::npos);
    expect(shown.find("LOCAL-SECRET")!=string::npos&&shown.find("RAW-OUTPUT")!=string::npos);
    history=Conversation{};shown.clear();restoreReport(c);
    expect(shown.find("后台任务结果")==string::npos&&history.jobUpdates.size()==1);
    int calls=0;
    loop(c,"continue",[&](const json& body,Stream& s){
        ++calls;
        auto wire=body.dump();
        expect(wire.find(id+" failed · 退出码 6")!=string::npos&&wire.find("LOCAL-SECRET")==string::npos&&
               wire.find("RAW-OUTPUT")==string::npos);
        s.text="done";s.blocks.push_back({{"type","text"},{"text","done"}});
        s.reason="end_turn";s.done=s.finalUsage=true;s.usage={{"input_tokens",1},{"output_tokens",1}};
    });
    expect(calls==1&&history.jobUpdates.empty()&&!history.messages.empty());
    conversationCommand(c,"/tree","2");
    history=Conversation{};shown.clear();restoreReport(c);
    expect(!pendingJobs(c)&&history.jobUpdates.empty()&&shown.find("后台任务结果")==string::npos);
    std::ifstream marker(c.cwd/"marker");string line;
    expect(bool(std::getline(marker,line))&&line=="agent"&&!std::getline(marker,line));
    shutdownSkills(c);
}
int wmain(int argc,wchar_t** argv){
    try{
        if(argc==3&&std::wstring(argv[1])==L"--nil-watch")return watchJob(fs::path(argv[2]).u8string());
        if(argc>1&&std::wstring(argv[1])==L"--prepare"){prepareBench();return 0;}
        if(argc>1&&std::wstring(argv[1])==L"--jobs"){jobSessionTest();return 0;}
        if(argc>1&&std::wstring(argv[1])==L"--rules"){rulesTest();return 0;}
        if(argc>1&&std::wstring(argv[1])==L"--budget"){budgetTest();return 0;}
        if(argc>1&&std::wstring(argv[1])==L"--models"){modelTest();return 0;}
        if(argc>1){meterTest();return 0;}
        transportTest();
        Context c;
        wchar_t exe[32768];GetModuleFileNameW(nullptr,exe,32768);
        c.root=fs::canonical(exe).parent_path();
        c.session="smoke-"+std::to_string(GetTickCount64());
        c.cwd=fs::current_path()/c.session;
        expect(fs::create_directory(c.cwd));
        fs::create_directory(c.cwd/".git");
        c.state["trusted"]=true;
        string transcript;
        c.emit=[&](string s){transcript+=s;std::cout<<s;};
        std::map<string,string> logs;
        c.display=[&](const string& s,const string& role){logs[role]+=s;};
        c.model="offline";c.thinking="high";
        initData();initRuntime(c);initSkills(c);
        int request=0;
        auto fake=[&](const json& body,Stream& stream){
            auto send=[&](json e){
                auto line="data: "+e.dump()+"\r\n\r\n";
                for(char byte:line)stream.feed(string(1,byte));
            };
            expect(body["max_tokens"]==393216);
            send({{"type","message_start"},{"message",{{"usage",{{"input_tokens",5},{"output_tokens",1}}}}}});
            int index=0;
            auto block=[&](json b,json deltas){
                send({{"type","content_block_start"},{"index",index},{"content_block",b}});
                for(auto& d:deltas)send({{"type","content_block_delta"},{"index",index},{"delta",d}});
                send({{"type","content_block_stop"},{"index",index++}});
            };
            if(!request){
                expect(body.at("tools").size()>=8);
                block({{"type","thinking"},{"thinking","先"}},json::array({json{{"type","thinking_delta"},{"thinking","检查"}},
                    json{{"type","signature_delta"},{"signature","sig"}}}));
                block({{"type","tool_use"},{"name","write"},{"id","a"},{"input",json::object()}},
                    json::array({json{{"type","input_json_delta"},{"partial_json","{\"path\":\"file\","}},
                                 json{{"type","input_json_delta"},{"partial_json","\"content\":\"你好\"}"}}}));
                block({{"type","tool_use"},{"name","unknown"},{"id","b"},{"input",json::object()}},nullptr);
            }else{
                auto& m=body.at("messages");
                expect(m.size()==3&&m[1]["content"][0]["signature"]=="sig");
                auto& r=m[2]["content"];
                expect(r.size()==2&&r[0]["tool_use_id"]=="a"&&r[0]["is_error"]==false&&r[1]["is_error"]==true);
                block({{"type","text"},{"text",""}},json::array({json{{"type","text_delta"},{"text","完成"}}}));
            }
            send({{"type","message_delta"},{"delta",{{"stop_reason",request?"end_turn":"tool_use"}}},
                {"usage",{{"input_tokens",10},{"output_tokens",5},{"cache_read_input_tokens",80},{"cache_creation_input_tokens",10}}}});
            send({{"type","message_stop"}});++request;
        };
        expect(loop(c,"test",fake)=="完成"&&request==2);
        expect(c.state.at("tokens")==210&&c.state["meter"]["hit"]==160);
        expect(c.state["meter"]["turn"]["requests"]==2&&c.state["meter"]["last"].contains("firstMs")&&
               c.state["meter"]["last"].contains("firstTextMs"));
        expect(logs["thinking"]=="先检查\n"&&logs["assistant"]=="完成");
        expect(logs["tool_input"].find("你好")!=string::npos&&logs["tool_result"].find("bytes")!=string::npos);
        expect(logs["tool_ok"].find("write")!=string::npos&&logs["tool_fail"].find("unknown")!=string::npos);
        expect(logs["usage"].find("80.0%")!=string::npos&&logs["usage"].find("费用未知")!=string::npos);
        expect(detail(c,json{{"password","sensitive"},{"api_key","sensitive"}}).find("sensitive")==string::npos);
        string actual;std::ifstream(c.cwd/"file",std::ios::binary)>>actual;expect(actual=="你好");
        expect(!writer(sessionPath(c),false));
        history=Conversation{};
        std::ofstream(sessionPath(c),std::ios::app)<<"{";
        history=Conversation{};activate(c);
        expect(history.messages.size()==4);
        logs.clear();restoreReport(c);
        expect(logs["thinking"]=="先检查\n"&&logs["tool_result"].find("bytes")!=string::npos);
        expect(c.state.at("tokens")==210&&c.state["meter"]["hit"]==160);
        bool rejected=false;
        try{
            loop(c,"incomplete",[](const json&,Stream& s){
                s.feed("data: {\"type\":\"message_start\",\"message\":{}}\n");
            });
        }catch(const std::runtime_error&){rejected=true;}
        expect(rejected&&history.messages.size()==5);
        history=Conversation{};activate(c);
        expect(history.messages.size()==5);
        conversationCommand(c,"/name","needle");
        expect(sessions(c,"needle").size()==1);
        history.user(c,string(30000,'a'));
        history.user(c,"keep");
        auto before=history.messages;
        try{history.compact(c,"focus",[](const json&,Stream&){throw std::runtime_error("broken");},50,true);}
        catch(const std::runtime_error&){}
        expect(history.messages==before);
        int summaries=0;
        auto summarize=[&](const json& body,Stream& r){
            expect(!body.contains("tools")&&body.at("model")=="offline");
            if(!summaries)expect(body.at("system").get<string>().find("focus")!=string::npos);
            else expect(body.dump().find("first summary")!=string::npos);
            r.blocks.push_back({{"type","text"},{"text","summary"}});
            r.text=++summaries==1?"first summary":"next summary";
            expect(body["max_tokens"]==2048);
            r.reason="end_turn";r.done=true;r.finalUsage=true;r.usage={{"input_tokens",0},{"output_tokens",10}};
        };
        history.compact(c,"focus",summarize,50,true);
        expect(history.messages.size()==2&&history.messages.back()["content"]=="keep");
        expect(history.messageBytes()==history.messages.dump().size());
        history.user(c,string(5000,'b'));
        int calls=0;
        try{
            loop(c,"last",[&](const json& body,Stream& r){
                if(body.contains("tools")){++calls;throw Overflow();}
                summarize(body,r);
            });
        }catch(const Overflow&){}
        expect(calls==2&&summaries==2&&history.summaryTokens==20);
        conversationCommand(c,"/usage","");
        expect(transcript.find("压缩 offline")!=string::npos&&transcript.find("统计不全")!=string::npos);
        auto original=c.session;
        conversationCommand(c,"/budget","requests 4");
        c.childModel="fast";c.childEffort="low";
        conversationCommand(c,"/child-model","fast");
        conversationCommand(c,"/window","56000");
        expect(history.effective(c)==56000);
        conversationCommand(c,"/window","auto");
        history=Conversation{};c.budget.reset();c.childModel="auto";c.childEffort="auto";
        activate(c);
        expect(c.childModel=="fast"&&c.childEffort=="low"&&!history.customWindow);
        expect(c.budget->snapshot()["requests"]["cap"]==4);
        duplicate(c,original,original+"-clone","");
        c.session+="-clone";activate(c);
        expect(c.budget->snapshot().is_null());
        expect(c.childModel=="fast"&&c.childEffort=="low");
        expect(history.messages.back()["content"]=="last");
        conversationCommand(c,"/archive",original);
        conversationCommand(c,"/restore",original);
        conversationCommand(c,"/export","confirm test.jsonl");
        expect(fs::file_size(c.cwd/"test.jsonl")>0);
        shutdownSkills(c);return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
