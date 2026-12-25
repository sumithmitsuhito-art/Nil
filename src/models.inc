// Only explicit refresh performs I/O over the network. Never persist raw responses.
static constexpr long long modelLifetime=7*86400;
static bool expiredModels(const Context& c){
    auto now=std::time(nullptr);
    return c.modelsTime && (c.modelsTime>now || now-c.modelsTime>modelLifetime);
}
ModelProfile profile(const Context& c){
    auto i=c.models.find(c.model);
    if(i==c.models.end())return {};
    auto p=i->second;
    if(expiredModels(c))p.addition=p.inHistory=false;
    return p;
}
std::vector<string> modelOptions(const Context& c){
    std::vector<string> ids;
    if(c.models.empty())ids={"deepseek-flash","deepseek-v4-pro"};
    else for(auto& [id,m]:c.models)ids.push_back(id);
    if(!c.model.empty()&&std::find(ids.begin(),ids.end(),c.model)==ids.end())ids.push_back(c.model);
    return ids;
}
std::vector<string> effortOptions(const Context& c,bool child){
    auto i=c.models.find(child&&c.childModel!="auto"?c.childModel:c.model);
    auto levels=i==c.models.end()?ModelProfile{}.levels:i->second.levels;
    levels.insert(levels.begin(),"off");
    if(child)levels.insert(levels.begin(),"auto");
    return levels;
}
static void checkEffort(const Context& c){
    auto levels=effortOptions(c);
    if(!c.thinking.empty()&&std::find(levels.begin(),levels.end(),c.thinking)==levels.end())
        throw runtime_error("当前模型不支持所选推理强度，请用 /thinking 重新选择");
}
static void requireModel(bool ok){
    if(!ok)throw runtime_error("DeepSeek 模型清单无效，保留原配置");
}
static bool modelId(const string& s){
    return !s.empty()&&s.size()<=96&&s.rfind("sk-",0)!=0&&
        s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")==string::npos;
}
static int modelLimit(const json& m,const char* key,int fallback){
    if(!m.contains(key))return fallback;
    auto& n=m.at(key);
    requireModel(n.is_number_integer()&&n>0&&n<=16777216);
    return n.get<int>();
}
static void installModels(Context& c,const json& reply,long long stamp,bool persist){
    requireModel(reply.is_object()&&reply.contains("data")&&stamp>0);
    auto& data=reply.at("data");
    requireModel(data.is_array()&&!data.empty()&&data.size()<=128);
    std::map<string,ModelProfile> next;
    json clean=json::array();
    for(auto& raw:data){
        requireModel(raw.is_object()&&raw.contains("id")&&raw.at("id").is_string());
        string id=raw.at("id");
        requireModel(modelId(id)&&!next.count(id)&&(c.key.empty()||id.find(c.key)==string::npos));
        auto& p=next[id];
        p.window=modelLimit(raw,"context_window",p.window);
        p.output=modelLimit(raw,"max_output_tokens",p.output);
        if(raw.contains("effort")){
            auto& e=raw.at("effort");
            requireModel(e.contains("supported_levels")&&e.at("supported_levels").is_array());
            p.levels.clear();
            for(auto& level:e.at("supported_levels")){
                if(level!="low"&&level!="medium"&&level!="high"&&level!="max")continue;
                if(std::find(p.levels.begin(),p.levels.end(),level)==p.levels.end())p.levels.push_back(level);
            }
        }
        if(raw.contains("input_modalities")){
            auto& inputs=raw.at("input_modalities");
            requireModel(inputs.is_array());
            p.image=std::find(inputs.begin(),inputs.end(),"image")!=inputs.end();
        }
        if(raw.contains("api_capabilities")){
            auto& caps=raw.at("api_capabilities");
            if(caps.contains("anthropic_messages")){
                auto& api=caps.at("anthropic_messages");
                p.addition=api.contains("tool_update")&&api.at("tool_update")=="addition-only";
                p.inHistory=api.contains("system_prompt_update")&&api.at("system_prompt_update")=="in-history";
            }
        }
        clean.push_back({{"id",id},{"context_window",p.window},{"max_output_tokens",p.output},
            {"input_modalities",p.image?json::array({"text","image"}):json::array({"text"})},
            {"effort",{{"supported_levels",p.levels}}},
            {"api_capabilities",{{"anthropic_messages",{
                {"tool_update",p.addition?"addition-only":"leading-only"},
                {"system_prompt_update",p.inHistory?"in-history":"leading-only"}}}}}});
    }
    if(persist)storeModelCache(json{{"version",1},{"time",stamp},{"data",clean}}.dump());
    c.models.swap(next);
    c.modelsTime=stamp;
}
void loadModels(Context& c){
    try{
        auto raw=modelCache();
        if(raw.empty())return;
        auto j=json::parse(raw,nullptr,false);
        requireModel(j.is_object()&&j.value("version",0)==1&&j.at("time").is_number_integer());
        installModels(c,j,j.at("time"),false);
    }catch(const std::exception&){
        if(c.emit)c.emit("模型清单读取失败，使用内置配置。可用 /models refresh 更新。\n");
    }
}
void modelsCommand(Context& c,const string& arg){
    if(arg=="refresh"){
        if(c.safe)throw runtime_error("安全模式不刷新模型清单");
        if(c.progress)c.progress("正在刷新 DeepSeek 模型清单 · Esc 取消");
        string raw;
        post(c,"/models",nullptr,[&](string s){raw+=s;});
        if(*c.cancel)throw runtime_error("已中止");
        installModels(c,json::parse(raw,nullptr,false),std::time(nullptr),true);
    }else if(!arg.empty())throw runtime_error("/models 或 /models refresh");
    string text=c.models.empty()?"内置默认值 · /models refresh 联网刷新\n":
        "本地清单 · "+std::to_string(std::max(0LL,(std::time(nullptr)-c.modelsTime)/3600))+" 小时前"+
        (expiredModels(c)?" · 已过期，停用增量更新\n":"\n");
    text+="子任务 · 模型 "+c.childModel+" · 推理 "+c.childEffort+"\n";
    for(auto& id:modelOptions(c)){
        auto i=c.models.find(id);
        bool known=i!=c.models.end();
        ModelProfile p=known?i->second:ModelProfile{};
        text+=(id==c.model?"* ":"  ")+id+(known?"":"（默认值）")+" · 窗口 "+std::to_string(p.window)+
            " · 输出 "+std::to_string(p.output)+" · off";
        for(auto& level:p.levels)text+="/"+level;
        text+=p.inHistory&&p.addition&&!expiredModels(c)?" · 可追加工具":" · 完整工具表";
        if(p.image)text+=" · 模型支持图片（本客户端仅文本）";
        text+="\n";
    }
    c.emit(redact(text,c.key));
}
