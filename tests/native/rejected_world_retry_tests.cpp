#include "numeric_context_reset.h"
#include "native_safety.h"
#include <stdio.h>
using namespace sgt::native;
static int failures=0,checks=0;
static void Check(bool value,const char*name){++checks;printf("%s %s\n",value?"PASS":"FAIL",name);if(!value)++failures;}
typedef AmbientContextSnapshots<16> Inputs;
static unsigned Synchronize(Inputs&inputs,RendererEpochGate&renderer,const unsigned char styles[1024],const unsigned char config[16],const unsigned char directions[72]){
    const unsigned changed=inputs.Synchronize(1,styles,config,directions);
    if(changed&Inputs::kConfig)renderer.Changed();
    if(changed&Inputs::kDirections)renderer.Changed();
    return changed;
}
static gh_ambient::Context Context(){gh_ambient::Context context;context.known=true;context.map_sha256[0]=1;context.sample_count=6;
    context.mxcsr=0x1f80;context.x87control=_MCW_EM;return context;}
static bool SeedCaches(gh_ambient::Cache&ambient,gh_style::ShadowCache&styles){
    const gh_ambient::Context context=Context();ambient.SetEnabled(true);ambient.SetContext(context);
    gh_ambient::PointBits point={{0,0,0}};gh_ambient::ColorBits color={{0}};
    if(!ambient.Store(point,color,0x1f80,true)||!ambient.Store(point,color,0x1f80,true))return false;
    if(!styles.Initialize())return false;gh_style::Key key={};key.size=1;key.flags=1;key.styleIds=0xffffff00;key.mxcsr=0x1f80;key.x87control=_MCW_EM;
    const uint32_t source=0x12345678;const uint32_t color4[4]={0,0,0,0x3f800000};const void*out[4]={color4,NULL,NULL,NULL};
    return styles.Remember(0,key,&source,sizeof(source),out,sizeof(color4),1,0x1f80,true)&&
        styles.Confirm(0,key,&source,sizeof(source),out,sizeof(color4),1,0x1f80,true)&&ambient.VerifiedCount()==1&&styles.Count()==1;
}
int main(){
    Inputs inputs;RendererEpochGate renderer;WorldProfileProof proof;MapBindingState binding;
    gh_ambient::Cache ambient;gh_style::ShadowCache styles;
    unsigned char styleBits[1024]={},config[16]={},directions[72]={};
    Check(SeedCaches(ambient,styles),"real ambient and style caches hold verified entries before world refusal");
    binding.Bind(FindCatalogMap("d1_eli_01"),false);
    unsigned attempts=0,changes=0;uint32_t firstGeneration=0;
    WorldProfileToken token={1,2,3,4,5,0,kLightingLdr,0};
    for(unsigned i=0;i<8;++i){
        const unsigned changed=Synchronize(inputs,renderer,styleBits,config,directions);if(changed)++changes;
        token.renderer=renderer.Generation();if(!i)firstGeneration=token.renderer;
        if(!proof.Attempted(token)){
            ++attempts;
            // This is the same production cache/snapshot/proof reset used by
            // native_runtime ResetNumeric; false is rejected-source policy.
            ResetNumericContexts(&ambient,styles,inputs,proof,false);
            binding.RejectNumericSource();proof.Record(token,false);
        }
    }
    printf("stable refused world: ambient_entries=8 proof_attempts=%u snapshot_changes=%u renderer_first=%u renderer_last=%u\n",
        attempts,changes,firstGeneration,renderer.Generation());
    Check(attempts==1&&changes==1&&renderer.Generation()==firstGeneration,"unchanged rejected world attempts full proof once without artificial renderer epochs");
    Check(inputs.Matches(1,styleBits,config,directions)&&proof.Attempted(token)&&!proof.Verified(token)&&!binding.NumericReady(),"observed inputs remain known while rejected numeric world stays ineligible");
    Check(ambient.Size()==0&&ambient.VerifiedCount()==0&&styles.Count()==0&&styles.Bytes()==0,"rejected source still clears both actual numeric caches");
    // Genuine input changes continue to invalidate the observed context.
    config[15]^=1;const unsigned realChange=Synchronize(inputs,renderer,styleBits,config,directions);
    WorldProfileToken changedToken=token;changedToken.renderer=renderer.Generation();
    Check(realChange==Inputs::kConfig&&!proof.Attempted(changedToken),"actual configuration change can retry rejected source proof");
    ResetNumericContexts(&ambient,styles,inputs,proof);
    Check(!inputs.Matches(1,styleBits,config,directions)&&!proof.Attempted(token)&&
        Synchronize(inputs,renderer,styleBits,config,directions)==15,"default identity or mode reset still invalidates all input snapshots and proof");
    gh_ambient::Cache blocked;gh_style::ShadowCache blockedStyles;Check(SeedCaches(blocked,blockedStyles),"conflict fixture seeds actual caches");
    gh_ambient::PointBits point={{0,0,0}};gh_ambient::ColorBits wrong={{0x7fc00001}};
    blocked.Store(point,wrong,0x1f80,true);
    gh_style::Key key={};key.size=1;key.flags=1;key.styleIds=0xffffff00;key.mxcsr=0x1f80;key.x87control=_MCW_EM;
    const uint32_t source=0x12345678;const uint32_t changed[4]={0x3f800000,0,0,0x3f800000};const void*out[4]={changed,NULL,NULL,NULL};
    blockedStyles.Confirm(0,key,&source,sizeof(source),out,sizeof(changed),1,0x1f80,true);
    ResetNumericContexts(&blocked,blockedStyles,inputs,proof,false);
    Check(blocked.Blocked()&&blockedStyles.Blocked(),"source reset cannot clear either numeric mismatch latch");
    printf("checks=%d failures=%d\n",checks,failures);return failures?1:0;
}
