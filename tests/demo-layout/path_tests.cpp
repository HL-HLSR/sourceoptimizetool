#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define Q_snprintf _snprintf
#include "gh_demo_playlist.h"
static int checks;
#define CHECK(x) { ++checks; if(!(x)) { printf("FAIL line %d: %s\n",__LINE__,#x); return 1; } }
int main() {
    CHECK(GhDemo::SafeFile("demos/arbitrary/segment001.dem"));
    CHECK(GhDemo::SafeFile("demos/prolert01/segment001.dem"));
    CHECK(!GhDemo::SafeFile("demos/CON/segment001.dem"));
    CHECK(!GhDemo::SafeFile("demos/myrun01/segment001.dem"));
    CHECK(GhDemo::SafeFile("demos/2026-10-28_17-42-09-123/segment001.dem"));
    CHECK(GhDemo::SafeFile("demos/2026-10-28_17-42-09-123-2/segment4096_100.dem"));
    CHECK(GhDemo::SafeFile("demos/legacy_seg001.dem"));
    const char* bad[]={"demos/../a.dem","demos/2026-10-28_17-42-09-123/../a.dem",
      "demos/2026-10-28_17-42-09-123/a/b.dem","demos/2026-10-28_17-42-09-123//segment001.dem",
      "demos/2026-10-28_17-42-09-123/segment001.dem;quit","demos/2026-10-28_17-42-09-123/segment001.dem\n",
      "demos/2026-10-28_17-42-09-123/segment001.dem\"","demos/2026-10-28_17-42-09-123\\segment001.dem",
      "demos/2026-13-28_17-42-09-123/segment001.dem","demos/2026-10-28_24-42-09-123/segment001.dem",
      "demos/2026-10-28_17-42-09-123-0/segment001.dem","demos/2026-10-28_17-42-09-123/anything.dem",
      "demos/2026-10-28_17-42-09-123/segment000.dem","D:/demos/a.dem"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);++i)CHECK(!GhDemo::SafeFile(bad[i]));
    char name[128]; GhDemo::SegmentName("2026-10-28_17-42-09-123",1000,name,sizeof(name));
    CHECK(!strcmp(name,"demos/2026-10-28_17-42-09-123/segment1000"));
    GhDemo::SegmentName("legacy",1,name,sizeof(name));CHECK(!strcmp(name,"demos/legacy_seg001"));
    char over[200];memset(over,'a',sizeof(over));memcpy(over,"demos/",6);memcpy(over+sizeof(over)-5,".dem",5);CHECK(!GhDemo::SafeFile(over));
    CHECK(GhDemoPath::DatedStem("2024-02-29_00-00-00-000-9999"));
    CHECK(!GhDemoPath::DatedStem("2026-02-29_00-00-00-000"));
    CHECK(!GhDemoPath::DatedStem("2026-10-28_17-42-09-123-10000"));
    CHECK(!GhDemoPath::DatedStem("2026-10-28_17-42-09-123-02"));
    CHECK(GhDemo::SafeFile("demos/2026-10-28_17-42-09-123-9999/segment4096_4294967295.dem"));
    CHECK(!GhDemo::SafeFile("demos/2026-10-28_17-42-09-123/segment4096_4294967296.dem"));
    CHECK(!GhDemo::SafeFile("demos/2026-10-28_17-42-09-123/segment4097.dem"));
    CHECK(!GhDemo::SafeFile("demos/2026-10-28_17-42-09-123/segment0001.dem"));
    CHECK(GhDemoPath::PlaylistName("2026-10-28_17-42-09-123-9999",name,sizeof(name)));
    CHECK(!strcmp(name,"demos/2026-10-28_17-42-09-123-9999/run.ghplaylist"));
    CHECK(GhDemoPath::PlaylistName("legacy",name,sizeof(name))&&!strcmp(name,"demos/legacy.ghplaylist"));
    char tiny[4];CHECK(!GhDemoPath::SegmentName("legacy",1,tiny,sizeof(tiny))&&!tiny[0]);
    CHECK(!GhDemoPath::PlaylistName("legacy",tiny,sizeof(tiny))&&!tiny[0]);
    CHECK(!GhDemoPath::SegmentName("legacy",4097,name,sizeof(name))&&!name[0]);
    char maxStem[65];memset(maxStem,'a',64);maxStem[64]=0;CHECK(GhDemoPath::SegmentName(maxStem,4096,name,sizeof(name))&&strlen(name)==78);
    char exact[79];CHECK(GhDemoPath::SegmentName(maxStem,4096,exact,sizeof(exact)));
    char shortBuffer[78];CHECK(!GhDemoPath::SegmentName(maxStem,4096,shortBuffer,sizeof(shortBuffer))&&!shortBuffer[0]);
    printf("demo layout paths: %d checks passed\n",checks);return 0;
}
