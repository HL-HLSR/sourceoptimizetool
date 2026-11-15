#include <stdio.h>
#include <limits.h>
#ifdef SGT_CLOCK_BASELINE
// The shipped native clock used before this fix: return its paused client
// counter unchanged. The RED build proves the regression catches compression.
namespace sgt { namespace demo_clock {
class Projection {
public:
    void Arm() {} void Disarm() {}
    int Read(int native_tick,int,int) { return native_tick; }
    bool Failed() const { return false; }
};
}}
#else
#include "../src/demo/recording_clock_policy.h"
#endif

static int checks, failures;
#define CHECK(x) { ++checks; if(!(x)) { ++failures; printf("FAIL line %d: %s\n",__LINE__,#x); } }

int main() {
    // Removing the projection must fail this real defect: every input was
    // recorded, but console-only client pause collapsed 45.52s into 7.35s.
    sgt::demo_clock::Projection clock;
    clock.Arm(); CHECK(clock.Read(0,10000,500)==0);
    CHECK(clock.Read(735,14552,500)==4552);
    CHECK(!clock.Failed());

    // Real setpause freezes simulation, not the .run or owned demo chronology.
    // Native replay must retain that stationary time and its recorded timer.
    clock.Arm(); CHECK(clock.Read(0,20000,700)==0);
    CHECK(clock.Read(200,20200,700)==200);
    CHECK(clock.Read(200,20300,700)==300);
    CHECK(clock.Read(201,20301,700)==301);
    // Console+unpause can extrapolate client ticks then rewind them once the
    // next server packet arrives. Every file frame still advances by host time.
    clock.Arm(); CHECK(clock.Read(0,1000,700)==0);
    CHECK(clock.Read(300,1300,700)==300);
    CHECK(clock.Read(5,1350,700)==350);
    CHECK(clock.Read(-50,1351,700)==351); // rewind can precede the client epoch

    // New native files can start at the same saved client tick. They must
    // explicitly reset both anchors and never inherit the preceding segment.
    clock.Arm(); CHECK(clock.Read(0,900,500)==0);
    CHECK(clock.Read(10,910,500)==10);
    clock.Arm(); CHECK(clock.Read(0,300,500)==0);
    CHECK(clock.Read(0,310,500)==10);

    // Signon/negative input cannot establish a fake epoch.
    clock.Arm(); CHECK(clock.Read(-1,300,500)==-1);
    CHECK(clock.Read(0,-1,500)==0);
    CHECK(clock.Read(0,900,-1)==0);
    CHECK(clock.Read(0,1000,500)==0);
    CHECK(clock.Read(1,1005,500)==5);

    // Tick rollback, an unannounced native epoch, or integer overflow fail
    // closed and stay failed until a new owned segment explicitly arms them.
    CHECK(clock.Read(2,999,500)==2); CHECK(clock.Failed());
    CHECK(clock.Read(3,1006,500)==3);
    clock.Arm(); CHECK(clock.Read(0,1000,500)==0);
    CHECK(clock.Read(1,1001,501)==1); CHECK(clock.Failed());
    clock.Arm(); CHECK(clock.Read(INT_MAX-3,1000,500)==INT_MAX-3);
    CHECK(clock.Read(2,1005,500)==2); CHECK(clock.Failed());
    clock.Arm(); CHECK(clock.Read(0,1000,500)==0);
    CHECK(clock.Read(1,-1,500)==1); CHECK(clock.Failed());

#ifndef SGT_CLOCK_BASELINE
    // The real failure from a player's run (215 of 501 segments): the engine
    // moved its recording start one more time, one host tick after the anchor,
    // while its own clock still read 0. Same file, not a new epoch. Nothing was
    // stamped past the anchor, so the anchor moves and the result is what the
    // engine alone would stamp.
    clock.Arm(); CHECK(clock.Read(0,505365,6389)==0);
    CHECK(clock.Read(0,505366,6390)==0); CHECK(!clock.Failed());
    CHECK(clock.Read(0,505366,6390)==0); CHECK(!clock.Failed());
    CHECK(clock.Read(1,505367,6390)==1);
    CHECK(clock.Read(40,505406,6390)==40); CHECK(!clock.Failed());
    // The console rewind the clock exists for still cannot go backward after it.
    CHECK(clock.Read(5,505407,6390)==41); CHECK(!clock.Failed());

    // Several start changes while native stays at the anchor value, also more
    // than one tick at a time and within one host tick: each one moves the anchor.
    clock.Arm(); CHECK(clock.Read(0,1000,500)==0);
    CHECK(clock.Read(0,1001,501)==0);
    CHECK(clock.Read(0,1002,502)==0);
    CHECK(clock.Read(0,1002,503)==0);
    CHECK(clock.Read(0,1005,506)==0); CHECK(!clock.Failed());
    CHECK(clock.Read(1,1006,506)==1);
    CHECK(clock.Read(2,1007,506)==2); CHECK(!clock.Failed());

    // Stamps past the anchor, then a start change: the host anchor stays, the
    // projection continues and no stamp goes backward. Native 0 is not returned.
    clock.Arm(); CHECK(clock.Read(0,2000,700)==0);
    CHECK(clock.Read(10,2010,700)==10);
    CHECK(clock.Read(0,2011,711)==11); CHECK(!clock.Failed());
    CHECK(clock.Read(0,2011,712)==11); CHECK(!clock.Failed()); // same host tick
    CHECK(clock.Read(0,2012,713)==12); CHECK(!clock.Failed());
    CHECK(clock.Read(1,2013,713)==13);
    CHECK(clock.Read(1,2013,713)==13); CHECK(!clock.Failed());

    // The same, stamped past the anchor by one tick only with native still 0
    // (a console pause: the host runs, the client counter does not).
    clock.Arm(); CHECK(clock.Read(0,3000,800)==0);
    CHECK(clock.Read(0,3001,800)==1);
    CHECK(clock.Read(0,3002,801)==2); CHECK(!clock.Failed());
    CHECK(clock.Read(1,3003,801)==3); CHECK(!clock.Failed());

    // A start change with native different from the anchor value still fails:
    // right after the anchor, with stamps past it, after a moved anchor, and
    // with a native value below it.
    clock.Arm(); CHECK(clock.Read(0,4000,900)==0);
    CHECK(clock.Read(1,4001,901)==1); CHECK(clock.Failed());
    CHECK(clock.Read(0,4002,901)==0); CHECK(clock.Failed()); // stays failed
    clock.Arm(); CHECK(clock.Read(0,4000,900)==0);
    CHECK(clock.Read(5,4005,900)==5);
    CHECK(clock.Read(3,4006,901)==3); CHECK(clock.Failed());
    clock.Arm(); CHECK(clock.Read(0,4000,900)==0);
    CHECK(clock.Read(0,4001,901)==0); CHECK(!clock.Failed());
    CHECK(clock.Read(1,4002,902)==1); CHECK(clock.Failed());
    clock.Arm(); CHECK(clock.Read(0,4000,900)==0);
    CHECK(clock.Read(-1,4001,901)==-1); CHECK(clock.Failed());
    // "Native equals the anchor" means the anchor's value, not literally zero.
    clock.Arm(); CHECK(clock.Read(7,4000,900)==7);
    CHECK(clock.Read(7,4001,901)==7); CHECK(!clock.Failed());
    CHECK(clock.Read(8,4002,901)==8); CHECK(!clock.Failed());
    CHECK(clock.Read(0,4003,902)==0); CHECK(clock.Failed());

    // A host tick going backward still fails, with or without a start change,
    // before and after a moved anchor. A start change does not excuse it.
    clock.Arm(); CHECK(clock.Read(0,5000,100)==0);
    CHECK(clock.Read(0,4999,101)==0); CHECK(clock.Failed());
    clock.Arm(); CHECK(clock.Read(0,5000,100)==0);
    CHECK(clock.Read(0,5001,101)==0); CHECK(!clock.Failed());
    CHECK(clock.Read(0,5000,102)==0); CHECK(clock.Failed());
    clock.Arm(); CHECK(clock.Read(0,5000,100)==0);
    CHECK(clock.Read(0,5001,101)==0); CHECK(!clock.Failed());
    CHECK(clock.Read(0,5000,101)==0); CHECK(clock.Failed());
    clock.Arm(); CHECK(clock.Read(0,5000,100)==0);
    CHECK(clock.Read(9,5009,100)==9);
    CHECK(clock.Read(0,5008,101)==0); CHECK(clock.Failed());

    // Negative input with a start change still fails, and overflow still fails
    // after a moved anchor and through a start change past the anchor.
    clock.Arm(); CHECK(clock.Read(0,6000,100)==0);
    CHECK(clock.Read(0,-1,101)==0); CHECK(clock.Failed());
    clock.Arm(); CHECK(clock.Read(0,6000,100)==0);
    CHECK(clock.Read(0,6001,-1)==0); CHECK(clock.Failed());
    clock.Arm(); CHECK(clock.Read(INT_MAX-3,6000,100)==INT_MAX-3);
    CHECK(clock.Read(INT_MAX-3,6001,101)==INT_MAX-3); CHECK(!clock.Failed());
    CHECK(clock.Read(2,6005,101)==2); CHECK(clock.Failed());
    clock.Arm(); CHECK(clock.Read(INT_MAX-3,6000,100)==INT_MAX-3);
    CHECK(clock.Read(0,6002,100)==INT_MAX-1); CHECK(!clock.Failed());
    CHECK(clock.Read(INT_MAX-3,6005,101)==INT_MAX-3); CHECK(clock.Failed());

    // A new Arm starts a fresh epoch from any of these states: anchors, the
    // start tick and the failure are all new, even with lower numbers.
    clock.Arm(); CHECK(clock.Read(0,7000,100)==0);
    CHECK(clock.Read(0,7001,101)==0);
    CHECK(clock.Read(50,7051,101)==50);
    clock.Arm(); CHECK(!clock.Ready());
    CHECK(clock.Read(0,300,40)==0); CHECK(clock.Ready());
    CHECK(clock.Read(10,310,40)==10); CHECK(!clock.Failed());
    CHECK(clock.Read(20,320,41)==20); CHECK(clock.Failed());
    clock.Arm(); CHECK(!clock.Failed());
    CHECK(clock.Read(0,100,30)==0);
    CHECK(clock.Read(0,101,31)==0); CHECK(!clock.Failed());
    CHECK(clock.Read(1,102,31)==1); CHECK(!clock.Failed());

    // A disarmed clock ignores everything: no anchor, no failure.
    clock.Disarm(); CHECK(clock.Read(0,50,1)==0);
    CHECK(clock.Read(3,10,2)==3); CHECK(!clock.Failed());
#endif

    clock.Disarm(); CHECK(clock.Read(7,80000,700)==7);
    printf("demo recording clock: %d checks, %d failures\n",checks,failures);
    return failures?1:0;
}
