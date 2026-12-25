#include "workflow.hpp"
#include <windows.h>
#include <fstream>
#include <future>
#include <set>
#include <deque>
#include <mutex>
#include <algorithm>
#include <sstream>

namespace nil {
namespace {
using std::vector;
using std::wstring;
using Clock=std::chrono::steady_clock;
bool ordinary(const fs::path& p){
    auto a=GetFileAttributesW(p.c_str());
    return a!=INVALID_FILE_ATTRIBUTES&&!(a&FILE_ATTRIBUTE_REPARSE_POINT);
}
string fold(string s){
    for(auto& c:s)if(c>='A'&&c<='Z')c+=32;
    return s;
}
}
bool rememberInput(const string& s){
    if(s.empty()||s.size()>16384)return false;
    auto lower=fold(s);
    for(auto key:{"/auth","sk-","api_key","apikey","api-key","secret","bearer ","password",
                  "authorization","cookie","private key","private_key","token=","token:","--token","密钥=","密码="})
        if(lower.find(key)!=string::npos)return false;
    for(unsigned char c:s)if((c<32&&c!='\r'&&c!='\n'&&c!='\t')||c==127)return false;
    size_t i=0;
    bool text=false;
    while((i=s.find_first_not_of(" \r\n\t",i))!=string::npos){
        if(s[i]=='!')return false;
        if(lower.compare(i,7,"/skills")==0){
            auto op=lower.find_first_not_of(" \t",i+7);
            if(op!=string::npos&&lower.compare(op,5,"write")==0)return false;
        }
        text=true;
        i=s.find_first_of("\r\n",i);
    }
    return text;
}

vector<string> projectInputs(const Context& c){
    vector<string> result;
    if(c.state.value("temporary",false))return result;
    auto dir=c.root/"data"/"sessions";
    if(!ordinary(dir))return result;
    using File=std::pair<fs::file_time_type,fs::path>;
    vector<File> files;
    std::error_code ec;
    const auto end=Clock::now()+std::chrono::milliseconds(180);
    size_t inspected=0;
    for(fs::directory_iterator it(dir,ec),last;!ec&&it!=last&&++inspected<=4096;it.increment(ec)){
        if(Clock::now()>end)break;
        auto p=it->path();
        if(p.extension()!=L".jsonl"||!ordinary(p)||!it->is_regular_file(ec))continue;
        auto stamp=it->last_write_time(ec);
        if(!ec)files.emplace_back(stamp,p);
    }
    std::sort(files.rbegin(),files.rend());
    // Read bounded tails so one long conversation cannot stall startup.
    using Entry=std::pair<long long,string>;
    vector<Entry> recent;
    size_t budget=4*1024*1024;
    for(size_t n=0;n<files.size()&&n<128&&budget&&Clock::now()<end;++n){
        std::ifstream f(files[n].second,std::ios::binary|std::ios::ate);
        std::streamoff size=f.tellg();
        if(size<=0)continue;
        auto bytes=std::min<size_t>({size_t(size),budget,512*1024});
        budget-=bytes;
        f.seekg(size-bytes);
        string data(bytes,'\0');
        f.read(data.data(),bytes);
        std::istringstream in(data);
        string line;
        if(bytes<size)std::getline(in,line);
        vector<Entry> local;
        bool archived=false;
        while(std::getline(in,line)){
            if(Clock::now()>end)break;
            if(line.find("\"messages\"")==string::npos&&line.find("\"archived\"")==string::npos)continue;
            auto e=json::parse(line,nullptr,false);
            if(!e.is_object()||!e.contains("project")||e["project"]!=c.state.at("project")||e["child"]!=false)continue;
            if(e["archived"].is_boolean())archived=e["archived"]==true;
            if(e["event"]=="agent_report")continue;
            if(!e["messages"].is_array()||!e["time"].is_number_integer())continue;
            for(auto& m:e["messages"]){
                if(!m.is_object()||m["role"]!="user"||!m["content"].is_string())continue;
                auto& s=m["content"].get_ref<const string&>();
                if(rememberInput(s)&&(c.key.empty()||s.find(c.key)==string::npos))
                    local.emplace_back(e["time"].get<long long>(),s);
            }
        }
        if(!archived)recent.insert(recent.end(),local.begin(),local.end());
    }
    std::stable_sort(recent.begin(),recent.end(),[](auto& a,auto& b){return a.first<b.first;});
    std::set<string> seen;
    for(auto it=recent.rbegin();it!=recent.rend()&&result.size()<300;++it)
        if(seen.insert(it->second).second)result.push_back(it->second);
    std::reverse(result.begin(),result.end());
    return result;
}

namespace {
// Match one path component, backtracking only to the most recent star.
bool component(const wstring& pattern,const wstring& name){
    size_t i=0,j=0,star=wstring::npos,next=0;
    while(j<name.size()){
        if(i<pattern.size()&&pattern[i]=='*'){star=++i;next=j;continue;}
        if(i<pattern.size()&&(pattern[i]=='?'||pattern[i]==name[j])){++i;++j;continue;}
        if(star==wstring::npos)return false;
        i=star;j=++next;
    }
    while(i<pattern.size()&&pattern[i]=='*')++i;
    return i==pattern.size();
}
vector<wstring> split(const wstring& value){
    std::wistringstream input(value);
    vector<wstring> parts;
    for(wstring part;std::getline(input,part,L'/');)parts.push_back(part);
    return parts;
}
struct Rule {
    size_t offset;
    bool negate,dirOnly,anchored;
    vector<wstring> parts;
    bool matches(const vector<wstring>& path,bool dir)const{
        if(dirOnly&&!dir)return false;
        if(!anchored)return component(parts.front(),path.back());
        size_t i=0,j=offset,star=wstring::npos,next=0;
        while(j<path.size()){
            if(i<parts.size()&&parts[i]==L"**"){star=++i;next=j;continue;}
            if(i<parts.size()&&component(parts[i],path[j])){++i;++j;continue;}
            if(star==wstring::npos)return false;
            i=star;j=++next;
        }
        return i==parts.size();
    }
};
bool rulesFor(const fs::path& dir,size_t offset,vector<Rule>& rules){
    auto p=dir/L".gitignore";
    if(!ordinary(p))return true;
    std::ifstream f(p,std::ios::binary|std::ios::ate);
    if(!f||f.tellg()>65536)return false;
    f.seekg(0);
    for(string line;std::getline(f,line);){
        if(line.compare(0,3,"\xef\xbb\xbf")==0)line.erase(0,3);
        while(!line.empty()&&(line.back()=='\r'||line.back()==' '))line.pop_back();
        if(line.empty()||line.front()=='#')continue;
        bool negate=line.front()=='!',dirOnly=line.back()=='/';
        if(negate)line.erase(0,1);
        if(dirOnly&&!line.empty())line.pop_back();
        bool anchored=line.find('/')!=string::npos;
        if(!line.empty()&&line.front()=='/')line.erase(0,1);
        if(line.empty())continue;
        if(rules.size()>=1024||line.size()>1024)return false;
        rules.push_back({offset,negate,dirOnly,anchored,split(fs::u8path(fold(line)).generic_wstring())});
    }
    return true;
}
using Index=vector<std::pair<string,string>>;
struct Scan {
    fs::path installation;
    Index index;
    vector<Rule> rules;
    vector<wstring> parts;
    size_t visited=0;
    Clock::time_point end=Clock::now()+std::chrono::seconds(2);
    bool ignored(bool directory){
        static const std::set<wstring> skip={L".git",L".hg",L".svn",L"build",L"dist",L"out",L"target",
            L"node_modules",L".vs",L".venv",L"__pycache__",L"cmakefiles",L".cache"};
        if(directory&&(skip.count(parts.back())||parts.back().find(L"cmake-build-")==0))return true;
        if(parts.back()==L".git")return true;
        for(auto i=rules.rbegin();i!=rules.rend();++i)
            if(i->matches(parts,directory))return !i->negate;
        return false;
    }
    void walk(const fs::path& dir,const string& prefix){
        if(!ordinary(dir)||parts.size()>48||!rulesFor(dir,parts.size(),rules))return;
        bool atInstall=!installation.empty()&&!_wcsicmp(dir.c_str(),installation.c_str());
        std::error_code ec;
        for(fs::directory_iterator it(dir,ec),last;!ec&&it!=last;it.increment(ec)){
            if(++visited>30000||index.size()>=16000||Clock::now()>end)return;
            auto path=it->path();
            auto attr=GetFileAttributesW(path.c_str());
            if(attr==INVALID_FILE_ATTRIBUTES||(attr&FILE_ATTRIBUTE_REPARSE_POINT))continue;
            bool directory=attr&FILE_ATTRIBUTE_DIRECTORY;
            auto name=path.filename().u8string();
            if(atInstall&&directory&&(fold(name)=="data"||fold(name)=="runtime"))continue;
            if(prefix.size()+name.size()>1024)continue;
            parts.push_back(fs::u8path(fold(name)).wstring());
            if(!ignored(directory)){
                auto relative=prefix+name+(directory?"/":"");
                index.emplace_back(fold(relative),relative);
                if(directory){
                    auto count=rules.size();
                    walk(path,relative);
                    rules.resize(count);
                }
            }
            parts.pop_back();
        }
    }
    Index run(fs::path project,const fs::path& cwd){
        for(auto& part:cwd.lexically_relative(project)){
            if(part==L".")continue;
            if(part==L".."||!rulesFor(project,parts.size(),rules))return {};
            parts.push_back(fs::u8path(fold(part.u8string())).wstring());
            // An explicitly selected startup directory can itself be inside build/.
            project/=part;
        }
        walk(cwd,"");
        std::sort(index.begin(),index.end());
        return std::move(index);
    }
};
struct Paths {
    fs::path installation;
    std::mutex mutex;
    std::future<Index> pending;
    Index current;
    Clock::time_point refresh{};
    void update(fs::path cwd,fs::path project){
        refresh=Clock::now()+std::chrono::seconds(20);
        pending=std::async(std::launch::async,[cwd,project,app=installation]{return Scan{app}.run(project,cwd);});
    }
};
}
PathSource pathSource(const fs::path& cwd,const fs::path& project,fs::path installation){
    auto state=std::make_shared<Paths>();
    state->installation=std::move(installation);
    state->update(cwd,project);
    return [=](const string& input){
        vector<string> hits;
        std::lock_guard<std::mutex> lock(state->mutex);
        try{
            if(state->pending.valid()&&state->pending.wait_for(std::chrono::seconds(0))==std::future_status::ready)
                state->current=state->pending.get();
            if(!state->pending.valid()&&Clock::now()>state->refresh)state->update(cwd,project);
        }catch(const std::exception&){return hits;}
        auto q=fold(input);
        std::replace(q.begin(),q.end(),'\\','/');
        if(q.find("./")==0)q.erase(0,2);
        vector<string> children,other;
        for(auto& [key,path]:state->current){
            auto pos=key.find(q);
            if(pos==string::npos)continue;
            auto slash=key.find('/',q.size());
            auto& bucket=pos?other:(slash==string::npos||slash+1==key.size()?hits:children);
            if(bucket.size()<64)bucket.push_back(path);
            if(hits.size()==64)break;
        }
        for(auto more:{&children,&other})for(auto& p:*more)if(hits.size()<64)hits.push_back(p);
        return hits;
    };
}
}
