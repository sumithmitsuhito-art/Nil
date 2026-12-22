#include "../src/tui.cpp"
#include <iostream>
#include <stdexcept>
using namespace nil::screen;
W plain(const W& row){
    W out;
    for(size_t i=0;i<row.size();++i){
        if(row[i]==27){
            i=row.find(L'm',i);
            if(i==W::npos)throw std::runtime_error("unterminated escape");
        }
        else out+=row[i];
    }
    return out;
}
W transcript(const Frame& f){
    W all;
    for(auto& row:f.rows)all+=plain(row)+L"\n";
    return all;
}
int main(){
    View auth;
    auth.waiting=true;
    auth.paste(L"  /AUTH sk-FAKE-CREDENTIAL");
    if(transcript(auth.draw(88,25)).find(L"FAKE")!=W::npos)return 30;
    auth.key(VK_RETURN,13);
    if(!auth.waiting||!auth.history.empty()||auth.draft.text!=L"/auth")return 31;
    auth.paste(L" temp");auth.key(VK_RETURN,13);
    if(!auth.pause||auth.answer!=L"/auth temp")return 32;
    auth.waiting=auth.modal=auth.hidden=true;
    auth.paste(L"sk-FAKE-CREDENTIAL");
    if(transcript(auth.draw(88,25)).find(L"FAKE")!=W::npos)return 33;
    auth.key(VK_RETURN,13);
    if(auth.history.size()!=1||auth.answer!=L"sk-FAKE-CREDENTIAL"||
        transcript(auth.draw(88,25)).find(L"FAKE")!=W::npos)return 34;
    View selectView;
    selectView.state.model="deepseek-v4-pro";
    selectView.state.thinking="high";
    selectView.waiting=true;
    selectView.paste(L"/model");
    selectView.key(VK_RETURN,13);
    auto models=transcript(selectView.draw(60,12));
    if(models.find(L"› 当前  deepseek-v4-pro")==W::npos||!selectView.waiting)return 13;
    std::cout<<utf(models);
    selectView.key(VK_UP,0);
    selectView.key(VK_RETURN,13);
    if(selectView.waiting||selectView.answer!=L"/model deepseek-flash")return 14;
    selectView.waiting=true;
    selectView.paste(L"/推理");
    selectView.key(VK_RETURN,13);
    if(transcript(selectView.draw(12,4)).find(L"› ✓ high")==W::npos)return 15;
    selectView.key(VK_DOWN,0);
    if(transcript(selectView.draw(12,4)).find(L"max")==W::npos)return 16;
    selectView.key(VK_ESCAPE,27);
    if(!selectView.waiting||!selectView.picker.empty()||selectView.history.size()!=1)return 17;
    selectView.paste(L"/thinking ");
    selectView.key(VK_RETURN,13);
    selectView.key(VK_DOWN,0);
    selectView.key(VK_RETURN,13);
    if(selectView.answer!=L"/thinking max")return 18;
    selectView.waiting=true;
    selectView.paste(L"/model local");
    selectView.key(VK_RETURN,13);
    if(selectView.answer!=L"/model local")return 19;
    selectView.waiting=true;
    selectView.state.model="local";
    selectView.paste(L"/model");
    selectView.key(VK_RETURN,13);
    if(transcript(selectView.draw(45,12)).find(L"› 当前  local")==W::npos)return 20;
    View v;
    v.waiting=true;
    v.paste(L"中文😀a\u0301\r\nabc");
    if(v.draft.text!=L"中文😀a\u0301\nabc"||width(L"中文😀a\u0301")!=7)return 1;
    v.key(VK_UP,0);
    v.key(VK_END,0);
    v.key(VK_BACK,0);
    v.key(VK_BACK,0);
    if(v.draft.text!=L"中文\nabc")return 2;
    v.key(VK_RETURN,13);
    if(v.answer!=L"中文\nabc")return 3;
    v.key(VK_UP,0);
    if(v.draft.text!=v.answer)return 4;
    v.key(VK_DOWN,0,true);
    v.paste(L"/推理");v.key(VK_TAB,9);
    if(v.draft.text!=L"/thinking ")return 5;
    for(int i=0;i<100;++i)v.log.add("assistant",to_wstring(i)+L"\n");
    v.draw(45,15);
    v.key(VK_PRIOR,0);
    auto first=v.draw(45,15).rows[1];
    v.log.add("assistant",L"more\n");
    if(v.draw(45,15).rows[1]!=first)return 6;
    v.draft.set(L"/");
    for(int w=12;w<96;++w)for(int h=4;h<26;++h){
        auto f=v.draw(w,h);
        if(f.x>=w||f.y>=h||f.rows.size()!=h)return 7;
    }
    View example;
    example.state={"D:\\dev\\示例","deepseek-v4-pro","high","","32.4 tok/s · 命中 95.5% · ≈¥0.123456 · 12345 tokens",true};
    auto& log=example.log;
    log.add("user",L"配置文件的端口是多少？");
    log.add("thinking",L"检查");
    example.draw(78,28);
    log.add("thinking",L"本地配置。\n");
    log.add("tool_start",L"→ read\n");
    log.add("tool_input",L"path: config.ini\n");
    log.add("tool_ok",L"✓ read 12 ms\n");
    log.add("tool_result",L"[server]\nport=8080\n");
    log.add("assistant",L"服务监听端口为 8080。\n");
    log.add("usage",L"输入 200 · 输出 40 · 32.4 tok/s\n");
    auto shown=transcript(example.draw(78,28));
    std::cout<<utf(shown);
    for(auto s:{L"检查本地配置",L"config.ini",L"port=8080",L"✓ read 12 ms",L"服务监听",L"命中 95.5%",L"≈¥0.123456"})
        if(shown.find(s)==W::npos)return 8;
    example.running=true;
    example.paste(L"再查一次");
    example.key('T',20,true);
    example.key('O',15,true);
    example.key(VK_RETURN,13);
    auto folded=transcript(example.draw(78,28));
    if(example.queue.size()!=1||folded.find(L"检查本地")!=W::npos||folded.find(L"port=")!=W::npos||
       folded.find(L"config.ini")!=W::npos||folded.find(L"✓ read 12 ms")==W::npos)return 9;
    example.key('O',15,true);
    example.key('T',20,true);
    log.add("tool_start",L"→ read\n");
    log.add("tool_fail",L"✗ read 2 ms\n");
    log.add("tool_result",wide("missing\x1b[2J\n"));
    auto narrow=transcript(example.draw(35,44));
    for(auto s:{L"检查本地配置",L"port=8080",L"✗ read",L"missing�[2J",L"命中 95.5%",L"≈¥0.123456"})
        if(narrow.find(s)==W::npos)return 10;
    for(int w=12;w<96;++w){
        auto f=example.draw(w,15);
        for(auto& row:f.rows)if(width(plain(row))>w)return 11;
    }
    log.add("assistant",L"FIRST\n");
    for(int i=0;i<17000;++i)log.add("assistant",L"line\n");
    example.draw(78,20);
    log.scroll(-20000);
    if(transcript(example.draw(78,48)).find(L"FIRST")==W::npos)return 12;
    std::cout<<"OK\n";
}

