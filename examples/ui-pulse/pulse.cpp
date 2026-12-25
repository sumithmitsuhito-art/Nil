// Standalone Nil UI protocol v1 example. No terminal access or model API.
#include <nlohmann/json.hpp>
#include <iostream>
#include <string>
#include <vector>

using Json=nlohmann::json;
int main(){
    std::vector<std::string> rows;
    bool summary=true;
    size_t frames=0;
    std::string line;
    while(std::getline(std::cin,line)){
        const auto event=Json::parse(line);
        const std::string type=event.at("type");
        Json answer={{"seq",event.at("seq")}};
        if(type=="open"){
            if(event.at("protocol")!=1)return 2;
            answer["protocol"]=1;
        }else{
            if(type=="snapshot")rows.assign(event.at("height").get<size_t>(),"");
            else if(type!="patch")return 3;
            for(const auto& change:event.at("rows"))
                rows.at(change.at(0).get<size_t>())=change.at(1).get<std::string>();
            for(const auto& key:event.at("keys"))if(key==4)summary=!summary;
            answer["draw"]=Json::array();
            if(!event.at("trial").get<bool>())++frames;
            if(summary&&rows.size()>3&&event.at("cursor").at(1)!=0){
                const std::string state=event.at("running").get<bool>()?"WORK":"IDLE";
                std::string title="  Pulse  /  "+state+"  /  "+event.at("model").get<std::string>()+
                    "  /  "+std::to_string(frames)+" frames   F4 切换";
                answer["draw"].push_back({{"row",0},{"style","accent"},{"text",title}});
            }
        }
        std::cout<<answer.dump()<<'\n'<<std::flush;
    }
}
