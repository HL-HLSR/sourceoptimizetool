#include "map_catalog.h"
#include <stdio.h>
using namespace sgt::native;
static int failures=0,checks=0;
static void Check(bool value,const char*name){++checks;printf("%s %s\n",value?"PASS":"FAIL",name);if(!value)++failures;}
static bool Rejected(const char*name){char out[64]="stale";return !CanonicalName(name,out,sizeof(out))&&!out[0]&&!FindCatalogMap(name);}
static bool SameLump(const BspLump&a,const BspLump&b){return a.offset==b.offset&&a.length==b.length&&a.version==b.version&&a.fourCC==b.fourCC;}
static bool SameProfile(const BspProfile&a,const BspProfile&b){return a.fileBytes==b.fileBytes&&a.version==b.version&&a.mapRevision==b.mapRevision&&
    SameLump(a.lightingLdr,b.lightingLdr)&&SameLump(a.lightingHdr,b.lightingHdr)&&SameLump(a.facesLdr,b.facesLdr)&&SameLump(a.facesHdr,b.facesHdr);}
int main(int argc,char**argv){
    char name[64]={};
    Check(CanonicalName("d1_canals_01",name,sizeof(name))&&!strcmp(name,"d1_canals_01"),"bare engine name canonicalized");
    Check(CanonicalName("maps/d1_canals_01.bsp",name,sizeof(name))&&!strcmp(name,"d1_canals_01"),"maps path canonicalized");
    Check(CanonicalName("d1_canals_01.bsp",name,sizeof(name))&&!strcmp(name,"d1_canals_01"),"basename BSP canonicalized");
    Check(CanonicalName("MAPS/D1_CANALS_01.BSP",name,sizeof(name))&&!strcmp(name,"d1_canals_01"),"ASCII case normalized");
    strcpy_s(name,"maps/d1_canals_01.bsp");Check(CanonicalName(name,name,sizeof(name))&&!strcmp(name,"d1_canals_01"),"in place canonicalization does not erase input");
    Check(Rejected(NULL)&&Rejected(""),"empty or null names rejected");
    Check(Rejected("../d1_canals_01")&&Rejected("maps/../d1_canals_01.bsp"),"traversal rejected");
    Check(Rejected("C:/maps/d1_canals_01.bsp")&&Rejected("/maps/d1_canals_01.bsp"),"absolute paths rejected");
    Check(Rejected("maps\\d1_canals_01.bsp")&&Rejected("maps//d1_canals_01.bsp"),"unexpected separators rejected");
    Check(Rejected("maps/d1_canals_01")&&Rejected("levels/d1_canals_01.bsp"),"only documented engine path form accepted");
    Check(Rejected("d1_canals_01.txt")&&Rejected("d1_canals_01.bsp.bsp"),"unexpected or repeated extension rejected");
    Check(Rejected("d1_canals_01 ")&&Rejected(" d1_canals_01")&&Rejected("d1_canals_01\n"),"whitespace is not silently stripped");
    Check(Rejected("d1_canals_01:stream")&&Rejected("d1_canals_01%2e")&&Rejected("d1-canals-01"),"non-name characters rejected");
    char longName[80];memset(longName,'a',79);longName[79]=0;Check(Rejected(longName),"overlong names rejected without truncation");
    char tiny[4]="old";Check(!CanonicalName("d1_canals_01",tiny,sizeof(tiny))&&!tiny[0],"insufficient output capacity rejected and cleared");
    Check(!CanonicalName("d1_canals_01",NULL,64)&&!CanonicalName("d1_canals_01",name,0),"invalid output span rejected");
    const CatalogEntry*canals=FindCatalogMap("maps/d1_canals_01.bsp");
    Check(canals&&!strcmp(canals->sha256,"017ebf89fd1eca701099e9eff6d3cc06e9c874c82a154481c62bd3b3e4413f40")&&canals->profile.fileBytes==8324612&&canals->profile.lightingLdr.length==3718680&&canals->digest[0]==0x01&&canals->digest[31]==0x40,"known canals file pins independent baseline identity");
    const CatalogEntry*hdr=FindCatalogMap("d2_prison_07_steampipe");Check(hdr&&!hdr->profile.lightingLdr.length&&hdr->profile.lightingHdr.length==7781824,"HDR only map stays represented without selecting runtime variant");
    const CatalogEntry*lmp=FindCatalogMap("d1_trainstation_01");Check(lmp&&lmp->dependenciesSupported&&lmp->dependencyCount==2&&lmp->dependencies&&lmp->dependencies[0].lumpId==0&&lmp->dependencies[1].lumpId==0&&lmp->dependencies[0].fileBytes==317431&&lmp->dependencies[0].lumpLength==317411&&memcmp(lmp->digest,lmp->profileDigest,32),"entity overrides carry full fingerprints and composite identity");
    Check(!FindCatalogMap("unknown_valid_name"),"well formed unknown map has no catalog approval");
    Check(CanonicalName("backward_d1_canals_01",name,sizeof(name))&&!FindCatalogMap("backward_d1_canals_01"),"backward map name remains syntactically valid but has no campaign approval");
    Check(!FindCatalogMap("background01")&&!FindCatalogMap("credits")&&!FindCatalogMap("intro")&&!FindCatalogMap("gh_truehl1_test"),"miscellaneous backgrounds credits intro and test maps excluded");
    size_t count=0;const CatalogEntry*rows=GetMapCatalog(count);Check(rows&&count==69,"only 69 primary HL2 campaign identities included");
    bool sorted=rows!=NULL,consistent=rows!=NULL;unsigned primary=0,backward=0,hdrCount=0,deps=0;
    for(size_t i=0;i<count&&rows;++i){const CatalogEntry&r=rows[i];if(i&&strcmp(rows[i-1].name,r.name)>=0)sorted=false;
        if(FindCatalogMap(r.name)!=&r||strlen(r.sha256)!=64||r.dependencyCount>16||!r.dependenciesSupported)consistent=false;
        for(unsigned j=0;j<32;++j){const char digits[]="0123456789abcdef";if(r.sha256[j*2]!=digits[r.digest[j]>>4]||r.sha256[j*2+1]!=digits[r.digest[j]&15])consistent=false;}
        if(r.name[0]=='d'&&r.name[1]>='1'&&r.name[1]<='3'&&r.name[2]=='_')++primary;
        if(!strncmp(r.name,"backward_",9))++backward;if(r.profile.lightingHdr.length)++hdrCount;deps+=static_cast<unsigned>(r.dependencyCount);
    }
    Check(sorted&&consistent,"catalog lookup, ordering, hashes and bounded dependencies agree");
    Check(primary==69&&backward==0&&hdrCount==11&&deps==9,"primary campaign HDR and dependency inventory counts retained");
    if(argc==2){
        bool allFiles=rows!=NULL;
        for(size_t i=0;i<count&&rows;++i){
            char path[1024];if(sprintf_s(path,sizeof(path),"%s/%s.bsp",argv[1],rows[i].name)<0){allFiles=false;break;}
            FILE*stream=NULL;if(fopen_s(&stream,path,"rb")||!stream){allFiles=false;break;}
            unsigned char header[1036];const size_t got=fread(header,1,sizeof(header),stream);
            const int seek=_fseeki64(stream,0,SEEK_END);const __int64 fileSize=_ftelli64(stream);fclose(stream);
            BspProfile actual={};
            if(got!=sizeof(header)||seek||fileSize<0||!ParseBspProfile(header,sizeof(header),static_cast<uint64_t>(fileSize),actual)||!SameProfile(actual,rows[i].profile)){
                printf("MISMATCH %s\n",rows[i].name);allFiles=false;
            }
        }
        Check(allFiles,"native parser independently matches generated profiles for all installed BSP headers");
    }
    printf("checks=%d failures=%d\n",checks,failures);return failures?1:0;
}
