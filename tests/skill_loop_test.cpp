// Replay production model turns and real child threads without credentials.
// Provide the worker entry point locally so no transport can reach a live model.
#include "nil.hpp"
#define runAgent unusedLiveEntry
#include "model.cpp"
#undef runAgent
#include <iostream>

using namespace nil;
namespace {
bool offered(const json& body,const string& name){
    for(auto& t:body.at("tools"))if(t.at("name")==name)return true;
    return false;
}
json lastResult(const json& body,bool success=true){
    auto& messages=body.at("messages");
    for(auto i=messages.rbegin();i!=messages.rend();++i){
        auto& m=*i;
        auto& blocks=m.at("content");
        if(!blocks.is_array()||blocks.empty()||blocks.back().at("type")!="tool_result")continue;
        auto& b=blocks.back();
        requireSkill(b.at("is_error")==!success,"unexpected tool result: "+b.dump());
        return json::parse(b.at("content").get<string>());
    }
    throw std::runtime_error("missing tool result");
}

struct Reply {
    Stream& s;
    string tag;
    void send(json block,bool tool){
        s.event({{"type","message_start"},{"message",json::object()}});
        s.event({{"type","content_block_start"},{"index",0},{"content_block",block}});
        s.event({{"type","content_block_stop"},{"index",0}});
        s.event({{"type","message_delta"},{"delta",{{"stop_reason",tool?"tool_use":"end_turn"}}},
                 {"usage",{{"input_tokens",12},{"output_tokens",4}}}});
        s.event({{"type","message_stop"}});
    }
    void call(string name,json args){
        send({{"type","tool_use"},{"name",name},{"input",args},{"id",tag}},true);
    }
    void done(){send({{"type","text"},{"text","verified"}},false);}
};

string manifestText(const string& id){
    return R"({"schemaVersion":1,"id":")"+id+R"(","requires":["bash"],"tools":[{"name":")"+id+
        R"(_probe","description":"stdin probe","entry":"probe.sh","inputSchema":{"type":"object","properties":{},"additionalProperties":false},"tests":[{"input":{},"output":{"ok":true,"probe":13}},{"input":{"bad":1},"error":true}]}]})";
}
const string script="read -r value\n[[ \"$value\" == '{}' ]] || exit 1\necho '{\"ok\":true,\"probe\":13}'\n";
void writeFiles(Reply& r,const string& prefix,const string& id,bool first){
    r.call("write",{{"path",prefix+(first?"skill.json":"probe.sh")},{"content",first?manifestText(id):script}});
}
Context context(fs::path root,string session,string project="project"){
    Context c;
    c.root=root;c.cwd=root/fs::u8path(project);c.session=session;
    fs::create_directories(c.cwd/".git");
    c.model="offline";c.thinking="off";
    c.state={{"trusted",true},{"temporary",true}};
    c.emit=[](string){};
    initRuntime(c);initSkills(c);
    return c;
}
void exercise(Context& c,bool delegated){
    string id=delegated?"delegated":"direct",name=id+"_probe",dir,agent;
    int step=0;
    bool fallback=false;
    auto answer=loop(c,"build "+id,[&](const json& body,Stream& stream){
        Reply r{stream,id+std::to_string(step)};
        auto action=[&](string op){r.call("skill",{{"action",op},{"id",id}});};
        switch(step++){
        case 0:
            requireSkill(offered(body,"skill")&&!offered(body,name),"initial catalog");
            requireSkill(body.at("system").get<string>().find("checkout")!=string::npos,"creation instructions");
            return r.call("skill",{{"action","search"},{"query",id}});
        case 1:
            requireSkill(lastResult(body).at("skills").empty(),"expected no match");
            if(delegated)return r.call("subagent",{{"action","spawn"},{"role","skill"},{"skillId",id},
                {"task","prepare files"},{"acceptance","stdin probe"}});
            return action("checkout");
        case 2:
            if(delegated){
                auto a=lastResult(body).at("agent");
                agent=a.at("agentId");
                dir=a.at("candidate").at("path").get<string>()+"/";
                return r.call("subagent",{{"action","wait"},{"agentId",agent},{"waitMs",10000}});
            }
            dir=lastResult(body).at("path").get<string>()+"/";
            return writeFiles(r,dir,id,true);
        case 3:
            if(delegated){
                auto a=lastResult(body).at("agent");
                requireSkill(a.at("status")=="completed"&&a.at("changedFiles").size()==2,a.dump());
                requireSkill(c.state.at("meter").at("children").contains(a.at("childSession").get<string>()),"missing child usage");
                return r.call("read",{{"path",dir+"probe.sh"}});
            }
            lastResult(body);
            return writeFiles(r,dir,id,false);
        case 4:
            lastResult(body);
            return action("diff");
        case 5:lastResult(body);return action("validate");
        case 6:lastResult(body);return action("test");
        case 7:
            requireSkill(lastResult(body).at("passed")==2,"samples");
            requireSkill(!offered(body,name),"candidate exposed before acceptance");
            return action("apply");
        case 8:
            lastResult(body);
            requireSkill(offered(body,name),"new tool missing on next model turn");
            if(delegated){
                auto& add=body.at("messages").back();
                requireSkill(add.at("role")=="system"&&add.at("content").back().at("tool").at("name")==name,
                             "new tool must be referenced after the complete group: "+history.prefix.reason);
                requireSkill(body.at("tools").back().at("defer_loading")==true,"missing deferred declaration");
            }
            return r.call(name,json::object());
        case 9:
            requireSkill(lastResult(body).at("probe")==13,"tool result");
            if(delegated)requireSkill(body.at("messages").dump().find("tool_addition")!=string::npos,"lost reference");
            return r.call("read",{{"path",dir+"probe.sh"}});
        case 10:
            lastResult(body,false);
            if(delegated&&!fallback){
                fallback=true;
                --step;
                throw UpdateRejected();
            }
            if(delegated)requireSkill(body.dump().find("defer_loading")==string::npos&&
                       body.at("messages").dump().find("tool_addition")==string::npos&&offered(body,name),
                       "fallback did not clear deferred declarations");
            return r.done();
        default:throw std::runtime_error("unexpected turn");
        }
    });
    requireSkill(answer=="verified","model did not finish");
}
void reuse(Context& c){
    int step=0;
    loop(c,"reuse",[&](const json& body,Stream& stream){
        Reply r{stream,"again"+std::to_string(step)};
        switch(step++){
        case 0:return r.call("skill",{{"action","search"},{"query","delegated"}});
        case 1:
            requireSkill(lastResult(body).at("skills").contains("delegated"),"missing persisted skill");
            return r.call("skill",{{"action","load"},{"id","delegated"}});
        case 2:
            lastResult(body);
            requireSkill(offered(body,"delegated_probe"),"load failed");
            return r.call("delegated_probe",json::object());
        case 3:
            requireSkill(lastResult(body).at("probe")==13,"cached result");
            return r.done();
        default:throw std::runtime_error("unexpected request");
        }
    });
}
void rejectUpdate(Context& c){
    auto previous=skillCatalog(c).at("skills").at("delegated").at("revision");
    string file;
    int step=0;
    loop(c,"upgrade",[&](const json& body,Stream& stream){
        Reply r{stream,"upgrade"+std::to_string(step)};
        switch(step++){
        case 0:return r.call("skill",{{"action","checkout"},{"id","delegated"}});
        case 1:
            file=lastResult(body).at("path").get<string>()+"/probe.sh";
            return r.call("read",{{"path",file}});
        case 2:return r.call("write",{{"path",file},{"mode","replace"},{"content","exit 7\n"},
                                      {"expectedVersion",lastResult(body).at("version")}});
        case 3:
            lastResult(body);
            return r.call("skill",{{"action","apply"},{"id","delegated"}});
        case 4:
            requireSkill(lastResult(body,false).dump().find("exit 7")!=string::npos,"bad script should fail a sample");
            requireSkill(offered(body,"delegated_probe")&&skillCatalog(c).at("skills").at("delegated").at("revision")==previous,
                         "broken update replaced known-good revision");
            return r.call("delegated_probe",json::object());
        case 5:
            requireSkill(lastResult(body).at("probe")==13,"previous version unavailable");
            return r.done();
        default:throw std::runtime_error("unexpected request");
        }
    });
}
}

