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

    clock.Disarm(); CHECK(clock.Read(7,80000,700)==7);
    printf("demo recording clock: %d checks, %d failures\n",checks,failures);
    return failures?1:0;
}
