#include "gh_demo_hud_clock.h"
#include <stdio.h>
#include <string.h>
static int checks;
#define CHECK(x) { ++checks; if(!(x)) { printf("FAIL line %d: %s\n",__LINE__,#x); return 1; } }
static size_t Seal(GhRd::Sealer& sealer,unsigned type,const GhRd::Writer& body,unsigned char* out,unsigned& seq,unsigned char* previous) {
    memcpy(previous,sealer.LastMac(),16);return sealer.Seal(type,body.Data(),body.Size(),out,GhRd::MAX_RECORD,&seq);
}
static void Heartbeat(GhRd::Writer& b,float time) { b.F32(100);b.F32(time);b.U32(234);b.F64(123);b.U64(10000);b.U8(GhRd::HB_RUNNING); }
int main(){
    GhDemoHud::Clock clock;float seconds=-1;CHECK(!clock.Get(seconds));
    GhRd::Sealer sealer;unsigned char record[GhRd::MAX_RECORD],prev[16];unsigned seq=0;
    GhRd::Writer heartbeat;Heartbeat(heartbeat,3.24f);size_t length=Seal(sealer,GhRd::HEARTBEAT,heartbeat,record,seq,prev);
    CHECK(clock.Observe(seq,record,length,prev));CHECK(clock.Get(seconds)&&seconds==3.24f);
    clock.PlaybackTick(100);clock.PlaybackTick(101);CHECK(clock.Get(seconds)&&seconds==3.24f);
    clock.PlaybackTick(10);CHECK(!clock.Get(seconds));
    CHECK(clock.Observe(seq,record,length,prev));
    CHECK(clock.Get(seconds)&&seconds==3.24f); // held; no wall/native-time extrapolation
    CHECK(GhDemoHud::NeedsFallback(true,false,7));CHECK(GhDemoHud::NeedsFallback(true,true,0));
    CHECK(!GhDemoHud::NeedsFallback(true,true,7));CHECK(!GhDemoHud::NeedsFallback(false,false,0));
    CHECK(GhDemoHud::MessageStaleAfterSeek(true,100,20,95));
    CHECK(!GhDemoHud::MessageStaleAfterSeek(true,100,20,20));
    CHECK(!GhDemoHud::MessageStaleAfterSeek(true,100,101,95));
    CHECK(!GhDemoHud::MessageStaleAfterSeek(true,100,100,95));
    CHECK(!GhDemoHud::MessageStaleAfterSeek(false,100,20,95));
    record[length-1]^=1;CHECK(!clock.Observe(seq,record,length,prev));CHECK(!clock.Get(seconds));record[length-1]^=1;
    CHECK(clock.Observe(seq,record,length,prev));CHECK(clock.Get(seconds)&&seconds==3.24f);
    CHECK(!clock.Observe(seq,record,length-1,prev));CHECK(!clock.Get(seconds));
    CHECK(clock.Observe(seq,record,length,prev));record[1]++;CHECK(!clock.Observe(seq,record,length,prev));CHECK(!clock.Get(seconds));record[1]--;
    for(size_t truncated=0;truncated<length;++truncated) { CHECK(!clock.Observe(seq,record,truncated,prev));CHECK(!clock.Get(seconds)); }
    unsigned bits=0x7fc00000;float nan;memcpy(&nan,&bits,4);GhRd::Writer bad;Heartbeat(bad,nan);length=Seal(sealer,GhRd::HEARTBEAT,bad,record,seq,prev);
    CHECK(!clock.Observe(seq,record,length,prev));CHECK(!clock.Get(seconds));
    GhRd::Writer shortBody;shortBody.F32(1);shortBody.F32(8);length=Seal(sealer,GhRd::HEARTBEAT,shortBody,record,seq,prev);
    CHECK(!clock.Observe(seq,record,length,prev));CHECK(!clock.Get(seconds));
    GhRd::Writer begin;begin.F32(123);length=Seal(sealer,GhRd::SEGMENT_BEGIN,begin,record,seq,prev);CHECK(clock.Observe(seq,record,length,prev));CHECK(!clock.Get(seconds));
    GhRd::Writer hb2;Heartbeat(hb2,10);length=Seal(sealer,GhRd::HEARTBEAT,hb2,record,seq,prev);CHECK(clock.Observe(seq,record,length,prev));
    GhRd::Writer paused;paused.F32(101);paused.F32(11);paused.U32(235);paused.F64(124);paused.U64(10001);paused.U8(GhRd::HB_RUNNING|GhRd::HB_PAUSED);length=Seal(sealer,GhRd::HEARTBEAT,paused,record,seq,prev);CHECK(clock.Observe(seq,record,length,prev));CHECK(clock.Get(seconds)&&seconds==11);
    GhRd::Writer finish;finish.F32(100);finish.U8(GhRd::TIMER_FINISH);finish.F32(0);finish.Str8("d1_canals_01");length=Seal(sealer,GhRd::TIMER,finish,record,seq,prev);CHECK(clock.Observe(seq,record,length,prev));CHECK(clock.Get(seconds)&&seconds==11);
    GhRd::Writer end;end.F32(100);end.F32(10.42f);end.U16(1);length=Seal(sealer,GhRd::RUN_END,end,record,seq,prev);CHECK(clock.Observe(seq,record,length,prev));CHECK(clock.Get(seconds)&&seconds==10.42f);
    length=Seal(sealer,GhRd::HEARTBEAT,hb2,record,seq,prev);CHECK(clock.Observe(seq,record,length,prev));CHECK(clock.Get(seconds)&&seconds==10.42f);
    clock.Invalidate();CHECK(!clock.Get(seconds));
    GhRd::Writer start;start.F32(0);start.U8(GhRd::TIMER_START);start.F32(0);start.Str8("d1_canals_01");length=Seal(sealer,GhRd::TIMER,start,record,seq,prev);CHECK(clock.Observe(seq,record,length,prev));CHECK(clock.Get(seconds)&&seconds==0);
    GhRd::Writer map;map.F32(103);map.U8(GhRd::TIMER_MAP);map.F32(13.24f);map.Str8("d1_canals_01");length=Seal(sealer,GhRd::TIMER,map,record,seq,prev);CHECK(clock.Observe(seq,record,length,prev));CHECK(clock.Get(seconds)&&seconds==13.24f); // timer != recording origin
    GhRd::Writer invalidMap;invalidMap.F32(103);invalidMap.U8(GhRd::TIMER_MAP);invalidMap.F32(13.24f);invalidMap.U8(3);const char nulMap[3]={'a',0,'b'};invalidMap.Bytes(nulMap,3);length=Seal(sealer,GhRd::TIMER,invalidMap,record,seq,prev);CHECK(!clock.Observe(seq,record,length,prev));CHECK(!clock.Get(seconds));
    clock.Reset();CHECK(!clock.Get(seconds));
    printf("recorded HUD clock: %d checks passed\n",checks);return 0;
}