namespace nil {
string runAgent(Context& c,const string& prompt){
    requireSkill(c.child&&c.state.at("drafts").size()==1,"wrong role");
    int step=0;
    return loop(c,prompt,[&](const json& body,Stream& stream){
        requireSkill(body.at("tools").size()==3&&offered(body,"write")&&offered(body,"read")&&offered(body,"edit"),"child permissions");
        Reply r{stream,"child"+std::to_string(step)};
        switch(step++){
        case 0:return r.call("write",{{"path","../escape"},{"content","denied"}});
        case 1:lastResult(body,false);return writeFiles(r,"","delegated",true);
        case 2:lastResult(body);return writeFiles(r,"","delegated",false);
        case 3:lastResult(body);return r.done();
        default:throw std::runtime_error("unexpected child request");
        }
    });
}
}
int main(){
    Context c;
    try{
        initData();
        auto root=fs::current_path()/fs::u8path("skill 测试 "+std::to_string(GetTickCount64()));
        requireSkill(fs::create_directory(root),"temp path collision");
        c=context(root,"one");
        exercise(c,false);
        conversationCommand(c,"/budget","requests 50");
        c.models[c.model].inHistory=true;c.models[c.model].addition=true;
        exercise(c,true);
        auto charges=c.budget->snapshot();
        requireSkill(charges.at("requests").at("used")==16&&charges.at("running")==0,
                     "expected 11 main, 1 fallback and 4 child calls "+charges.dump());
        conversationCommand(c,"/budget","off");
        rejectUpdate(c);
        auto next=context(root,"two");
        reuse(next);
        auto other=context(root,"three","another");
        requireSkill(skillCatalog(other).at("skills").empty(),"cross-project skill");
        requireSkill(agentCall(other,{{"action","list"}},true).at("agents").empty(),"cross-session child");
        next.safe=true;
        requireSkill(catalog(next).empty(),"safe mode delegation");
        next.safe=false;next.state["trusted"]=false;
        requireSkill(catalog(next).empty(),"untrusted tools");
        shutdownSkills(c);
        std::cout<<"skill loop passed\n";
    }catch(const std::exception& e){
        shutdownSkills(c);
        std::cerr<<e.what()<<"\n";
        return 1;
    }
}
