#include "native_safety.h"
#include <stdio.h>
static int failures=0;
static void Check(bool okay,const char*name){printf("%s %s\n",okay?"PASS":"FAIL",name);if(!okay)++failures;}
static gh_style::Key Key(){gh_style::Key key={};key.size=1;key.flags=1;key.styleIds=0xffffff00;key.styleValues[0]=264;key.mxcsr=0x1f80;key.x87control=_MCW_EM;return key;}
struct ResetWorker {sgt::native::RendererEpochGate* gate;HANDLE ready,done;};
static DWORD WINAPI PublishReset(void*arg){
    ResetWorker*w=static_cast<ResetWorker*>(arg);
    if(WaitForSingleObject(w->ready,1000)!=WAIT_OBJECT_0)return 1;
    w->gate->Released();w->gate->Restored();SetEvent(w->done);return 0;
}
int main(){
    gh_style::ShadowCache cache;Check(cache.Initialize(),"runtime style confirmation cache initializes");
    gh_style::Key key=Key();uint32_t source=123,bits[4]={0x3f800000,0,0,0x3f800000};const void*layers[4]={bits,NULL,NULL,NULL};
    Check(sgt::native::RecordStyleOriginal(cache,0,key,&source,4,layers,16,1,false,key.mxcsr,true)&&cache.Count()==1,"runtime first original seeds finite output");
    const bool priorHit=cache.Matches(0,key,&source,4,16,1);bits[0]=0x7fc00001;
    Check(priorHit&&!sgt::native::RecordStyleOriginal(cache,0,key,&source,4,layers,16,1,priorHit,key.mxcsr,true)&&cache.Blocked(),"runtime second NaN original reaches Confirm and latches conflict");
    bits[0]=0x3f800000;
    Check(!sgt::native::RecordStyleOriginal(cache,0,key,&source,4,layers,16,1,true,key.mxcsr,true)&&cache.Blocked(),"later finite output cannot clear runtime conflict");
    uint32_t copied[4]={},post=0;void*out[4]={copied,NULL,NULL,NULL};
    Check(!cache.TryReuse(0,key,&source,4,out,16,1,post),"finite NaN finite sequence never admits later replay");
    gh_style::ShadowCache infinite;Check(infinite.Initialize(),"infinite-result test initializes");
    sgt::native::RecordStyleOriginal(infinite,0,key,&source,4,layers,16,1,false,key.mxcsr,true);bits[0]=0x7f800000;
    Check(!sgt::native::RecordStyleOriginal(infinite,0,key,&source,4,layers,16,1,true,key.mxcsr,true)&&infinite.Blocked(),"runtime second infinite original also latches conflict");
    bits[0]=0x3f800000;
    gh_style::ShadowCache changed;Check(changed.Initialize(),"changed-input test initializes");
    sgt::native::RecordStyleOriginal(changed,0,key,&source,4,layers,16,1,false,key.mxcsr,true);++source;
    Check(!sgt::native::RecordStyleOriginal(changed,0,key,&source,4,layers,16,1,true,key.mxcsr,true),"input invalidated during original reports runtime conflict");
    gh_style::ShadowCache seed;Check(seed.Initialize(),"invalid first-result test initializes");bits[0]=0x7fc00001;
    Check(sgt::native::RecordStyleOriginal(seed,0,key,&source,4,layers,16,1,false,key.mxcsr,true)&&!seed.Count(),"invalid first output remains original fallback without a reusable entry");
    sgt::native::RestoreDrawArm arm;
    arm.Arm(true,true,10);Check(arm.Pending()&&arm.Consume(true,10)&&!arm.Pending(),"stable renderer admits exactly one armed restore");
    Check(!arm.Consume(true,10),"consumed restore cannot apply twice");
    arm.Arm(true,false,10);Check(!arm.Pending()&&!arm.Consume(true,10),"device unavailable at activation cannot arm draw intervention");
    arm.Arm(true,true,10);Check(!arm.Consume(false,11)&&!arm.Pending(),"device release invalidates pending draw intervention");
    arm.Arm(true,true,10);Check(!arm.Consume(true,12),"release then restore before next frame still invalidates old arm");
    arm.Arm(true,true,10);Check(!arm.Consume(true,11),"mode change without device loss invalidates old arm");
    arm.Arm(true,true,10);Check(arm.Consume(true,10)&&!arm.RendererMatches(true,11)&&!arm.RendererMatches(false,10),"renderer change during identity checks fails final write gate");
    arm.Arm(true,true,12);Check(arm.Consume(true,12)&&arm.RendererMatches(true,12),"a later restore can use the restored renderer epoch");
    arm.Arm(false,true,12);Check(!arm.Pending(),"new game unsupported map or disabled feature cannot arm");
    arm.Arm(true,true,12);arm.Cancel();Check(!arm.Pending(),"shutdown disable or level transition cancels pending intervention");
    sgt::native::RendererEpochGate renderer;volatile LONG deadline=125;LONG prior=0;
    arm.Arm(true,renderer.Available(),renderer.Generation());
    Check(arm.Consume(renderer.Available(),renderer.Generation())&&renderer.TryWriteDeadline(arm,&deadline,125,101,prior)&&prior==125&&deadline==101,"actual renderer gate performs stable deadline compare-exchange");
    deadline=125;arm.Arm(true,renderer.Available(),renderer.Generation());renderer.Released();
    Check(!renderer.TryWriteDeadline(arm,&deadline,125,101,prior)&&deadline==125,"actual renderer gate refuses unavailable device without writing");renderer.Restored();
    Check(!renderer.TryWriteDeadline(arm,&deadline,125,101,prior)&&deadline==125,"actual renderer gate refuses recovered device with stale epoch");
    arm.Arm(true,renderer.Available(),renderer.Generation());
    ResetWorker worker={&renderer,CreateEventW(NULL,TRUE,FALSE,NULL),CreateEventW(NULL,TRUE,FALSE,NULL)};
    HANDLE thread=worker.ready&&worker.done?CreateThread(NULL,0,PublishReset,&worker,0,NULL):NULL;
    bool interleaved=false;
    if(thread){
        const bool consumed=arm.Consume(renderer.Available(),renderer.Generation());
        SetEvent(worker.ready);const bool published=WaitForSingleObject(worker.done,1000)==WAIT_OBJECT_0;
        interleaved=consumed&&published&&!renderer.TryWriteDeadline(arm,&deadline,125,101,prior)&&deadline==125;
        WaitForSingleObject(thread,1000);CloseHandle(thread);
    }
    Check(interleaved,"off-owner release and restore during validation defeats final production write gate");
    if(worker.ready)CloseHandle(worker.ready);if(worker.done)CloseHandle(worker.done);
    arm.Arm(true,renderer.Available(),renderer.Generation());deadline=124;
    Check(renderer.TryWriteDeadline(arm,&deadline,125,101,prior)&&prior==124&&deadline==124,"actual renderer gate preserves an independently changed engine deadline");
    printf("RESULT failures=%d\n",failures);return failures?1:0;
}
