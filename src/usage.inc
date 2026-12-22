// Model billing and display. Store the calculated price and rate band at
// request time so that switching models or resuming later cannot reprice it.
static constexpr int modelContext=1048576,modelOutput=393216;
static bool peakTime(std::time_t utc){
    utc+=8*3600;
    std::tm t{};
    if(gmtime_s(&t,&utc)!=0)return false;
    return t.tm_wday>=1&&t.tm_wday<=5&&
           ((t.tm_hour>=9&&t.tm_hour<12)||(t.tm_hour>=14&&t.tm_hour<18));
}
static string fixedNumber(double n,int digits){
    std::ostringstream s;
    s<<std::fixed<<std::setprecision(digits)<<n;
    return s.str();
}
static string fee(const json& m){
    if(m.value("unpriced",0))return "费用未知";
    return "≈¥"+fixedNumber(m.value("yuan",0.)+m.value("web",0)*0.005,8);
}
static string speed(const json& m){
    double seconds=m.value("seconds",0.);
    if(!seconds||!m.value("output",0LL))return "— tok/s";
    return fixedNumber(m.at("output").get<double>()/seconds,1)+" tok/s";
}
static string cacheRate(const json& m){
    auto input=m.value("input",0LL);
    if(!input||m.value("noCache",0))return "命中 —";
    return "命中 "+fixedNumber(100.*m.value("hit",0LL)/input,1)+"%";
}
static string usageLine(const json& m){
    if(!m.value("requests",0))return "未收到完整用量";
    return "输入 "+std::to_string(m.at("input").get<long long>())+
           " · 输出 "+std::to_string(m.at("output").get<long long>())+
           " · "+speed(m)+" · "+cacheRate(m)+
           (m.value("noCache",0)?"":" ("+std::to_string(m.value("hit",0LL))+")")+
           " · "+fee(m);
}
string usageFooter(const Context& c){
    string tokens=std::to_string(c.state.value("tokens",0LL))+" tokens";
    auto it=c.state.find("meter");
    if(it==c.state.end()||!it->contains("last"))return tokens;
    auto& m=*it;
    return speed(m.at("last"))+" · "+cacheRate(m)+" · "+fee(m)+" · "+tokens+
           (m.value("missing",0)?" · 部分":"");
}
static void accumulateUsage(json& m,const json& row){
    if(m.is_null())m=json::object();
    for(auto& [key,value]:row.items()){
        if(value.is_number_float())m[key]=m.value(key,0.)+value.get<double>();
        else if(value.is_number_integer())m[key]=m.value(key,0LL)+value.get<long long>();
    }
}
static int recordUsage(Context& c,const Stream& stream,bool summary,bool interrupted){
    auto& m=c.state["meter"];
    if(m.is_null())m=json::object();
    auto& u=stream.usage;
    string prefix=(c.display?string():"\n")+(summary?"压缩":"本次")+(interrupted?"（中断）":"")+" · ";
    if(!stream.finalUsage||!u.contains("input_tokens")||!u["input_tokens"].is_number_integer()||
       !u.contains("output_tokens")||!u["output_tokens"].is_number_integer()){
        m["missing"]=m.value("missing",0)+1;
        c.output(prefix+"未收到完整用量，费用无法估算\n","usage");
        return 0;
    }
    int hit=u.value("cache_read_input_tokens",0),write=u.value("cache_creation_input_tokens",0);
    int miss=u.at("input_tokens").get<int>()+write,out=u.at("output_tokens").get<int>();
    bool pro=c.model=="deepseek-v4-pro";
    bool flash=c.model=="deepseek-v4-flash"||c.model=="deepseek-v4-flash-vision-exp"||c.model=="deepseek-flash";
    bool peak=peakTime(stream.requested);
    string label=(summary?string("压缩 "):c.child?"子任务 ":"主对话 ")+c.model+
                 (!(pro||flash)?" 未知单价":peak?" 高峰":" 平峰");
    double seconds=duration<double>(steady_clock::now()-stream.begin).count();
    json row={{"input",miss+hit},{"output",out},{"hit",hit},{"write",write},{"seconds",seconds},{"requests",1}};
    if(!u.contains("cache_read_input_tokens"))row["noCache"]=1;
    if(!pro&&!flash)row["unpriced"]=1;
    else row["yuan"]=(hit*(pro?0.15:0.02)+miss*(pro?4.5:1.)+out*(pro?13.5:4.))*(peak?2.:1.)/1000000.;
    accumulateUsage(m,row);
    accumulateUsage(m["groups"][label],row);
    m["last"]=row;
    c.output(prefix+usageLine(row)+"\n","usage");
    return miss+hit+out;
}
static void showUsage(Context& c,int summaries){
    auto m=c.state.value("meter",json::object());
    string text="当前分支累计 "+std::to_string(c.state.value("tokens",0LL))+" tokens（含压缩 "+std::to_string(summaries)+"）\n";
    if(m.contains("last"))text+="最近一次 · "+usageLine(m["last"])+"\n";
    if(m.contains("groups")){
        text+="已统计 · "+usageLine(m)+"\n";
        for(auto& [name,row]:m["groups"].items())
            text+=name+" ×"+std::to_string(row.value("requests",0))+" · "+usageLine(row)+"\n";
    }
    if(m.value("web",0))text+="含搜索和抓取 "+std::to_string(m.value("web",0))+" 次 × ¥0.005\n";
    if(m.value("missing",0))text+="统计不全，旧记录或未返回最终用量的请求不参与明细估算。\n";
    if(m.contains("children")){
        text+="已交回的子任务另计\n";
        for(auto& [id,child]:m["children"].items()){
            text+=id+" · "+usageLine(child)+(child.value("missing",0)?"（不完整）":"")+"\n";
            if(child.contains("groups"))for(auto& [name,row]:child["groups"].items())text+="  "+name+" · "+usageLine(row)+"\n";
        }
    }
    c.emit(text+"输出 tok/s = 输出 tokens ÷ 请求总秒数（含等待，不含工具）。命中率按输入加权。\n"
           "人民币估算，北京时间周一至周五 09–12、14–18 时按双倍，未扣法定节假日，以账单为准。\n");
}
