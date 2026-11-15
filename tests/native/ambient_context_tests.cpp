#include "ambient_context_state.h"
#include "ambient_cache.h"
#include <stdio.h>
#include <string.h>

using namespace sgt::native;
typedef AmbientContextSnapshots<16> Snapshots;
struct Inputs {
    int average;
    unsigned char styles[1024],config[16],directions[72];
    Inputs():average(1) {
        memset(styles,1,sizeof(styles));memset(config,2,sizeof(config));
        memset(directions,3,sizeof(directions));
    }
};
static unsigned Synchronize(Snapshots& state,const Inputs& current) {
    return state.Synchronize(current.average,current.styles,current.config,current.directions);
}
static bool Matches(const Snapshots& state,const Inputs& current) {
    return state.Matches(current.average,current.styles,current.config,current.directions);
}
static bool Check(bool okay,int line,const char* expression) {
    if(!okay)printf("  assertion failed at line %d: %s\n",line,expression);
    return okay;
}
#define CHECK(expr) { if(!Check((expr),__LINE__,#expr))return false; }

static gh_ambient::Context Context() {
    gh_ambient::Context context;
    context.known=true;context.map_sha256[0]=1;context.sample_count=162;
    context.material_generation=context.renderer_generation=1;
    context.mxcsr=0x1f80;context.x87control=_MCW_EM;
    return context;
}
static void SeedVerified(gh_ambient::Cache& cache,const gh_ambient::Context& context) {
    gh_ambient::PointBits point={{0x3f800000u,0x40000000u,0x40400000u}};
    gh_ambient::ColorBits color;for(unsigned i=0;i!=18;++i)color.rgb[i]=0x3f000000u;
    cache.SetEnabled(true);cache.SetContext(context);
    cache.Store(point,color,context.mxcsr,true);cache.Store(point,color,context.mxcsr,true);
}

static bool UnknownObservationCannotSeedSnapshots() {
    Snapshots state;Inputs input;
    CHECK(!Matches(state,input));CHECK(!Matches(state,input));
    CHECK(Synchronize(state,input)==15);
    CHECK(Matches(state,input));CHECK(Synchronize(state,input)==0);
    return true;
}

static bool StatusPollingIntermediateRestoreCannotInvalidate() {
    Snapshots state;Inputs kernel;
    CHECK(Synchronize(state,kernel)==15);
    gh_ambient::Context context=Context();gh_ambient::Cache cache;
    SeedVerified(cache,context);CHECK(cache.VerifiedCount()==1);
    Inputs restoring=kernel;restoring.average=0;
    memset(restoring.styles,0,sizeof(restoring.styles));restoring.config[7]^=1;
    restoring.directions[71]^=1;
    for(unsigned i=0;i!=8;++i){
        CHECK(!Matches(state,restoring));
        CHECK(Matches(state,kernel));
    }
    // The next real kernel sees exactly its prior inputs. Observation of the
    // intermediate restore did not advance snapshots or require a generation.
    CHECK(Synchronize(state,kernel)==0);
    CHECK(cache.MatchesContext(context)&&cache.VerifiedCount()==1);
    return true;
}

static bool ActualKernelChangeStillInvalidates() {
    Snapshots state;Inputs kernel;
    Synchronize(state,kernel);
    gh_ambient::Context context=Context();gh_ambient::Cache cache;
    SeedVerified(cache,context);kernel.styles[1023]^=1;
    CHECK(!Matches(state,kernel));CHECK(cache.VerifiedCount()==1);
    const unsigned changed=Synchronize(state,kernel);
    CHECK(changed==Snapshots::kStyles);
    if(changed&Snapshots::kStyles)++context.material_generation;
    cache.SetContext(context);
    CHECK(cache.Size()==0&&cache.VerifiedCount()==0);
    CHECK(Matches(state,kernel)&&Synchronize(state,kernel)==0);
    return true;
}

static bool EveryExactInputRetainsItsInvalidationReason() {
    Snapshots state;Inputs kernel;Synchronize(state,kernel);
    ++kernel.average;CHECK(Synchronize(state,kernel)==Snapshots::kAverage);
    kernel.styles[0]^=1;CHECK(Synchronize(state,kernel)==Snapshots::kStyles);
    kernel.config[15]^=1;CHECK(Synchronize(state,kernel)==Snapshots::kConfig);
    kernel.directions[0]^=1;CHECK(Synchronize(state,kernel)==Snapshots::kDirections);
    CHECK(Synchronize(state,kernel)==0);
    return true;
}

static bool PureCacheContextObservationCannotClearVerifiedEntries() {
    gh_ambient::Context context=Context();gh_ambient::Cache cache;
    SeedVerified(cache,context);
    gh_ambient::Context observed=context;observed.mxcsr^=0x20;
    CHECK(!cache.MatchesContext(observed));CHECK(cache.VerifiedCount()==1);
    observed=context;++observed.material_generation;
    CHECK(!cache.MatchesContext(observed));CHECK(cache.VerifiedCount()==1);
    CHECK(cache.MatchesContext(context));
    return true;
}
static bool StatusFlagsNeverRelaxActualKernelKey() {
    gh_ambient::Context context=Context();gh_ambient::Cache cache;
    SeedVerified(cache,context);
    gh_ambient::Context observed=context;observed.mxcsr|=0x3f;observed.x87status^=0x4522;
    CHECK(cache.MatchesPolicyContext(observed));
    CHECK(!cache.MatchesContext(observed));CHECK(cache.VerifiedCount()==1);
    gh_ambient::PointBits point={{0x3f800000u,0x40000000u,0x40400000u}};
    gh_ambient::ColorBits color;unsigned post=0;
    cache.SetContext(observed); // A real kernel ALWAYS retains its complete FP key.
    CHECK(!cache.TryReuse(point,color,post));CHECK(cache.VerifiedCount()==0);
    SeedVerified(cache,context);observed=context;observed.x87control^=_RC_DOWN;
    CHECK(!cache.MatchesPolicyContext(observed));
    observed=context;observed.mxcsr^=0x2000;CHECK(!cache.MatchesPolicyContext(observed));
    observed=context;++observed.material_generation;CHECK(!cache.MatchesPolicyContext(observed));
    CHECK(cache.MatchesPolicyContext(context));
    return true;
}

int main() {
    struct Test {const char* name;bool(*run)();};
    const Test tests[]={
        {"unknown-observation-does-not-seed",UnknownObservationCannotSeedSnapshots},
        {"transient-status-read-preserves-kernel-snapshot",StatusPollingIntermediateRestoreCannotInvalidate},
        {"real-kernel-input-change-invalidates",ActualKernelChangeStillInvalidates},
        {"every-exact-input-retains-reason",EveryExactInputRetainsItsInvalidationReason},
        {"cache-context-observation-is-pure",PureCacheContextObservationCannotClearVerifiedEntries},
        {"status-flags-never-relax-actual-kernel-key",StatusFlagsNeverRelaxActualKernelKey}
    };
    unsigned failures=0;const unsigned count=sizeof(tests)/sizeof(tests[0]);
    for(unsigned i=0;i!=count;++i){const bool passed=tests[i].run();
        printf("%s %s\n",passed?"PASS":"FAIL",tests[i].name);if(!passed)++failures;}
    printf("RESULT tests=%u failures=%u\n",count,failures);return failures?1:0;
}
