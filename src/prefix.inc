// Wire-only history. Never persist synthetic system events as user messages.
// A journal branch, recovery or compaction always starts from the effective tools.
struct RequestPrefix {
    string model,base,system,reason;
    json tools=json::array(),revisions=json::object();
    std::map<string,string> instructions;
    std::map<size_t,json> events;
    bool incremental=false;
    int extraBytes=0;
    static bool extends(const json& before,const json& after){
        for(auto& [id,value]:before.items())
            if(!after.contains(id)||after.at(id)!=value)return false;
        return true;
    }
    static bool dynamic(const string& name){
        static const std::set<string> fixed={"read","bash","edit","write","websearch","webfetch","skill","subagent"};
        return !fixed.count(name);
    }
    void prepare(const Context& c,const string& core,const SkillText& skills,const json& current,
                 const json& versions,const json& history){
        auto caps=profile(c);
        bool enabled=caps.addition&&caps.inHistory&&!c.safe&&!c.child&&!current.empty();
        auto& fixed=core;
        auto rebuild=[&](string why){
            model=c.model;base=fixed;system=core+skills.full();instructions=skills.instructions;
            tools=current;revisions=versions;incremental=enabled;
            events.clear();extraBytes=0;reason=why;
        };
        if(model.empty())return rebuild("首次完整声明");
        if(model!=c.model||incremental!=enabled)return rebuild("模型或能力变化");
        if(base!=fixed||!extends(revisions,versions))return rebuild("规则、目录或版本变化");
        for(auto& [id,text]:instructions){
            auto i=skills.instructions.find(id);
            if(i==skills.instructions.end()||i->second!=text)return rebuild("说明变更");
        }
        if(!enabled){
            if(current==tools&&instructions==skills.instructions&&revisions==versions)reason="完整声明未变";
            else rebuild("完整声明更新");
            return;
        }
        std::map<string,const json*> offered;
        for(auto& t:current)offered.emplace(t.at("name").get<string>(),&t);
        for(auto t:tools){
            auto it=offered.find(t.at("name").get<string>());
            t.erase("defer_loading");
            if(it==offered.end()||t!=*it->second)return rebuild("工具移除或替换");
            offered.erase(it);
        }
        json additions=json::array(),blocks=json::array();
        for(auto& [id,text]:skills.instructions)if(!instructions.count(id))
            blocks.push_back({{"type","text"},{"text",text}});
        for(auto& [name,t]:offered){
            if(!dynamic(name))return rebuild("内置权限变化");
            additions.push_back(*t);
            additions.back()["defer_loading"]=true;
            blocks.push_back({{"type","tool_addition"},{"tool",{{"type","tool_reference"},{"name",name}}}});
        }
        if(blocks.empty()){reason=events.empty()?"完整声明未变":"回放追加记录";return;}
        if(history.empty()||history.back().at("role")!="user"||events.size()>=32)
            return rebuild("重建加载边界");
        // User commands apply before the next user text. An entire batch of tool
        // results must stay immediately after its original assistant message.
        size_t pos=history.size()-(history.back().at("content").is_string()?1:0);
        if(!pos||events.count(pos))return rebuild("重建加载边界");
        for(auto& t:additions)tools.push_back(std::move(t));
        instructions=skills.instructions;revisions=versions;
        events[pos]={{"role","system"},{"content",std::move(blocks)}};
        extraBytes+=int(events[pos].dump().size()+1);
        reason="追加 "+std::to_string(additions.size())+" 个工具和对应说明";
    }
    json render(const json& history)const{
        if(events.empty())return history;
        json out=json::array();
        for(size_t i=0;i<=history.size();++i){
            if(auto e=events.find(i);e!=events.end())out.push_back(e->second);
            if(i<history.size())out.push_back(history[i]);
        }
        return out;
    }
};
