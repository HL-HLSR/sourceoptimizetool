#include "../include/gh_demo_bridge.h"
#include <stdio.h>
#include <string.h>
#include <vector>
#include <string>
#include <assert.h>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <chrono>
static int checks;
#define CHECK(x) if(++checks && !(x)) { printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#x); return 1; }
struct Host {
    SGT_DemoAPI api; void* instance; SGT_DemoSnapshot sample;
    bool main, exists, acknowledge, synchronous; unsigned records, stops, detached;
    std::vector<std::string> commands;
    std::thread::id owner_thread;
    std::mutex detach_mutex;
    std::condition_variable detach_cv;
    bool block_detached, detached_entered, release_detached;
    Host():instance(0),main(true),exists(false),acknowledge(true),synchronous(true),records(0),stops(0),detached(0) {
        block_detached=detached_entered=release_detached=false;owner_thread=std::this_thread::get_id();memset(&api,0,sizeof(api)); memset(&sample,0,sizeof(sample));
        sample.size=sizeof(sample); sample.clock_valid=1; sample.run_time=12.5f; sample.host_tick=1234;
        sample.monotonic_time=10; sample.utc_milliseconds=123456; strcpy_s(sample.map,"d1_trainstation_01");
    }
    static uint32_t SGT_CALL Main(void* p) { Host& h=*(Host*)p;return h.main&&std::this_thread::get_id()==h.owner_thread; }
    static double SGT_CALL Now(void* p) { return ((Host*)p)->sample.monotonic_time; }
    static int32_t SGT_CALL Snapshot(void* p,SGT_DemoSnapshot* s) { Host& h=*(Host*)p; assert(h.main); *s=h.sample; return 0; }
    static int32_t SGT_CALL Exists(void* p,const char*) { return ((Host*)p)->exists?1:0; }
    static int32_t SGT_CALL Dispatch(void* p,uint32_t op,const char*) {
        Host& h=*(Host*)p; assert(h.main); if(!h.synchronous) return SGT_DEMO_UNAVAILABLE;
        if(op==SGT_DEMO_RECORD) { assert(h.api.AllowRecord(h.instance)); ++h.records; h.sample.recording=1; h.api.Notify(h.instance,SGT_DEMO_HUD_RESET,0); }
        else { ++h.stops; h.sample.recording=0; }
        return SGT_DEMO_OK;
    }
    static void SGT_CALL Queue(void* p,const char* s) { Host& h=*(Host*)p; assert(h.main); h.commands.push_back(s); if(h.acknowledge) { std::string chunk(s+6); if(!chunk.empty()&&chunk[chunk.size()-1]=='\n')chunk.resize(chunk.size()-1); h.api.Notify(h.instance,SGT_DEMO_DELIVERED,chunk.c_str()); } }
    static int32_t SGT_CALL Cvar(void*,const char*,char*,uint32_t) { return 0; }
    static void SGT_CALL Random(void*,unsigned char* p,uint32_t n) { for(uint32_t i=0;i<n;++i)p[i]=(unsigned char)i; }
    static void SGT_CALL Detached(void* p) { Host& h=*(Host*)p;
        { std::unique_lock<std::mutex> lock(h.detach_mutex);if(h.block_detached) { h.detached_entered=true;h.detach_cv.notify_all();h.detach_cv.wait(lock,[&h](){return h.release_detached;}); } }
        ++h.detached;h.instance=0;
    }
    SGT_DemoHost Table() { SGT_DemoHost h={};h.size=sizeof(h);h.version=1;h.pointer_bytes=sizeof(void*);h.user=this;h.IsMain=Main;h.Now=Now;h.Snapshot=Snapshot;h.FileExists=Exists;h.Dispatch=Dispatch;h.QueueRecorded=Queue;h.ReadCvar=Cvar;h.RandomBytes=Random;h.Detached=Detached;return h; }
};
static int DetachCallbackLifetime(bool forced_shutdown) {
    Host blocked;blocked.block_detached=true;SGT_DemoHost table=blocked.Table();
    CHECK(SGT_DemoSetProviderReady(1)==0);CHECK(SGT_GetDemoApi(1,sizeof(blocked.api),&blocked.api)==0);CHECK(blocked.api.Attach(&table,&blocked.instance)==0);
    if(forced_shutdown)CHECK(blocked.api.Begin(blocked.instance,"blocked_shutdown")==0);
    void* handle=blocked.instance;int32_t detached_result=SGT_DEMO_UNAVAILABLE;
    std::thread worker([&blocked,&detached_result,handle,forced_shutdown](){detached_result=forced_shutdown?blocked.api.ShutdownHost(handle):blocked.api.Detach(handle);});
    bool entered;
    { std::unique_lock<std::mutex> lock(blocked.detach_mutex);entered=blocked.detach_cv.wait_for(lock,std::chrono::seconds(5),[&blocked](){return blocked.detached_entered;}); }
    // Collect results, then ALWAYS release/join before assertions: the RED
    // regression must fail normally rather than destroy a joinable thread.
    int32_t can_unload=SGT_DemoCanUnload(),shutdown=SGT_DemoShutdownProvider(),enable=SGT_DemoSetProviderReady(1);
    void* overlapping=NULL;int32_t attach=blocked.api.Attach(&table,&overlapping);
    printf("Blocked %s callback: CanUnload=%d ShutdownProvider=%d Enable=%d Attach=%d\n",forced_shutdown?"ShutdownHost":"Detach",can_unload,shutdown,enable,attach);
    { std::lock_guard<std::mutex> lock(blocked.detach_mutex);blocked.release_detached=true;blocked.detach_cv.notify_all(); }
    worker.join();
    if(overlapping)blocked.api.Detach(overlapping); // clean the proven RED path
    CHECK(entered);CHECK(can_unload==SGT_DEMO_BUSY);CHECK(shutdown==SGT_DEMO_BUSY);CHECK(enable==SGT_DEMO_BUSY);CHECK(attach!=SGT_DEMO_OK);
    CHECK(detached_result==(forced_shutdown?SGT_DEMO_PENDING:SGT_DEMO_OK));CHECK(SGT_DemoCanUnload()==0);CHECK(SGT_DemoShutdownProvider()==0);
    return 0;
}
int main() {
    CHECK(sizeof(SGT_DemoEvent)==368); CHECK(sizeof(SGT_DemoSnapshot)==120);
    CHECK(sizeof(SGT_DemoHost)==60); CHECK(sizeof(SGT_DemoAPI)==72);
    Host h; CHECK(SGT_GetDemoApi(2,sizeof(h.api),&h.api)==SGT_DEMO_VERSION);
    CHECK(SGT_GetDemoApi(1,sizeof(h.api)-1,&h.api)==SGT_DEMO_VERSION);
    CHECK(SGT_GetDemoApi(1,sizeof(h.api),&h.api)==0);
    SGT_DemoHost table=h.Table(); CHECK(h.api.Attach(&table,&h.instance)==SGT_DEMO_UNAVAILABLE);
    CHECK(SGT_DemoSetProviderReady(1)==0); CHECK(h.api.Attach(&table,&h.instance)==0);
    void* second=0; CHECK(h.api.Attach(&table,&second)==SGT_DEMO_BUSY);
    CHECK(h.api.Begin(h.instance,"../bad")!=0); CHECK(h.api.Begin(h.instance,"test")==0);
    CHECK(h.api.Detach(h.instance)==SGT_DEMO_BUSY);
    h.sample.in_game=1; h.api.Pump(h.instance,1); CHECK(h.records==1);
    SGT_DemoEvent e={}; CHECK(h.api.ReadEvent(h.instance,&e)==0); CHECK(e.kind==SGT_DEMO_STARTED); CHECK(!strcmp(e.file,"demos/test_seg001.dem")); CHECK(e.run_time==12.5f&&e.host_tick==1234);
    h.api.Pump(h.instance,0); CHECK(!h.commands.empty());
    const unsigned char body[]={1,2,3}; CHECK(h.api.Emit(h.instance,4,body,sizeof(body))==0); h.api.Pump(h.instance,0);
    CHECK(h.commands.size()==2);
    /* Independent Python hashlib/hmac oracle, not generated by GhRd helpers. */
    CHECK(h.commands[0]=="_ghrd AQAAAAAAAQGdAAABAgMEBQYHCAkKCwwNDg8BABVkZW1vcy90ZXN0X3NlZzAwMS5kZW0SZDFfdHJhaW5zdGF0aW9uXzAxAABIQdIEAABA4gEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAArgzd688wmPKZQxLBjVrd5\n");
    CHECK(h.commands[1]=="_ghrd AQEAAAAAAQQDAAECAz_uKwdFfVwkjJrznV9uB6g\n");
    SGT_DemoChain chain={}; CHECK(h.api.Chain(h.instance,&chain)==0&&chain.records==2);
    const unsigned char mac[]={0x3f,0xee,0x2b,0x07,0x45,0x7d,0x5c,0x24,0x8c,0x9a,0xf3,0x9d,0x5f,0x6e,0x07,0xa8}; CHECK(!memcmp(chain.last_mac,mac,16));
    h.sample.demo_tick=17; h.api.Pump(h.instance,0); h.sample.run_time=13.0f; h.sample.host_tick=1250;
    h.api.Notify(h.instance,SGT_DEMO_LEVEL_SHUTDOWN,0); CHECK(h.stops==1);
    CHECK(h.api.ReadEvent(h.instance,&e)==0); CHECK(e.kind==SGT_DEMO_CLOSED&&e.demo_ticks==17&&e.host_tick==1250);
    h.sample.run_time=14; h.api.Pump(h.instance,1); CHECK(h.records==2);
    CHECK(h.api.ReadEvent(h.instance,&e)==0); CHECK(!strcmp(e.file,"demos/test_seg002.dem"));
    h.main=false; CHECK(h.api.Emit(h.instance,8,body,sizeof(body))==0); CHECK(h.api.End(h.instance,0)==SGT_DEMO_PENDING); CHECK(h.stops==1);
    h.main=true; h.api.Pump(h.instance,0); CHECK(h.stops==2);
    CHECK(h.api.End(h.instance,0)==0); CHECK(SGT_DemoShutdownProvider()==SGT_DEMO_BUSY);
    CHECK(h.api.ReadEvent(h.instance,&e)==0); CHECK(e.kind==SGT_DEMO_CLOSED);
    void* stale=h.instance;h.api.ReportFinished(h.instance); CHECK(SGT_DemoShutdownProvider()==0); CHECK(h.detached==1&&h.instance==0);
    CHECK(SGT_DemoShutdownProvider()==0);
    // Missing immediate dispatcher is an explicit failed demo, never a queued
    // stop/start; the caller retains its independent .run recording.
    Host failed;failed.sample.in_game=1;failed.synchronous=false;table=failed.Table();
    CHECK(SGT_DemoSetProviderReady(1)==0);CHECK(SGT_GetDemoApi(1,sizeof(failed.api),&failed.api)==0);CHECK(failed.api.Attach(&table,&failed.instance)==0);
    CHECK(failed.instance!=stale);CHECK(failed.api.Begin(stale,"stale")==SGT_DEMO_UNAVAILABLE);CHECK(failed.api.Detach(stale)==SGT_DEMO_ARGUMENT);
    CHECK(failed.api.Begin(failed.instance,"failed")==0);SGT_DemoStatus status={};status.size=sizeof(status);CHECK(failed.api.Status(failed.instance,&status)==0&&!status.active&&status.report_pending&&!status.file_open);
    CHECK(failed.records==0&&failed.stops==0);CHECK(failed.api.ReadEvent(failed.instance,&e)==0&&e.kind==SGT_DEMO_ERROR);
    CHECK(failed.api.End(failed.instance,1)==0);failed.api.ReportFinished(failed.instance);CHECK(SGT_DemoShutdownProvider()==0);
    Host collision;collision.sample.in_game=1;collision.exists=true;table=collision.Table();
    CHECK(SGT_DemoSetProviderReady(1)==0);CHECK(SGT_GetDemoApi(1,sizeof(collision.api),&collision.api)==0);CHECK(collision.api.Attach(&table,&collision.instance)==0);
    CHECK(collision.api.Begin(collision.instance,"collision")==0);CHECK(collision.records==0);CHECK(collision.api.ReadEvent(collision.instance,&e)==0&&strstr(e.detail,"already exists"));
    collision.api.End(collision.instance,1);collision.api.ReportFinished(collision.instance);CHECK(SGT_DemoShutdownProvider()==0);
    Host interrupted;interrupted.sample.in_game=1;interrupted.acknowledge=false;table=interrupted.Table();
    CHECK(SGT_DemoSetProviderReady(1)==0);CHECK(SGT_GetDemoApi(1,sizeof(interrupted.api),&interrupted.api)==0);CHECK(interrupted.api.Attach(&table,&interrupted.instance)==0);
    CHECK(interrupted.api.Begin(interrupted.instance,"interrupted")==0);interrupted.api.Pump(interrupted.instance,0);CHECK(interrupted.commands.size()==1);
    std::vector<unsigned char> large(700,0x5a);CHECK(interrupted.api.Emit(interrupted.instance,5,&large[0],(uint32_t)large.size())==0);interrupted.api.Pump(interrupted.instance,0);CHECK(interrupted.commands.size()==4);
    interrupted.api.Notify(interrupted.instance,SGT_DEMO_LEVEL_SHUTDOWN,0);interrupted.api.Pump(interrupted.instance,1);interrupted.api.Pump(interrupted.instance,0);
    CHECK(interrupted.records==2&&interrupted.commands.size()==9);for(size_t i=0;i<4;++i)CHECK(interrupted.commands[i]==interrupted.commands[i+4]);
    CHECK(SGT_DemoSetProviderReady(0)==SGT_DEMO_BUSY);CHECK(interrupted.api.Begin(interrupted.instance,"must_not_restart")==SGT_DEMO_UNAVAILABLE);
    CHECK(interrupted.api.ShutdownHost(interrupted.instance)==SGT_DEMO_PENDING);CHECK(interrupted.detached==1&&interrupted.instance==0);CHECK(SGT_DemoShutdownProvider()==0);
    Host threaded;threaded.sample.in_game=1;table=threaded.Table();
    CHECK(SGT_DemoSetProviderReady(1)==0);CHECK(SGT_GetDemoApi(1,sizeof(threaded.api),&threaded.api)==0);CHECK(threaded.api.Attach(&table,&threaded.instance)==0);CHECK(threaded.api.Begin(threaded.instance,"threaded")==0);
    unsigned emitted=0;std::thread worker([&threaded,&emitted](){const unsigned char b[]={7};for(unsigned i=0;i<100;++i)if(threaded.api.Emit(threaded.instance,7,b,1)==0)++emitted;});
    for(unsigned i=0;i<100;++i)threaded.api.Pump(threaded.instance,0);worker.join();for(unsigned i=0;i<20;++i)threaded.api.Pump(threaded.instance,0);
    CHECK(emitted==100);CHECK(threaded.api.Chain(threaded.instance,&chain)==0&&chain.records==101);CHECK(threaded.api.End(threaded.instance,0)==0);threaded.api.ReportFinished(threaded.instance);CHECK(SGT_DemoShutdownProvider()==0);
    CHECK(DetachCallbackLifetime(false)==0);CHECK(DetachCallbackLifetime(true)==0);
    printf("demo contract: %d checks passed\n",checks); return 0;
}
