#include "lightstyle_cache_core.h"
#include <stdio.h>
#include <xmmintrin.h>
static int failures=0;static void Check(bool ok,const char*name){printf("%s %s\n",ok?"PASS":"FAIL",name);if(!ok)++failures;}
static void ComputeFpSample(float*out){
    volatile float numerator=1.0f,denominator=3.0f;
    __m128 quotient=_mm_div_ss(_mm_set_ss(numerator),_mm_set_ss(denominator));
    _mm_store_ss(out,quotient);out[1]=0;out[2]=0;out[3]=1;
}
int main(){
    gh_style::ShadowCache c;Check(c.Initialize(),"initialize verified reuse cache");
    gh_style::Key key={};key.size=2;key.flags=7;key.styleIds=0xffffff00;key.styleValues[0]=264;key.mxcsr=0x1f80;key.x87control=_MCW_EM;
    uint32_t source[8]={1,2,3,4,5,6,7,8};
    float a[8]={.25f,.5f,.75f,1,1,2,3,.5f},b[8]={4,5,6,1,7,8,9,.25f},d[8]={1,0,0,1,0,1,0,1};
    const void*expected[4]={a,b,d,a};float copies[4][8]={};void*out[4]={copies[0],copies[1],copies[2],copies[3]};uint32_t flags=0;
    Check(c.Remember(0,key,source,sizeof(source),expected,sizeof(a),4,key.mxcsr|0x20,true),"first real calculation seeds finite outputs and post-SSE flags");
    Check(!c.TryReuse(0,key,source,sizeof(source),out,sizeof(a),4,flags)&&copies[0][0]==0,"unverified seed cannot bypass original");
    Check(c.Confirm(0,key,source,sizeof(source),expected,sizeof(a),4,key.mxcsr|0x20,true),"second real execution confirms exact output and post-SSE state");
    Check(c.TryReuse(0,key,source,sizeof(source),out,sizeof(a),4,flags),"verified entry copies complete outputs");
    Check(!memcmp(copies[0],a,sizeof(a))&&!memcmp(copies[1],b,sizeof(b))&&!memcmp(copies[2],d,sizeof(d))&&!memcmp(copies[3],a,sizeof(a))&&flags==(key.mxcsr|0x20),"all bump layers and alpha bits copied; post-exception flags retained");
    memset(copies,0,sizeof(copies));source[0]^=1;
    Check(!c.TryReuse(0,key,source,sizeof(source),out,sizeof(a),4,flags)&&copies[0][0]==0,"changed raw source fails before any destination write");source[0]^=1;
    ++key.styleValues[0];Check(!c.TryReuse(0,key,source,sizeof(source),out,sizeof(a),4,flags),"changed lightstyle fails verified reuse");--key.styleValues[0];
    key.mxcsr^=0x20;Check(!c.TryReuse(0,key,source,sizeof(source),out,sizeof(a),4,flags),"different pre-exception status fails reuse");key.mxcsr^=0x20;
    key.mxcsr^=0x100;Check(!c.TryReuse(0,key,source,sizeof(source),out,sizeof(a),4,flags),"unmasked SSE environment fails reuse");key.mxcsr^=0x100;
    ++key.x87status;Check(!c.TryReuse(0,key,source,sizeof(source),out,sizeof(a),4,flags),"different x87 status fails reuse");--key.x87status;
    out[3]=NULL;Check(!c.TryReuse(0,key,source,sizeof(source),out,sizeof(a),4,flags)&&copies[0][0]==0,"invalid target layer rejected before partial copy");out[3]=copies[3];
    Check(!c.Remember(1,key,source,gh_style::ShadowCache::kLimit,expected,sizeof(a),4,key.mxcsr,true)&&c.Count()==1,"cache capacity failure preserves valid entry and calls original upstream");
    uint32_t*bits=reinterpret_cast<uint32_t*>(b);uint32_t old=bits[0];bits[0]=0x7f800000;
    Check(!c.Remember(1,key,source,sizeof(source),expected,sizeof(a),4,key.mxcsr,true),"infinite output cannot be seeded");bits[0]=0x7fc00001;
    Check(!c.Remember(1,key,source,sizeof(source),expected,sizeof(a),4,key.mxcsr,true),"NaN output cannot be seeded");bits[0]=old;
    Check(c.Remember(1,key,source,sizeof(source),expected,sizeof(a),4,key.mxcsr,false)&&c.Confirm(1,key,source,sizeof(source),expected,sizeof(a),4,key.mxcsr,false)&&
          !c.TryReuse(1,key,source,sizeof(source),out,sizeof(a),4,flags),"original changing x87 status stays non-reusable");
    b[0]+=.25f;Check(!c.Confirm(0,key,source,sizeof(source),expected,sizeof(a),4,key.mxcsr|0x20,true)&&c.Blocked(),"single wrong byte latches process cache disabled");b[0]-=.25f;
    Check(!c.TryReuse(0,key,source,sizeof(source),out,sizeof(a),4,flags),"wrong latch blocks previously verified entry");
    c.Clear();Check(c.Blocked()&&c.Bytes()==0&&c.Count()==0,"context reset frees buffers without clearing wrong latch");
    {
        gh_style::ShadowCache fp;Check(fp.Initialize(),"FP replay synthetic cache initializes");
        const uint32_t savedMxcsr=_mm_getcsr();gh_style::Key fk={};fk.size=1;fk.flags=1;fk.styleIds=0xffffff00;fk.styleValues[0]=264;fk.mxcsr=0x1f80;fk.x87control=_MCW_EM;
        float sample[4]={};const void*sampleLayers[4]={sample,NULL,NULL,NULL};float copy[4]={};void*copyLayers[4]={copy,NULL,NULL,NULL};uint32_t raw=0x12345678,post=0;
        _mm_setcsr(fk.mxcsr);ComputeFpSample(sample);const uint32_t actualPost=_mm_getcsr();
        const bool seed=fp.Remember(0,fk,&raw,sizeof(raw),sampleLayers,sizeof(sample),1,actualPost,true);
        _mm_setcsr(fk.mxcsr);ComputeFpSample(sample);const uint32_t secondPost=_mm_getcsr();
        const bool confirmed=fp.Confirm(0,fk,&raw,sizeof(raw),sampleLayers,sizeof(sample),1,secondPost,true);
        _mm_setcsr(fk.mxcsr);const bool reused=fp.TryReuse(0,fk,&raw,sizeof(raw),copyLayers,sizeof(copy),1,post);if(reused)_mm_setcsr(post);
        const uint32_t replayed=_mm_getcsr();_mm_setcsr(savedMxcsr);
        Check(seed&&confirmed&&reused&&(actualPost&0x20)&&actualPost==secondPost&&replayed==actualPost&&!memcmp(sample,copy,sizeof(sample)),"real SSE precision flag and output exactly replayed after reuse");
    }
    printf("failures=%d\n",failures);return failures?1:0;
}
