#include "bsp_profile.h"
#include <stdio.h>
using namespace sgt::native;
static int failures=0,checks=0;
static void Check(bool value,const char*name){++checks;printf("%s %s\n",value?"PASS":"FAIL",name);if(!value)++failures;}
static void Put(unsigned char*h,size_t at,uint32_t v){h[at]=static_cast<unsigned char>(v);h[at+1]=static_cast<unsigned char>(v>>8);h[at+2]=static_cast<unsigned char>(v>>16);h[at+3]=static_cast<unsigned char>(v>>24);}
static void Lump(unsigned char*h,unsigned id,uint32_t ofs,uint32_t len,uint32_t ver=1,uint32_t cc=0){size_t at=8+id*16;Put(h,at,ofs);Put(h,at+4,len);Put(h,at+8,ver);Put(h,at+12,cc);}
static void Good(unsigned char*h,unsigned version=19){memset(h,0,1036);memcpy(h,"VBSP",4);Put(h,4,version);Put(h,1032,42);Lump(h,7,1036,56);Lump(h,8,1092,16);}
int main(){
    unsigned char h[1036];BspProfile p={};Good(h);
    Check(ParseBspProfile(h,sizeof(h),1108,p)&&p.version==19&&p.fileBytes==1108&&p.mapRevision==42&&p.lightingLdr.offset==1092&&p.lightingLdr.length==16&&p.facesLdr.length==56&&p.HasLighting(),"valid v19 exposes exact descriptors and identity");
    Good(h,20);Check(ParseBspProfile(h,sizeof(h),1108,p)&&p.version==20,"valid v20 accepted");
    Good(h);Lump(h,8,0,0,0);Check(ParseBspProfile(h,sizeof(h),1108,p)&&!p.HasLighting(),"empty lighting retains identity but no numeric opportunity");
    Good(h,20);Lump(h,8,0,0,0);Lump(h,53,1092,16);Lump(h,58,1108,56);Check(ParseBspProfile(h,sizeof(h),1164,p)&&p.HasLighting()&&!p.lightingLdr.length&&p.lightingHdr.offset==1092&&p.facesHdr.length==56,"HDR-only profile represented");
    Good(h,20);Lump(h,53,1108,16);Check(ParseBspProfile(h,sizeof(h),1124,p)&&p.lightingLdr.length==p.lightingHdr.length&&p.lightingLdr.offset!=p.lightingHdr.offset,"equal length variants retain distinct source descriptors");
    Good(h);Check(!ParseBspProfile(NULL,sizeof(h),1108,p),"null header rejected");
    Check(!ParseBspProfile(h,1035,1108,p),"short header rejected");
    Check(!ParseBspProfile(h,sizeof(h),1035,p),"file shorter than header rejected");
    Good(h);h[0]='X';Check(!ParseBspProfile(h,sizeof(h),1108,p),"wrong magic rejected");
    Good(h,18);Check(!ParseBspProfile(h,sizeof(h),1108,p),"too old BSP rejected");
    Good(h,21);Check(!ParseBspProfile(h,sizeof(h),1108,p),"unknown BSP rejected");
    Good(h);Lump(h,8,0xffffffffu,16);Check(!ParseBspProfile(h,sizeof(h),1108,p),"signed negative offset rejected");
    Good(h);Lump(h,8,1092,0xfffffffcu);Check(!ParseBspProfile(h,sizeof(h),1108,p),"signed negative length rejected");
    Good(h);Lump(h,8,1092,20);Check(!ParseBspProfile(h,sizeof(h),1108,p),"span past file rejected");
    Good(h);Lump(h,8,0x7ffffffcu,16);Check(!ParseBspProfile(h,sizeof(h),0x80000000ULL,p),"32-bit boundary endpoint cannot wrap into file");
    Good(h);Lump(h,8,1024,16);Check(!ParseBspProfile(h,sizeof(h),1108,p),"lighting cannot overlap header");
    Good(h);Lump(h,53,1096,4);Check(!ParseBspProfile(h,sizeof(h),1108,p),"critical lighting overlap rejected");
    Good(h);Lump(h,58,1036,56);Check(!ParseBspProfile(h,sizeof(h),1108,p),"critical face overlap rejected");
    Good(h);Lump(h,8,1092,16,1,16);Check(!ParseBspProfile(h,sizeof(h),1108,p),"compressed lighting rejected");
    Good(h);Lump(h,7,1036,56,1,56);Check(!ParseBspProfile(h,sizeof(h),1108,p),"compressed face records rejected");
    Good(h);Lump(h,8,1092,15);Check(!ParseBspProfile(h,sizeof(h),1108,p),"non-RGBExp32 lighting length rejected");
    Good(h);Lump(h,7,1036,55);Check(!ParseBspProfile(h,sizeof(h),1108,p),"non-dface length rejected");
    Good(h);Lump(h,8,1092,16,2);Check(!ParseBspProfile(h,sizeof(h),1108,p),"unknown lighting version rejected");
    Good(h);Lump(h,7,1036,56,0);Check(!ParseBspProfile(h,sizeof(h),1108,p),"unknown nonempty face version rejected");
    Good(h);Lump(h,53,0,0,1);Check(ParseBspProfile(h,sizeof(h),1108,p)&&!p.lightingHdr.length,"empty HDR version1 is legal");
    Good(h);Lump(h,8,1092,16777216);Check(ParseBspProfile(h,sizeof(h),16778308,p),"inclusive 16MiB lighting bound accepted");
    Good(h);Lump(h,8,1092,16777220);Check(!ParseBspProfile(h,sizeof(h),16778312,p),"lighting over 16MiB refused");
    Good(h);Lump(h,1,0xffffffffu,8);Check(!ParseBspProfile(h,sizeof(h),1108,p),"negative noncritical descriptor rejected");
    Good(h);Lump(h,8,1092,16);Check(ParseBspProfile(h,sizeof(h),1108,p),"exact file endpoint accepted");
    Good(h);Lump(h,8,1092,16);Check(ParseBspProfile(h,sizeof(h),0xffffffffffffffffULL,p),"large file size cannot overflow descriptor check");
    Good(h);h[0]='X';memset(&p,0xff,sizeof(p));Check(!ParseBspProfile(h,sizeof(h),1108,p)&&p.fileBytes==0&&p.lightingLdr.length==0&&!p.HasLighting(),"failure clears previous profile to prevent stale eligibility");
    printf("checks=%d failures=%d\n",checks,failures);return failures?1:0;
}
