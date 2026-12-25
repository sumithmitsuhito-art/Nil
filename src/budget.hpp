#pragma once
#include "nil.hpp"
#include <algorithm>
#include <mutex>
#include <sstream>
#include <stdexcept>

namespace nil {
// One ledger per main session. Only the parent journal persists snapshots.
// It is deliberately independent of branch selection and the usage display.
class Budget {
    struct Limit {
        long long used=0,cap=-1;
        bool warned=false;
        bool full()const{return cap>=0&&used>=cap;}
        string label(const string& name)const{
            return name+" "+std::to_string(used)+"/"+(cap<0?"不限":std::to_string(cap));
        }
        string alert(const string& name){
            if(cap<0||warned||used*5<cap*4)return {};
            warned=true;
            return label(name)+(full()?" 已到上限":" 已达 80%")+"\n";
        }
        json encode()const{return {{"used",used},{"cap",cap},{"warned",warned}};}
        void restore(const json& j){
            used=j.at("used");cap=j.at("cap");warned=j.value("warned",false);
            if(used<0||cap< -1||cap>1000000000000LL||used>1000000000000000LL)
                throw std::runtime_error("预算记录超出范围");
        }
    };
    Limit tokens,requests,pages;
    mutable std::mutex gate;
    long long pending=0;
    int running=0;
    bool uncertain=false;
    bool enabled()const{return tokens.cap>=0||requests.cap>=0||pages.cap>=0;}
    string status()const{
        if(!enabled())return "会话预算未启用。/budget tokens 200000  ·  /budget requests 20  ·  /budget web 5\n";
        string s="预算（主任务、子任务与压缩共享） · "+tokens.label("Token")+" · "+
            requests.label("模型请求")+" · "+pages.label("搜索与抓取");
        if(running)s+=" · 在途 "+std::to_string(running)+"，预留 "+std::to_string(pending)+" Token";
        if(uncertain)s+=" · 用量不全，Token 限制启用时暂停模型请求";
        return s+"\n/budget reset 清零，/budget off 关闭。输入按估算预留，实际用量可能超过预留。\n";
    }
public:
    explicit Budget(const json& j=nullptr){
        if(j.is_null())return;
        tokens.restore(j.at("tokens"));requests.restore(j.at("requests"));pages.restore(j.at("web"));
        uncertain=j.value("uncertain",false)||j.value("running",0)>0;
    }
    json snapshot()const{
        std::lock_guard lock(gate);
        if(!enabled())return nullptr;
        return {{"tokens",tokens.encode()},{"requests",requests.encode()},{"web",pages.encode()},
                {"running",running},{"uncertain",uncertain}};
    }
    string command(const string& arg){
        std::lock_guard lock(gate);
        if(arg.empty())return status();
        if(running)throw std::runtime_error("存在在途模型请求，完成或取消后再改预算");
        if(arg=="off"){tokens={};requests={};pages={};uncertain=false;}
        else if(arg=="reset"){
            for(auto* l:{&tokens,&requests,&pages}){l->used=0;l->warned=false;}
            uncertain=false;
        }else{
            std::istringstream in(arg);
            string key,value,extra;in>>key>>value>>extra;
            Limit* which=key=="tokens"?&tokens:key=="requests"?&requests:key=="web"?&pages:nullptr;
            if(!which||value.empty()||!extra.empty()||value.size()>12||
               value.find_first_not_of("0123456789")!=string::npos)
                throw std::runtime_error("/budget tokens|requests|web 非负整数，或 /budget reset|off");
            which->cap=std::stoll(value);which->warned=false;
        }
        return status();
    }
    string footer()const{
        std::lock_guard lock(gate);
        if(!enabled())return {};
        if(tokens.full()||requests.full()||(tokens.cap>=0&&uncertain))return " · 模型预算暂停";
        if(pages.full())return " · 网页预算暂停";
        return " · /budget";
    }
    string web(){
        std::lock_guard lock(gate);
        if(!enabled())return {};
        if(pages.full())throw std::runtime_error("网页请求预算已用完，请检查 /budget");
        ++pages.used;
        return pages.alert("搜索与抓取");
    }
    bool tokenLimit()const{
        std::lock_guard lock(gate);
        return tokens.cap>=0;
    }
    // Reserve the estimated input and the largest remaining output in one lock.
    long long begin(int input,int& output){
        std::lock_guard lock(gate);
        if(!enabled())return -1;
        if(requests.full())throw std::runtime_error("模型请求次数已用完，请调整 /budget 后 /retry");
        long long reserved=0;
        if(tokens.cap>=0){
            if(input<=0)throw std::runtime_error("预算发生变化，请重试");
            if(uncertain)throw std::runtime_error("有未确认用量，核对后 /budget reset 或 /budget off");
            auto available=tokens.cap-tokens.used-pending-input;
            if(available<=0)throw std::runtime_error("Token 预算不足或已被在途请求预留，请检查 /budget");
            output=int(std::min<long long>(available,output));
            reserved=input+static_cast<long long>(output);
        }
        pending+=reserved;
        ++requests.used;++running;
        return reserved;
    }
    string finish(long long reservation,int actual,bool unknown){
        if(reservation<0)return {};
        std::lock_guard lock(gate);
        pending-=reservation;--running;
        tokens.used+=actual;
        uncertain|=unknown;
        return requests.alert("模型请求")+tokens.alert("Token");
    }
};
struct ModelCharge {
    std::shared_ptr<Budget> ledger;
    long long reserved=-1;
    ModelCharge(Context& c,json& body,int estimate):ledger(c.budget){
        if(!ledger)return;
        int output=body.at("max_tokens");
        reserved=ledger->begin(estimate,output);
        body["max_tokens"]=output;
    }
    string settle(int actual,bool unknown){
        if(reserved<0)return {};
        auto ticket=reserved;reserved=-1;
        return ledger->finish(ticket,actual,unknown);
    }
    ~ModelCharge(){
        if(reserved>=0)try{settle(0,true);}catch(...){}
    }
};
inline void reportBudget(Context& c,const string& notice){
    if(!notice.empty()&&c.emit)c.emit("预算提醒 · "+notice);
}
}
