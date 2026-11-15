#include "../../include/gh_demo_bridge.h"
#include "gh_demo_rd.h"
#include <stdio.h>
#include <string>
#include <vector>
#include <string.h>
static int checks;
#define CHECK(x) { ++checks; if(!(x)) { printf("FAIL line %d: %s\n",__LINE__,#x); return 1; } }
struct Host {
    SGT_DemoAPI api;SGT_DemoSnapshot s;void* instance;
    bool main,ack,collision,synchronous;unsigned records,stops;
    std::vector<std::string> names,commands,probes;
    Host():instance(0),main(true),ack(true),collision(false),synchronous(true),records(0),stops(0) {
        memset(&api,0,sizeof(api));memset(&s,0,sizeof(s));s.size=sizeof(s);s.in_game=s.clock_valid=1;s.monotonic_time=10;s.run_time=12.5f;s.host_tick=1234;strcpy_s(s.map,"test_map");
    }
    static uint32_t SGT_CALL Main(void* p){return ((Host*)p)->main;}
    static double SGT_CALL Now(void* p){return ((Host*)p)->s.monotonic_time;}
    static int32_t SGT_CALL Snapshot(void* p,SGT_DemoSnapshot* s){*s=((Host*)p)->s;return 0;}
    static int32_t SGT_CALL Exists(void* p,const char* name){Host& h=*(Host*)p;h.probes.push_back(name);return h.collision?1:0;}
    static int32_t SGT_CALL Dispatch(void* p,uint32_t op,const char* name){Host& h=*(Host*)p;if(!h.synchronous)return SGT_DEMO_UNAVAILABLE;
        if(op==SGT_DEMO_RECORD){++h.records;h.names.push_back(name);h.s.recording=1;h.api.Notify(h.instance,SGT_DEMO_HUD_RESET,0);}else{++h.stops;h.s.recording=0;}return 0;}
    static void SGT_CALL Queue(void* p,const char* command){Host& h=*(Host*)p;h.commands.push_back(command);if(h.ack){std::string text(command+6);text.resize(text.size()-1);h.api.Notify(h.instance,SGT_DEMO_DELIVERED,text.c_str());}}
    static int32_t SGT_CALL Cvar(void*,const char*,char*,uint32_t){return 0;}
    static void SGT_CALL Random(void*,unsigned char* p,uint32_t n){for(uint32_t i=0;i<n;++i)p[i]=(unsigned char)i;}
    static void SGT_CALL Detached(void* p){((Host*)p)->instance=0;}
    bool Attach(){SGT_DemoHost h={};h.size=sizeof(h);h.version=1;h.pointer_bytes=sizeof(void*);h.user=this;h.IsMain=Main;h.Now=Now;h.Snapshot=Snapshot;h.FileExists=Exists;h.Dispatch=Dispatch;h.QueueRecorded=Queue;h.ReadCvar=Cvar;h.RandomBytes=Random;h.Detached=Detached;return SGT_GetDemoApi(1,sizeof(api),&api)==0&&api.Attach(&h,&instance)==0;}
};
int main(){
    CHECK(SGT_DemoSetProviderReady(1)==0);
    Host custom;CHECK(custom.Attach());
    CHECK((custom.api.capabilities&SGT_DEMO_CAP_SESSION_FOLDER)!=0);
    const char* invalid[]={"demos/../x","demos/con","demos/myrun01","demos/a/b","demos/a;quit","demos/a b","demos/"};
    for(unsigned i=0;i<sizeof(invalid)/sizeof(invalid[0]);++i)CHECK(custom.api.Begin(custom.instance,invalid[i])==SGT_DEMO_ARGUMENT);
    CHECK(custom.records==0);
    CHECK(custom.api.Begin(custom.instance,"demos/prolert")==0);
    CHECK(custom.names.back()=="demos/prolert/segment001");
    CHECK(custom.api.Begin(custom.instance,"demos/changed")==SGT_DEMO_BUSY);
    custom.api.Notify(custom.instance,SGT_DEMO_LEVEL_SHUTDOWN,0);custom.api.Pump(custom.instance,1);
    CHECK(custom.names.back()=="demos/prolert/segment002");
    custom.api.End(custom.instance,1);custom.api.ReportFinished(custom.instance);CHECK(custom.api.Detach(custom.instance)==0);
    Host h;CHECK(h.Attach());
    CHECK(h.api.Begin(h.instance,"2026-10-28_17-42-09-123")==0);CHECK(h.records==1);
    CHECK(h.names[0]=="demos/2026-10-28_17-42-09-123/segment001");
    SGT_DemoEvent e={};CHECK(h.api.ReadEvent(h.instance,&e)==0&&e.kind==SGT_DEMO_STARTED);
    CHECK(!strcmp(e.file,"demos/2026-10-28_17-42-09-123/segment001.dem"));
    h.api.Pump(h.instance,0);CHECK(!h.commands.empty());
    unsigned char decoded[GhRd::MAX_COMMAND];std::string text=h.commands[0].substr(6);text.resize(text.size()-1);
    size_t bytes=GhCrypto::Base64UrlDecode(text.c_str(),decoded,sizeof(decoded));GhRd::Chunk chunk={};CHECK(bytes&&GhRd::ParseChunk(decoded,bytes,&chunk));
    CHECK(chunk.part==0&&chunk.parts==1);CHECK(chunk.length>23);
    // SEGMENT_BEGIN: record type/length prefix, then run_id16, segment:u16, file:str8.
    CHECK(chunk.data[0]==GhRd::SEGMENT_BEGIN);CHECK(chunk.data[21]==(unsigned char)strlen(e.file));CHECK(!memcmp(chunk.data+22,e.file,strlen(e.file)));
    h.s.demo_tick=25;h.api.Pump(h.instance,0);h.s.run_time=14;h.api.Notify(h.instance,SGT_DEMO_LEVEL_SHUTDOWN,0);
    CHECK(h.api.ReadEvent(h.instance,&e)==0&&e.kind==SGT_DEMO_CLOSED&&e.demo_ticks==25);CHECK(!strcmp(e.file,"demos/2026-10-28_17-42-09-123/segment001.dem"));
    h.api.Pump(h.instance,1);CHECK(h.records==2);CHECK(h.names[1]=="demos/2026-10-28_17-42-09-123/segment002");
    h.api.Pump(h.instance,0);h.main=false;CHECK(h.api.End(h.instance,0)==SGT_DEMO_PENDING);CHECK(h.api.Begin(h.instance,"legacy")==SGT_DEMO_BUSY);h.main=true;h.api.Pump(h.instance,0);CHECK(h.api.End(h.instance,0)==0);
    CHECK(h.api.Begin(h.instance,"legacy")==SGT_DEMO_BUSY);h.api.ReportFinished(h.instance);CHECK(h.api.Begin(h.instance,"legacy")==0);CHECK(h.names.back()=="demos/legacy_seg001");
    h.api.End(h.instance,1);h.api.ReportFinished(h.instance);CHECK(h.api.Detach(h.instance)==0);
    Host c;CHECK(c.Attach());c.collision=true;CHECK(c.api.Begin(c.instance,"2026-10-28_17-42-09-123-2")==0);CHECK(c.records==0);CHECK(c.api.ReadEvent(c.instance,&e)==0&&e.kind==SGT_DEMO_ERROR);CHECK(c.probes[0]=="demos/2026-10-28_17-42-09-123-2/segment001.dem");c.api.End(c.instance,1);c.api.ReportFinished(c.instance);CHECK(c.api.Detach(c.instance)==0);
    // A second native HUD reset while our file is open is an engine split.
    // Preserve the explicit error and close that ambiguous successor; resume
    // only by a fresh owned record operation with a new clock epoch.
    Host split;CHECK(split.Attach());CHECK(split.api.Begin(split.instance,"split")==0);CHECK(split.records==1);
    split.api.Notify(split.instance,SGT_DEMO_HUD_RESET,0);split.api.Pump(split.instance,0);
    CHECK(split.stops==1);CHECK(split.records==2);CHECK(split.names.back()=="demos/split_seg003");
    bool split_error=false;while(split.api.ReadEvent(split.instance,&e)==0)if(e.kind==SGT_DEMO_ERROR)split_error=true;CHECK(split_error);
    split.api.End(split.instance,1);split.api.ReportFinished(split.instance);CHECK(split.api.Detach(split.instance)==0);
    CHECK(SGT_DemoShutdownProvider()==0);printf("demo layout provider: %d checks passed\n",checks);return 0;
}
