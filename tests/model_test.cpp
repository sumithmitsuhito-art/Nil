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
        h.request(c,{{"max_tokens",30000}},clipped,[](const json&,Stream& r){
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
int wmain(int argc,wchar_t** argv){
    try{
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
        expect(c.state["meter"]["turn"]["requests"]==2&&c.state["meter"]["last"].contains("firstMs"));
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
        c.childModel="fast";c.childEffort="low";
        conversationCommand(c,"/child-model","fast");
        conversationCommand(c,"/window","56000");
        expect(history.effective(c)==56000);
        conversationCommand(c,"/window","auto");
        history=Conversation{};c.childModel="auto";c.childEffort="auto";
        activate(c);
        expect(c.childModel=="fast"&&c.childEffort=="low"&&!history.customWindow);
        duplicate(c,original,original+"-clone","");
        c.session+="-clone";activate(c);
        expect(c.childModel=="fast"&&c.childEffort=="low");
        expect(history.messages.back()["content"]=="last");
        conversationCommand(c,"/archive",original);
        conversationCommand(c,"/restore",original);
        conversationCommand(c,"/export","confirm test.jsonl");
        expect(fs::file_size(c.cwd/"test.jsonl")>0);
        shutdownSkills(c);return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
