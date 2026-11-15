#ifndef SGT_BSP_PROFILE_H
#define SGT_BSP_PROFILE_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
namespace sgt { namespace native {
enum {kBspHeaderBytes=1036,kBspLightingLimit=16*1024*1024};
struct BspLump { uint32_t offset,length,version,fourCC; };
struct BspProfile {
    uint64_t fileBytes;
    uint32_t version,mapRevision;
    BspLump lightingLdr,lightingHdr,facesLdr,facesHdr;
    bool HasLighting()const{return lightingLdr.length!=0||lightingHdr.length!=0;}
};
// Explicit little-endian decoding avoids SDK packing and unaligned casts.
inline uint32_t BspRead32(const unsigned char*p){
    return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);
}
inline BspLump BspReadLump(const unsigned char*header,unsigned index){
    const unsigned char*p=header+8+index*16;
    BspLump out={BspRead32(p),BspRead32(p+4),BspRead32(p+8),BspRead32(p+12)};return out;
}
inline bool BspLumpInFile(const BspLump&lump,uint64_t fileBytes){
    if((lump.offset&0x80000000u)||(lump.length&0x80000000u)||(lump.version&0x80000000u))return false;
    return uint64_t(lump.offset)<=fileBytes&&uint64_t(lump.length)<=fileBytes-lump.offset&&
        (!lump.length||lump.offset>=kBspHeaderBytes);
}
inline bool BspCriticalLump(const BspLump&lump,bool lighting){
    if(lump.fourCC||lump.version>1||(!lump.version&&lump.length))return false;
    return lighting?(lump.length<=kBspLightingLimit&&lump.length%4==0):(lump.length%56==0);
}
inline bool BspLumpsOverlap(const BspLump&a,const BspLump&b){
    return a.length&&b.length&&uint64_t(a.offset)<uint64_t(b.offset)+b.length&&
        uint64_t(b.offset)<uint64_t(a.offset)+a.length;
}
inline bool ParseBspProfile(const unsigned char* header,size_t headerBytes,uint64_t fileBytes,BspProfile&out) {
    memset(&out,0,sizeof(out));
    if(!header||headerBytes<kBspHeaderBytes||fileBytes<kBspHeaderBytes||
       memcmp(header,"VBSP",4))return false;
    const uint32_t version=BspRead32(header+4);if(version!=19&&version!=20)return false;
    for(unsigned i=0;i<64;++i)if(!BspLumpInFile(BspReadLump(header,i),fileBytes))return false;
    const unsigned ids[4]={8,53,7,58};BspLump lumps[4];
    for(unsigned i=0;i<4;++i){
        lumps[i]=BspReadLump(header,ids[i]);if(!BspCriticalLump(lumps[i],i<2))return false;
        for(unsigned j=0;j<i;++j)if(BspLumpsOverlap(lumps[i],lumps[j]))return false;
    }
    out.fileBytes=fileBytes;out.version=version;out.mapRevision=BspRead32(header+1032);
    out.lightingLdr=lumps[0];out.lightingHdr=lumps[1];out.facesLdr=lumps[2];out.facesHdr=lumps[3];
    return true;
}
}}
#endif
