#pragma once
#include <nlohmann/json.hpp>
#include <filesystem>
#include <functional>
#include <atomic>
#include <memory>
#include <map>
#include <vector>
namespace nil {
using json=nlohmann::json;
namespace fs=std::filesystem;
using std::string;
struct ModelProfile {
    int window=1048576,output=393216;
    bool addition=false,inHistory=false,image=false;
    std::vector<string> levels={"low","high","max"};
};
class Budget;
struct Context {
    std::shared_ptr<Budget> budget;
    fs::path root,cwd;
    string session,model,thinking,key,rules;
    string childModel="auto",childEffort="auto";
    std::map<string,ModelProfile> models;
    long long modelsTime=0;
    bool safe=false,child=false;
    std::shared_ptr<std::atomic_bool> cancel=std::make_shared<std::atomic_bool>(false);
    std::function<void(string)> emit;
    std::function<void(const string&,const string&)> display;
    std::function<void(const string&,const string&)> streamText;
    std::function<void(string)> progress;
    std::function<void(Context&,const string&,bool)> onBackground;
    // UI validation is deliberately separate from conversation/tool events.
    std::function<void(const json&)> checkUi;
    std::function<void(const fs::path&,const json&)> prepareUi;
    void output(const string& text,const string& role) const {
        if(display)display(text,role);
        else emit(text);
    }
    json state=json::object();
};
struct ProcResult {int code; std::string out,err;};
ProcResult process(const fs::path& cwd, const std::vector<string>& args, string input="", int timeoutMs=300000);
int watchJob(string id);
void initRuntime(Context&);
void reportKeptJobs(Context&);
json backgroundStatus(const Context&,const string& id,bool local);
bool pendingJobs(const Context&);
bool deliverJobs(Context&,bool restoring=false);
json runtimeTools(Context&);
json runtimeCall(Context&,const string&,const json&);
bool runtimeCommand(Context&,const string&);
void initSkills(Context&,json* initialViews=nullptr);
struct SkillText;
json skillTools(Context&,SkillText* instructions=nullptr);
json skillCall(Context&,const string&,const json&);
bool skillCommand(Context&,const string&);
string skillPrompt(Context&);
void shutdownSkills(Context&);
string runAgent(Context&, const string& prompt);
string usageFooter(const Context&);
string modelCache();
void storeModelCache(const string&);
void loadModels(Context&);
void modelsCommand(Context&,const string&);
ModelProfile profile(const Context&);
std::vector<string> modelOptions(const Context&);
std::vector<string> effortOptions(const Context&,bool child=false);
}
namespace nil {
void initData();
string storageReport(const Context&);
fs::path projectRoot(const fs::path& cwd);
json webPost(Context&, const string& endpoint,const json& body);
string agentMessages(Context&);
}
namespace nil {
void activate(Context&);
void conversationCommand(Context&,string,string);
json sessions(Context&,const string& filter="");
string agentStatus(Context&);
void deliver(Context&);
void duplicate(Context&,string source,string id,string node);
void restoreReport(Context&);
string redact(string,const string&);

}
