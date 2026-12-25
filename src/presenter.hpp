// Optional local compositor. The wire format carries printable text cells only.
// Protected prompts and application state never delegate input handling.
struct Presenter {
    using J=nlohmann::json;
    std::unique_ptr<ViewPeer> peer;
    string id,revision;
    int seq=0,w=0;
    vector<W> last;
    bool refresh=true;
    ULONGLONG lastRequest=0;
    explicit Presenter(std::unique_ptr<ViewPeer> remote,const Surface& view)
        :peer(std::move(remote)),id(view.id),revision(view.revision){
        auto result=transact({{"type","open"},{"protocol",1},{"id",id},{"revision",revision}},1500);
        ui::check(result.value("protocol",0)==1,"原生界面不兼容");
    }
    J transact(J request,unsigned deadline){
        request["seq"]=++seq;
        auto result=J::parse(peer->request(request.dump(),deadline));
        ui::check(result.is_object()&&result.at("seq")==seq,"界面帧编号错误");
        lastRequest=GetTickCount64();
        return result;
    }
    static W plain(const W& row){
        W result;
        for(size_t i=0;i<row.size();++i){
            if(row[i]==27){
                auto end=row.find(L'm',i+1);
                if(end==W::npos)break;
                i=end;
            }else if(row[i]>=32)result+=row[i];
        }
        return result;
    }
    static const W& color(const string& name){
        if(name=="text")return ink;
        if(name=="dim")return muted;
        if(name=="error")return red;
        if(name=="warning")return gold;
        if(name=="accent")return mint;
        if(name=="secondary")return sky;
        throw std::runtime_error("未知界面颜色");
    }
    void render(Frame& frame,const Surface& view,int columns,const TuiStatus& status,bool running,
                vector<int>& keys,bool probe=false){
        int height=int(frame.rows.size());
        bool snapshot=refresh||w!=columns||int(last.size())!=height;
        J changes=J::array();
        for(int i=0;i<height;++i)if(snapshot||frame.rows[i]!=last[i])
            changes.push_back({i,utf(plain(frame.rows[i]))});
        J request={{"type",snapshot?"snapshot":"patch"},{"width",columns},{"height",height},
            {"cursor",{frame.x,frame.y}},{"running",running},{"model",status.model},
            {"rows",std::move(changes)},{"keys",keys},{"trial",probe}};
        keys.clear();
        auto reply=transact(std::move(request),probe?1200:180);
        ui::fields(reply,{"seq","draw","cursor"});
        const auto& draw=reply.at("draw");
        ui::check(draw.is_array()&&draw.size()<=frame.rows.size(),"无效行数");
        // Save unmodified rows for incremental updates. Each response describes
        // fresh overrides of the base frame; omitted lines keep the host content.
        last=frame.rows;w=columns;refresh=probe;
        std::set<int> seen;
        for(auto& row:draw){
            ui::fields(row,{"row","text","style"});
            int at=ui::integer(row,"row",-1,0,height-1);
            ui::check(at>=0&&seen.insert(at).second,"行号重复或无效");
            auto& text=row.at("text").get_ref<const string&>();
            if(!text.empty())ui::label(row.at("text"),"绘制文本",16384);
            frame.rows[at]=view.colorize(color(row.value("style","text")))+clip(flat(wide(text)),columns);
        }
        if(reply.contains("cursor")){
            auto& cursor=reply.at("cursor");
            ui::check(cursor.is_array()&&cursor.size()==2&&cursor[0].is_number_integer()&&cursor[1].is_number_integer()&&
                      cursor[0]>=0&&cursor[0]<columns&&cursor[1]>=0&&cursor[1]<height,"光标越界");
            frame.x=cursor[0].get<int>();frame.y=cursor[1].get<int>();
        }
        // This indicator and emergency key are owned by the host.
        if(height>1){
            auto y=frame.y==height-1?0:height-1;
            frame.rows[y]=panel+gold+clip(L" F12 应急  ·  原生界面 "+wide(id)+
                (running?L"   Esc 中断":L"   F6 界面"),columns);
        }
    }
};
