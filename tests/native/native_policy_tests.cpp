#include "draw_policy.h"
#include "ambient_cache.h"
#include <float.h>
#include <xmmintrin.h>
#include <stdio.h>
static int failures=0;
static void Check(bool b,const char*n){printf("%s %s\n",b?"PASS":"FAIL",n);if(!b)++failures;}
static gh_ambient::Context Context(){gh_ambient::Context c;c.known=true;c.map_sha256[0]=1;c.sample_count=162;c.mxcsr=0x1f80;c.x87control=_MCW_EM;return c;}
int main(){
    int out=0;const uint32_t hz100=0x3c23d70a;
    Check(sgt::native::DrawDeadlineCandidate(125,100,hz100,true,true,false,true,out)&&out==101,"100Hz restore reduces 25 settling ticks to one");
    Check(!sgt::native::DrawDeadlineCandidate(125,100,hz100,false,true,false,true,out),"new game never changes draw deadline");
    Check(!sgt::native::DrawDeadlineCandidate(125,100,hz100,true,false,false,true,out),"multiplayer never changes draw deadline");
    Check(!sgt::native::DrawDeadlineCandidate(125,100,hz100,true,true,true,true,out),"demo never changes draw deadline");
    Check(!sgt::native::DrawDeadlineCandidate(125,100,hz100,true,true,false,false,out),"unsupported map never changes draw deadline");
    Check(!sgt::native::DrawDeadlineCandidate(127,100,hz100,true,true,false,true,out),"unexpected deadline duration refused");
    Check(!sgt::native::DrawDeadlineCandidate(101,100,hz100,true,true,false,true,out),"one tick already settled remains unchanged");
    Check(!sgt::native::DrawDeadlineCandidate(100,125,hz100,true,true,false,true,out),"expired draw deadline remains unchanged");
    Check(!sgt::native::DrawDeadlineCandidate(0x7fffffff,0x7ffffffe,hz100,true,true,false,true,out),"host tick overflow refused");
    Check(!sgt::native::DrawDeadlineCandidate(0,(-2147483647-1),hz100,true,true,false,true,out),"negative tick/overflow range refused");
    Check(!sgt::native::DrawDeadlineCandidate(125,100,0x7f800000,true,true,false,true,out)&&
          !sgt::native::DrawDeadlineCandidate(125,100,0x7fc00001,true,true,false,true,out)&&
          !sgt::native::DrawDeadlineCandidate(125,100,0xbc23d70a,true,true,false,true,out),"nonfinite and negative tick interval refused");
    Check(sgt::native::DrawDeadlineCandidate(150,100,0x3ba3d70a,true,true,false,true,out)&&
          sgt::native::DrawDeadlineCandidate(113,100,0x3ca3d70a,true,true,false,true,out),"inclusive 50 to 200Hz measured interval boundaries");
    const uint32_t saved=_mm_getcsr();_mm_setcsr(0x1f80);sgt::native::DrawDeadlineCandidate(125,100,hz100,true,true,false,true,out);
    const uint32_t after=_mm_getcsr();_mm_setcsr(saved);Check(after==0x1f80,"deadline guard preserves SSE exception flags");
    gh_ambient::Cache c;gh_ambient::Context ctx=Context();c.SetEnabled(true);c.SetContext(ctx);
    gh_ambient::PointBits point={{0,0,0}};gh_ambient::ColorBits color={{0}},copy={{1}};uint32_t post=0;
    Check(c.Store(point,color,0x1fa0,true)&&!c.TryReuse(point,copy,post),"one ambient original cannot bypass next original");
    Check(c.Store(point,color,0x1fa0,true)&&c.TryReuse(point,copy,post)&&post==0x1fa0&&!memcmp(&copy,&color,sizeof(color)),"two originals admit exact ambient bits and post-FP replay");
    ctx.mxcsr^=0x20;c.SetContext(ctx);Check(!c.TryReuse(point,copy,post),"ambient pre-SSE status invalidates entries");
    c.Store(point,color,0x1fa0,true);c.Store(point,color,0x1fa0,true);ctx.x87status^=1;c.SetContext(ctx);Check(!c.TryReuse(point,copy,post),"ambient x87 status invalidates entries");
    c.Store(point,color,0x1fa0,true);c.Store(point,color,0x1fa0,true);ctx.x87control^=0x100;c.SetContext(ctx);Check(!c.TryReuse(point,copy,post),"ambient x87 control invalidates entries");
    c.Store(point,color,0x1fa0,true);Check(!c.Store(point,color,0x1f80,true)&&c.Blocked(),"identical ambient output with different post-FP latches conflict");
    gh_ambient::Cache unsafe;ctx=Context();unsafe.SetEnabled(true);unsafe.SetContext(ctx);
    unsafe.Store(point,color,0x3f80,true);unsafe.Store(point,color,0x3f80,true);
    Check(!unsafe.TryReuse(point,copy,post),"ambient caller cannot permit replay of changed FP control bits");
    ctx.mxcsr^=0x100;unsafe.SetContext(ctx);unsafe.Store(point,color,ctx.mxcsr,true);unsafe.Store(point,color,ctx.mxcsr,true);
    Check(!unsafe.TryReuse(point,copy,post),"ambient cache itself rejects unmasked FP replay");
    printf("RESULT failures=%d\n",failures);return failures?1:0;
}
