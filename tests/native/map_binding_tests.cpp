#include "map_binding.h"
#include "ambient_context_state.h"
#include "numeric_validation_fp.h"
#include <stdio.h>
#include <xmmintrin.h>
using namespace sgt::native;
static int failures=0,checks=0;
static void Check(bool okay,const char*name){++checks;printf("%s %s\n",okay?"PASS":"FAIL",name);if(!okay)++failures;}
static unsigned short Status(){unsigned short value=0;__asm {fnstsw value}return value;}
static unsigned short Control(){unsigned short value=0;__asm {fnstcw value}return value;}
static unsigned validationCalls=0;
static bool DisturbWork(void*context){
    ++validationCalls;
    _mm_setcsr(0x5fa0);__asm {fninit
                            pxor xmm7,xmm7}
    return *static_cast<bool*>(context);
}
static __declspec(noinline) bool DisturbValidation(bool result){return RunNumericValidationPreservingFp(DisturbWork,&result);}
class FixtureReader {
public:
    unsigned char data[131100];bool fail;mutable unsigned calls;
    FixtureReader():fail(false),calls(0){for(size_t i=0;i<sizeof(data);++i)data[i]=static_cast<unsigned char>(i);}
    uint64_t Size()const{return sizeof(data);}
    bool ReadAt(uint64_t offset,void*out,size_t bytes)const{++calls;if(fail||offset>Size()||bytes>Size()-offset)return false;memcpy(out,data+static_cast<size_t>(offset),bytes);return true;}
};
int main(){
    unsigned short altered=0x077f;__asm {fldcw altered}
    const unsigned short beforeControl=Control(),beforeStatus=Status();const unsigned beforeSse=_mm_getcsr();
    validationCalls=0;const bool success=DisturbValidation(true);
    Check(success&&validationCalls==1&&Control()==beforeControl&&Status()==beforeStatus&&_mm_getcsr()==beforeSse,"successful world validation preserves caller SSE and x87 environment");
    __asm {fldcw altered}_mm_setcsr(beforeSse);
    validationCalls=0;const bool refused=DisturbValidation(false);
    Check(!refused&&validationCalls==1&&Control()==beforeControl&&Status()==beforeStatus&&_mm_getcsr()==beforeSse,"refused world validation preserves caller FP before original fallback");
    __asm {fninit}_mm_setcsr(0x1f80);
    const uint32_t registerBits[4]={0x12345678u,0x9abcdef0u,0x3f800000u,0x76543210u};uint32_t registerAfter[4]={};
    double stackValue=1.5,stackAfter=0;
    __asm {fld stackValue
           movdqu xmm7,registerBits}
    const unsigned short stackedStatus=Status();const bool stacked=DisturbValidation(true);
    const unsigned short restoredStatus=Status();
    __asm {fstp stackAfter
           movdqu registerAfter,xmm7}
    Check(stacked&&stackAfter==1.5&&stackedStatus==restoredStatus&&!memcmp(registerBits,registerAfter,sizeof(registerBits)),"optimized bool wrapper preserves nonempty x87 stack and full XMM register bytes");
    unsigned short unmasked=0x037e;__asm {fldcw unmasked}_mm_setcsr(0x1f80);validationCalls=0;
    Check(!DisturbValidation(true)&&!validationCalls&&Control()==unmasked,"unmasked x87 refuses before validation getter or file work");
    __asm {fninit}_mm_setcsr(0x1f00);validationCalls=0;
    Check(!DisturbValidation(true)&&!validationCalls&&_mm_getcsr()==0x1f00,"unmasked SSE refuses before validation getter or file work");
    _mm_setcsr(0x1f80);
    WorldProfileToken token={1,2,3,4,5,6,kLightingLdr,0};WorldProfileProof proof;
    Check(!proof.Verified(token)&&!proof.Attempted(token),"identity and mode alone never prove loaded ambient source");
    proof.Record(token,false);Check(proof.Attempted(token)&&!proof.Verified(token),"failed world source attempts stay ineligible without repeated I/O");
    WorldProfileToken next=token;++next.level;Check(!proof.Attempted(next),"each restored level requires a fresh world proof even with reused pointers");
    next=token;++next.source;Check(!proof.Attempted(next),"changed source pointer can retry after incomplete or mismatching world");
    proof.Record(token,true);Check(proof.Verified(token),"successful complete world proof permits matching numeric context");
    next=token;next.opaque=1;Check(!proof.Verified(next),"opaque layout change revokes previously valid ambient proof");
    proof.Record(next,true);Check(!proof.Verified(next),"caller cannot approve nonzero opaque layout even with identity and mode");proof.Record(token,true);
    next=token;next.variant=kLightingHdr;Check(!proof.Verified(next),"actual HDR transition cannot inherit prior LDR proof");
    next=token;++next.renderer;Check(!proof.Verified(next),"renderer epoch transition requires new proof");
    proof.Reset();Check(!proof.Attempted(token)&&!proof.Verified(token),"reset drops attempt and proof without seeding unknown world");
    Check(SupportedWorldLightingLayout(0)&&!SupportedWorldLightingLayout(1)&&!SupportedWorldLightingLayout(255),"only proven zero opaque world-layout byte accepted");
    const CatalogEntry*a=FindCatalogMap("d1_canals_01"),*b=FindCatalogMap("d1_trainstation_01");MapBindingState state;
    Check(state.Bind(a,false)&&state.Known()&&state.RetainedEntry()==a,"first binding invalidates stale numeric entries");
    state.Suspend();Check(!state.Known()&&!state.MatchesClient(a->name),"shutdown suspends eligibility without dropping lock identity");
    Check(!state.Bind(a,true)&&state.MatchesClient("maps/d1_canals_01.bsp"),"same continuously held identity restore retains entries");
    Check(!state.MatchesClient(b->name)&&!state.MatchesClient("../d1_canals_01"),"client and server must match exact same catalog row");
    Check(state.Bind(b,true)&&state.RetainedEntry()==b,"A to B clears even if each file is valid");
    Check(state.Bind(a,true)&&state.RetainedEntry()==a,"B to A starts cold");
    Check(state.Bind(a,false),"same name after lock reacquisition starts cold");
    state.Reject();Check(!state.Known()&&!state.RetainedEntry()&&state.Bind(a,true),"failed binding cannot retain prior approval");
    state.RejectNumericSource();Check(!state.NumericReady()&&state.MatchesClient(a->name),"source mismatch blocks numeric work independently of draw session identity");
    state.Suspend();state.Bind(a,true);Check(state.NumericReady(),"next reliable level binding can retry numeric source proof");
    BspLump selected={};const BspProfile&ldr=a->profile;const BspProfile&both=FindCatalogMap("d1_canals_03")->profile;const BspProfile&hdr=FindCatalogMap("d2_prison_07_steampipe")->profile;
    Check(SelectLightingVariant(ldr,false,false,false,selected)==kLightingLdr&&selected.length==3718680,"only-LDR map can bind without hardware interface");
    Check(SelectLightingVariant(both,false,false,true,selected)==kLightingUnknown&&!selected.length,"ambiguous hardware mode never guesses equal-length source");
    Check(SelectLightingVariant(both,true,false,true,selected)==kLightingLdr&&selected.offset==both.lightingLdr.offset,"actual hardware LDR selects LDR despite HDR capable map");
    Check(SelectLightingVariant(both,true,true,true,selected)==kLightingHdr&&selected.offset==both.lightingHdr.offset,"actual hardware HDR selects HDR descriptor");
    Check(SelectLightingVariant(ldr,true,true,false,selected)==kLightingLdr,"HDR request without map HDR remains actual LDR source");
    Check(SelectLightingVariant(hdr,true,false,true,selected)==kLightingUnknown,"HDR-only map cannot fabricate missing LDR source");
    Check(SelectLightingVariant(hdr,true,true,true,selected)==kLightingHdr,"HDR-only actual HDR can select bounded source");
    FixtureReader reader;unsigned char scratch[65536],source[131072];memcpy(source,reader.data+20,sizeof(source));BspLump lump={20,sizeof(source),1,0};
    Check(ExactBspSource(reader,lump,source,true,scratch,sizeof(scratch))&&reader.calls==2,"full source compares across two bounded chunks");
    source[sizeof(source)-1]^=1;Check(!ExactBspSource(reader,lump,source,true,scratch,sizeof(scratch)),"last changed source byte rejects full binding");source[sizeof(source)-1]^=1;
    reader.fail=true;Check(!ExactBspSource(reader,lump,source,true,scratch,sizeof(scratch)),"held-reader error refuses numeric binding");reader.fail=false;
    reader.calls=0;Check(!ExactBspSource(reader,lump,source,false,scratch,sizeof(scratch))&&!reader.calls,"unreadable source never compared");
    lump.offset=static_cast<uint32_t>(reader.Size()-lump.length+1);Check(!ExactBspSource(reader,lump,source,true,scratch,sizeof(scratch)),"source descriptor one byte beyond file rejected");
    lump.offset=20;Check(!ExactBspSource(reader,lump,NULL,true,scratch,sizeof(scratch))&&!ExactBspSource(reader,lump,source,true,NULL,sizeof(scratch))&&!ExactBspSource(reader,lump,source,true,scratch,0),"invalid buffers or zero scratch refused");
    lump.length=0;Check(!ExactBspSource(reader,lump,source,true,scratch,sizeof(scratch)),"empty lightdata cannot establish numeric span");
    AmbientContextSnapshots<4> inputs;unsigned char styles[1024]={},config[4]={},dirs[72]={};inputs.Synchronize(1,styles,config,dirs);inputs.Reset();
    Check(!inputs.Matches(1,styles,config,dirs)&&inputs.Synchronize(1,styles,config,dirs)==15,"map transition reset makes every snapshot unknown until actual kernel");
    printf("checks=%d failures=%d\n",checks,failures);return failures?1:0;
}
