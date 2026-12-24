#include "../src/tui.cpp"
#include <iostream>
#include <stdexcept>
using namespace nil::screen;
W visibleText(const W& s){
    W text;
    for(size_t i=0;i<s.size();++i){
        if(s[i]!=27){text+=s[i];continue;}
        if(++i==s.size()||s[i]!='[')throw std::runtime_error("escape");
        while(++i<s.size()&&(rich::digit(s[i])||s[i]==';')){}
        if(i==s.size()||s[i]!='m')throw std::runtime_error("unexpected terminal control");
    }
    return text;
}
W drawLog(Log& log,int columns){
    log.invalidateTail();
    log.layout(columns);
    W result;
    for(auto& row:log.cache){
        auto s=visibleText(row);
        if(width(s)>columns)throw std::runtime_error("overflow");
        result+=s+L"\n";
    }
    return result;
}
int main(){
    Log log;
    log.add("assistant",L"## 结论\n- **中文** 和 `未完成");
    if(drawLog(log,60).find(L"• 中文 和 `未完成")==W::npos)return 1;
    log.add("assistant",L"`\n> 说明\n````CPP\nconst int x = 42; // 注释\n```\n````\n~~~diff\n@@ -1 +1 @@\n- old\n+ new\n~~~\n");
    log.add("system",L"- 删除\n+ 新增\n");
    log.add("tool_result",wide("**literal**\x1b[2J"));
    W text=drawLog(log,64);
    std::cout<<utf(text);
    for(auto part:{L"• 中文 和 未完成",L"│ 说明",L"1 │ const int",L"2 │ ```",L"**literal**�[2J"})
        if(text.find(part)==W::npos)return 2;
    W all;
    for(auto& row:log.cache)all+=row;
    for(auto part:{sky+L"const",gold+L"42",muted+L"// 注释",red+L"- old",mint+L"+ new",red+L"- 删除",mint+L"+ 新增"})
        if(all.find(part)==W::npos)return 3;
    log.toggle(log.details);
    if(drawLog(log,64).find(L"literal")!=W::npos)return 4;
    log.toggle(log.details);
    log.add("assistant",L"\n1. 中文👩‍💻中文e\u0301\n```py\nprint('中文')\n");
    for(int w=12;w<84;++w){
        auto view=drawLog(log,w);
        if(view.find(L"👩‍💻")==W::npos||view.find(L"e\u0301")==W::npos)return 5;
    }
    Log longLines;
    longLines.add("assistant",L"- abcdefghijklmnop\n```py\n"+W(90,'x'));
    if(drawLog(longLines,12).find(L"• abcdefgh\n   ijklmnop")==W::npos)return 6;
    auto wideView=drawLog(longLines,40);
    if(wideView.find(L"1 │ x")==W::npos||wideView.find(L"1 │ x")!=wideView.rfind(L"1 │ x"))return 7;
    longLines.add("assistant",L"\n```\n正常");
    if(drawLog(longLines,40).find(L"│ 正常")!=W::npos)return 8;
    std::cout<<"OK\n";
}
