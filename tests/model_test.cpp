// Exercise the production parser and loop without a network transport or API key.
#include "model.cpp"
#include <iostream>

using namespace nil;
static void expect(bool ok){
    if(!ok)throw std::runtime_error("offline assertion failed");
}
int wmain(){
    try{
        Context c;
        wchar_t exe[32768];GetModuleFileNameW(nullptr,exe,32768);
        c.root=fs::canonical(exe).parent_path();
        c.session="smoke-"+std::to_string(GetTickCount64());
        c.cwd=fs::current_path()/c.session;
        expect(fs::create_directory(c.cwd));
        fs::create_directory(c.cwd/".git");
        c.state["trusted"]=true;
        c.emit=[](string s){std::cout<<s;};
        c.model="offline";c.thinking="high";
        initData();initRuntime(c);initSkills(c);
        int request=0;
        auto fake=[&](const json& body,Stream& stream){
            auto send=[&](json e){
                auto line="data: "+e.dump()+"\r\n\r\n";
                for(char byte:line)stream.feed(string(1,byte));
            };
            send({{"type","message_start"},{"message",json::object()}});
            int index=0;
            auto block=[&](json b,json deltas){
                send({{"type","content_block_start"},{"index",index},{"content_block",b}});
                for(auto& d:deltas)send({{"type","content_block_delta"},{"index",index},{"delta",d}});
                send({{"type","content_block_stop"},{"index",index++}});
            };
            if(!request){
                expect(body.at("tools").size()>=8);
                block({{"type","thinking"},{"thinking",""}},json::array({json{{"type","signature_delta"},{"signature","sig"}}}));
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
            send({{"type","message_delta"},{"delta",{{"stop_reason",request?"end_turn":"tool_use"}}}});
            send({{"type","message_stop"}});++request;
        };
        expect(loop(c,"test",fake)=="完成"&&request==2);
        string actual;std::ifstream(c.cwd/"file",std::ios::binary)>>actual;expect(actual=="你好");
        std::ofstream(sessionPath(c),std::ios::app)<<"{";
        history=Conversation{};activate(c);
        expect(history.messages.size()==4);
        bool rejected=false;
        try{
            loop(c,"incomplete",[](const json&,Stream& s){
                s.feed("data: {\"type\":\"message_start\",\"message\":{}}\n");
            });
        }catch(const std::runtime_error&){rejected=true;}
        expect(rejected&&history.messages.size()==5);
        history=Conversation{};activate(c);
        expect(history.messages.size()==5);
        shutdownSkills(c);return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
