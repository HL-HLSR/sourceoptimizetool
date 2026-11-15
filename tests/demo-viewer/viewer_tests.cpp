#include "gh_demo_viewer_state.h"
#include "gh_demo_run_playlist.h"
#include <stdio.h>
#include <vector>
#include <string>

static int failures=0,checks=0;
static void Check(bool ok,const char* name) { ++checks;if(!ok){++failures;printf("FAIL %s\n",name);} }
struct Ticket { unsigned generation,token; };
struct Sink : GhViewer::CommandSink {
    std::vector<Ticket> queued;std::vector<std::string> dispatched;
    void QueueToken(unsigned generation,unsigned token) { Ticket t={generation,token};queued.push_back(t); }
    void DispatchCommand(const char* command) { dispatched.push_back(command); }
};
struct ScaleSink : GhViewer::CommandSink {
    GhViewer::PlaybackScale scale;float value;bool playing;std::vector<Ticket> queued;
    ScaleSink() : value(0.5f),playing(true) {}
    void QueueToken(unsigned generation,unsigned token) { Ticket t={generation,token};queued.push_back(t); }
    void DispatchCommand(const char* command) {
        float next=0;
        if(!strcmp(command,"_restore_demo_scale")) { if(scale.ConsumeRestore(value,next)&&playing)value=next; }
        else if(!strcmp(command,"stopdemo"))playing=false;
        else if(playing&&sscanf(command,"demo_timescale %f",&next)==1){value=next;scale.Applied(value);}
    }
};
struct Bytes {
    const std::vector<unsigned char>& bytes;size_t at;
    explicit Bytes(const std::vector<unsigned char>& b):bytes(b),at(0) {}
    size_t Remaining() const { return bytes.size()-at; }
    bool Read(void* out,size_t n) { if(n>Remaining())return false;memcpy(out,&bytes[at],n);at+=n;return true; }
    bool Skip(size_t n) { if(n>Remaining())return false;at+=n;return true; }
private:
    Bytes& operator=(const Bytes&);
};
static std::vector<unsigned char> RunFixture() {
    const unsigned char header[]={0xaf,0x0a,0,0,0,0,0,0,0,0,4,'D','O','N','E',0};
    std::vector<unsigned char> b(header,header+sizeof(header));
    b.insert(b.end(),40,0); // v0A full DONE frame after the two strings.
    const unsigned char tail[]={0x28,12,0,'G','H','P','L',1,0,0,0,0,0,0,0,0xff};
    b.insert(b.end(),tail,tail+sizeof(tail));return b;
}
int main() {
    Sink sink;GhViewer::CommandGate gate(&sink);
    Check(gate.Request("playdemo demos/run/segment001.dem"),"play request admitted");
    Check(sink.dispatched.empty(),"request never tears down world inside caller frame");
    Check(sink.queued.size()==1,"request emits one deferred engine token");
    if(!sink.queued.empty()) {
        Ticket t=sink.queued.back();
        Check(gate.Consume(t.generation,t.token),"normal command buffer consumes current token");
        Check(sink.dispatched.size()==1&&sink.dispatched[0]=="playdemo demos/run/segment001.dem","dispatch retains exact verified file");
        Check(!gate.Consume(t.generation,t.token),"duplicate token cannot restart demo");
    }
    gate.Request("stopdemo");Ticket cancelled={0,0};if(!sink.queued.empty())cancelled=sink.queued.back();gate.Cancel();
    const size_t before=sink.dispatched.size();
    Check(!gate.Consume(cancelled.generation,cancelled.token)&&sink.dispatched.size()==before,"cancelled stop cannot kill replacement session");
    gate.Request("playdemo replacement.dem");
    if(!sink.queued.empty()) { Ticket t=sink.queued.back();Check(gate.Consume(t.generation,t.token),"replacement generation remains dispatchable"); }
    Check(!gate.Request(""),"empty command refused");
    char oversized[300];memset(oversized,'x',sizeof(oversized));oversized[sizeof(oversized)-1]=0;
    Check(!gate.Request(oversized),"truncated world-changing command refused");
    char canonical[160],manifest[180];
    Check(GhViewer::DemoRequest("2026-10-28_19-20-21-123/segment001.dem",canonical,sizeof(canonical))&&
        !strcmp(canonical,"demos/2026-10-28_19-20-21-123/segment001.dem"),"dated first demo canonicalized without flattening");
    Check(GhViewer::DemoRequest("demos/Old_seg001.dem",canonical,sizeof(canonical))&&
        !strcmp(canonical,"demos/old_seg001.dem"),"legacy demo canonicalized");
    Check(!GhViewer::DemoRequest("runs/test.run",canonical,sizeof(canonical)),"ordinary ghost route not adopted");
    Check(!GhViewer::DemoRequest("../evil.dem",canonical,sizeof(canonical)),"demo traversal rejected");
    Check(!GhViewer::DemoRequest("demo.dem;quit",canonical,sizeof(canonical)),"demo command injection rejected");
    Check(GhViewer::ManifestCandidate("demos/2026-10-28_19-20-21-123/segment001.dem",manifest,sizeof(manifest))&&
        !strcmp(manifest,"demos/2026-10-28_19-20-21-123/run.ghplaylist"),"dated manifest derived from owned folder");
    Check(GhViewer::ManifestCandidate("demos/old_seg001.dem",manifest,sizeof(manifest))&&
        !strcmp(manifest,"demos/old.ghplaylist"),"legacy first segment candidate retains old convention");
    Check(!GhViewer::ManifestCandidate("demos/old_seg002.dem",manifest,sizeof(manifest)),"middle segment does not imply whole run");
    Check(GhViewer::FirstMember("demos/old_seg001.dem","demos/OLD_seg001.dem"),"exact case-insensitive first membership accepted");
    Check(!GhViewer::FirstMember("demos/old_seg001.dem","demos/foreign_seg001.dem"),"foreign first segment refused");
    Check(GhViewer::DemoRequest("demos/2026-10-28_19-20-21-123/segment001",canonical,sizeof(canonical))&&
        !strcmp(canonical,"demos/2026-10-28_19-20-21-123/segment001.dem"),"standard extensionless dated playdemo request canonicalized");
    Check(GhViewer::DemoRequest("DEMOS/2026-10-28_19-20-21-123/SEGMENT001.DEM",canonical,sizeof(canonical))&&
        !strcmp(canonical,"demos/2026-10-28_19-20-21-123/segment001.dem"),"demo prefix and path are case insensitive");
    Check(GhViewer::ManifestCandidate("DeMoS/2026-10-28_19-20-21-123/SeGmEnT001",manifest,sizeof(manifest))&&
        !strcmp(manifest,"demos/2026-10-28_19-20-21-123/run.ghplaylist"),"extensionless mixed-case request resolves owned candidate");
    Check(GhViewer::FirstMember("DEMOS/2026-10-28_19-20-21-123/SEGMENT001","demos/2026-10-28_19-20-21-123/segment001.dem"),
        "extensionless first-entry membership remains exact after normalization");
    Check(!GhViewer::FirstMember("DEMOS/2026-10-28_19-20-21-123/SEGMENT002","demos/2026-10-28_19-20-21-123/segment001.dem"),
        "extensionless middle segment never impersonates first entry");
    GhViewer::RecordedInput input;
    input.Note(100,0x1234,10.0f,25.0f);
    Check(input.Ready()&&input.Buttons()==0x1234&&input.Yaw()==25.0f,"recorded input snapshot preserves runner state");
    input.Reset();
    Check(!input.Ready()&&input.Buttons()==0,"segment reset never exposes previous command ring entry");
    input.Note(101,0x10,20.0f,30.0f);input.Note(102,0x20,21.0f,31.0f);
    Check(input.Buttons()==0x20&&input.Pitch()==21.0f,"new recorded command replaces prior snapshot");
    GhViewer::Navigation nav;
    Check(!nav.Request(0,-1,3),"prev at first entry refused");
    Check(nav.Request(0,1,3),"next admitted");
    Check(!nav.Ready(true,false),"next waits for native stop rather than reentering start");
    Check(!nav.Request(0,1,3),"duplicate next while stop pending refused");
    Check(nav.Ready(false,true)&&nav.Take()==1,"observed stop admits exactly requested next");
    Check(!nav.Pending(),"next consumed once");
    Check(!nav.Request(2,1,3),"next at final entry refused");
    nav.Request(2,-1,3);nav.Reset();
    Check(!nav.Pending(),"cancellation clears navigation intent");
    std::vector<unsigned char> run=RunFixture(),publicData;Bytes reader(run);
    Check(GhViewer::ExtractRunPlaylist(reader,publicData)&&publicData.size()==12&&
        !memcmp(&publicData[0],"GHPL",4),"canonical run public playlist extracted before encrypted tail");
    std::vector<unsigned char> truncated=run;truncated.pop_back();Bytes shortReader(truncated);
    Check(!GhViewer::ExtractRunPlaylist(shortReader,publicData),"unfinished run without tail terminator rejected");
    std::vector<unsigned char> duplicate=run;duplicate.insert(duplicate.end()-1,run.begin()+56,run.end()-1);Bytes duplicateReader(duplicate);
    Check(!GhViewer::ExtractRunPlaylist(duplicateReader,publicData),"duplicate public playlist rejected");
    std::vector<unsigned char> fake=run;fake[0]=0;Bytes fakeReader(fake);
    Check(!GhViewer::ExtractRunPlaylist(fakeReader,publicData),"foreign run magic rejected");
    Bytes routeTruncated(truncated),routeDuplicate(duplicate),routeMalformed(fake);
    Check(GhViewer::CanonicalRunRoute(true,GhViewer::ExtractRunPlaylist(routeTruncated,publicData))==GhViewer::RUN_REJECT,
        "existing truncated canonical run cannot fall through to a stale sidecar");
    Check(GhViewer::CanonicalRunRoute(true,GhViewer::ExtractRunPlaylist(routeDuplicate,publicData))==GhViewer::RUN_REJECT,
        "existing duplicate-block canonical run cannot fall through to a stale sidecar");
    Check(GhViewer::CanonicalRunRoute(true,GhViewer::ExtractRunPlaylist(routeMalformed,publicData))==GhViewer::RUN_REJECT,
        "existing malformed canonical run cannot fall through to a stale sidecar");
    Check(GhViewer::CanonicalRunRoute(false,false)==GhViewer::RUN_LEGACY,"absent canonical run retains exact legacy sidecar route");
    Check(GhViewer::CanonicalRunRoute(true,true)==GhViewer::RUN_CANONICAL,"valid existing canonical run remains authoritative");
    GhViewer::HoldPolicy hold;
    hold.Captured(1280,720);hold.Hold(false,false);
    Check(hold.Update(false,true,false,1280,720)&&hold.HaveFrame(),"automatic transition holds the safe capture");
    Check(!hold.Update(false,false,false,1280,720)&&!hold.HaveFrame(),"focus loss releases presentation and invalidates device-dependent image");
    Check(hold.Update(false,true,false,1280,720)&&!hold.HaveFrame(),"focus return uses safe fallback until new world ready");
    Check(!hold.Update(true,true,false,1280,720)&&!hold.Holding(),"valid current world releases held presentation");
    hold.Captured(1280,720);hold.Hold(false,false);
    Check(hold.Update(false,true,false,1920,1080)&&!hold.HaveFrame(),"resize cannot display an old capture as valid");
    Check(!hold.Update(false,true,true,1920,1080),"viewer UI temporarily yields the hold");
    Check(hold.Update(false,true,false,1920,1080),"hold resumes after viewer UI closes without an Escape latch");
    hold.Clear();hold.Captured(1280,720);hold.Hold(false,false);
    Check(hold.Update(false,true,false,1280,720),"new explicit session starts with clean presentation ownership");
    ScaleSink scaleSink;GhViewer::CommandGate scaleGate(&scaleSink);
    Check(!scaleSink.scale.Owns(1.0f),"unapplied default speed never owns engine value");
    scaleSink.scale.Request(1.0f);scaleGate.Request("demo_timescale 1");Ticket applied=scaleSink.queued.back();
    scaleGate.Consume(applied.generation,applied.token);
    scaleSink.scale.Request(2.0f);scaleGate.Request("demo_timescale 2");Ticket pending=scaleSink.queued.back();
    scaleGate.Cancel();
    if(scaleSink.scale.Owns(scaleSink.value))scaleSink.value=0.5f;
    Check(scaleSink.value==0.5f,"batched speed request then stop restores original scale after pending request cancelled");
    Check(!scaleGate.Consume(pending.generation,pending.token)&&scaleSink.value==0.5f,"cancelled speed token cannot undo restored scale");
    scaleSink.scale.Applied(0.1f);
    Check(scaleSink.scale.Owns(0.1f),"speed lease tracks actual accepted value rather than request");
    Check(!scaleSink.scale.Owns(0.75f),"external engine speed change is never overwritten on restore");
    scaleSink.scale.Release();Check(!scaleSink.scale.Owns(0.1f),"released speed lease cannot restore twice");
    Check(!GhViewer::CaptureAllowed(false,false,false,1280,720,1280,720,false),"inactive app never queues GPU capture");
    Check(!GhViewer::CaptureAllowed(true,true,false,1280,720,1280,720,false),"loading image is never captured as safe world");
    Check(!GhViewer::CaptureAllowed(true,false,true,1280,720,1280,720,false),"public resizing flag blocks capture");
    Check(!GhViewer::CaptureAllowed(true,false,false,1280,720,0,0,false),"unavailable backbuffer dimensions block capture");
    Check(!GhViewer::CaptureAllowed(true,false,false,1280,720,1920,1080,false),"mismatched screen and backbuffer block capture");
    Check(!GhViewer::CaptureAllowed(true,false,false,1280,720,1280,720,true),"held transition image is never overwritten");
    Check(GhViewer::CaptureAllowed(true,false,false,1280,720,1280,720,false),"active stable world admits capture");
    ScaleSink commandOnly;GhViewer::CommandGate commandGate(&commandOnly);
    commandOnly.scale.Begin(commandOnly.value);commandOnly.scale.Request(1);commandGate.Request("demo_timescale 1");
    Ticket firstScale=commandOnly.queued.back();commandGate.Consume(firstScale.generation,firstScale.token);
    commandOnly.scale.Request(2);commandGate.Request("demo_timescale 2");Ticket abandonedScale=commandOnly.queued.back();
    commandGate.Cancel();
    Check(commandOnly.scale.Cancel(commandOnly.value)&&commandOnly.scale.RestorePending(),"command-only speed schedules restoration from public observed value");
    commandGate.Request("_restore_demo_scale");Ticket firstRestore=commandOnly.queued.back();
    // A replacement/cancellation can invalidate the queued cleanup, but must
    // retain the original baseline and reissue cleanup in its new generation.
    commandGate.Cancel();
    Check(commandOnly.scale.Cancel(commandOnly.value),"second cancellation retains pending speed cleanup");
    commandGate.Request("_restore_demo_scale");Ticket finalRestore=commandOnly.queued.back();
    commandGate.Request("stopdemo");Ticket orderedStop=commandOnly.queued.back();
    Check(!commandGate.Consume(abandonedScale.generation,abandonedScale.token)&&
        !commandGate.Consume(firstRestore.generation,firstRestore.token),"cancelled scale and restore tokens cannot run in replacement generation");
    commandGate.Consume(finalRestore.generation,finalRestore.token);
    Check(commandOnly.value==0.5f&&!commandOnly.scale.RestorePending(),"normal command dispatch restores original scale once without ConVar");
    commandGate.Consume(orderedStop.generation,orderedStop.token);
    Check(!commandOnly.playing&&commandOnly.value==0.5f,"owned scale restores before queued native stop");
    GhViewer::EscapeProvenance escape;
    Check(!escape.Observe(false,false),"automatic main menu at EOF is not viewer escape provenance");
    Check(escape.Observe(true,false),"actual Escape edge releases transition presentation");
    Check(!escape.Observe(true,false),"held Escape key does not invent another viewer action");
    Check(escape.Observe(false,true),"explicit Escape command releases the transition");
    Check(!escape.Observe(false,false),"console visibility does not invent an Escape action");
    Check(!GhViewer::PresentationReady(2,0,0,0,2),"first world submission before HUD reset never releases hold");
    Check(!GhViewer::PresentationReady(2,2,0,2,2),"new HUD paint before recorded input never admits startup world");
    Check(!GhViewer::PresentationReady(2,2,2,1,2),"previous segment HUD paint cannot admit new segment");
    Check(!GhViewer::PresentationReady(2,1,2,2,2),"previous segment HUD reset cannot admit new segment");
    Check(!GhViewer::PresentationReady(2,2,1,2,2),"previous segment decoded input cannot admit new segment");
    Check(GhViewer::PresentationReady(2,2,2,2,2),"matching reset input HUD paint and world admit current generation");
    GhViewer::PresentationState resetState;resetState.Observe(true,false,0);
    unsigned retained=resetState.ResetHud(2,2,2);
    Check(!resetState.Ready(),"HUD reset invalidates an already latched ready presentation");
    Check(retained==2,"same-segment video reset retains validated recorded input for paused recovery");
    resetState.Observe(GhViewer::PresentationReady(2,2,retained,0,0),false,0);
    Check(!resetState.Ready(),"retained input alone cannot release hold before fresh HUD and world");
    resetState.Observe(GhViewer::PresentationReady(2,2,retained,2,2),true,0);
    Check(resetState.Ready(),"paused same-segment reset recovers after fresh paint without another input decode");
    Check(resetState.ResetHud(3,2,2)==0&&!resetState.Ready(),"new segment never inherits prior decoded input or ready latch");
    Check(resetState.ResetHud(3,0,3)==0,"input decoded before initial HUD reset is not treated as validated prior state");
    printf("viewer gate: %d/%d checks passed\n",checks-failures,checks);
    return failures?1:0;
}
