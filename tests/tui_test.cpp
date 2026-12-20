#include "../src/tui.cpp"
#include <iostream>
using namespace nil::screen;
int main(){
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
    example.state={"D:\\dev\\示例","deepseek-v4-pro","high","","168 tokens",true};
    example.log.add("user",L"解释这里的逻辑");
    example.log.add("tool",L"✓ read 12 ms");
    example.log.add("assistant",L"先读取配置，再初始化会话。");
    example.paste(L"/会话");
    for(auto& line:example.draw(78,18).rows)std::cout<<utf(line)<<"\n";
    std::cout<<"OK\n";
}

