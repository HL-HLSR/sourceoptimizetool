#ifndef SGT_MAP_BINDING_H
#define SGT_MAP_BINDING_H
#include "map_catalog.h"
namespace sgt { namespace native {
enum LightingVariant {kLightingUnknown=0,kLightingLdr=1,kLightingHdr=2};
struct WorldProfileToken {
    uintptr_t world,source,records;
    uint32_t count,level,renderer,variant;
    unsigned char opaque;
};
class WorldProfileProof {
public:
    WorldProfileProof():attempted_(false),verified_(false){memset(&token_,0,sizeof(token_));}
    void Reset(){attempted_=verified_=false;}
    bool Attempted(const WorldProfileToken&token)const{return attempted_&&Same(token_,token);}
    bool Verified(const WorldProfileToken&token)const{return Attempted(token)&&verified_;}
    void Record(const WorldProfileToken&token,bool verified){
        token_=token;attempted_=true;verified_=verified&&token.world&&token.source&&token.records&&token.count&&
            token.opaque==0&&(token.variant==kLightingLdr||token.variant==kLightingHdr);
    }
    static bool Same(const WorldProfileToken&a,const WorldProfileToken&b){
        return a.world==b.world&&a.source==b.source&&a.records==b.records&&a.count==b.count&&a.level==b.level&&
            a.renderer==b.renderer&&a.variant==b.variant&&a.opaque==b.opaque;
    }
private:WorldProfileToken token_;bool attempted_,verified_;
};
// Public BSP structs do not establish this private runtime byte's meaning.
inline bool SupportedWorldLightingLayout(unsigned char opaque){return opaque==0;}
class MapBindingState {
public:
    MapBindingState():entry_(NULL),known_(false),sourceRejected_(false){}
    // Return true when callers must discard both numeric caches. Suspension
    // alone is a same-map restore; a lost lock or different row is not.
    bool Bind(const CatalogEntry*entry,bool continuous){
        const bool changed=!entry||entry_!=entry||!continuous;entry_=entry;known_=entry!=NULL;sourceRejected_=false;return changed;
    }
    void Suspend(){known_=false;}
    void Reject(){entry_=NULL;known_=false;sourceRejected_=false;}
    const CatalogEntry*RetainedEntry()const{return entry_;}
    bool Known()const{return known_;}
    void RejectNumericSource(){sourceRejected_=true;}
    bool NumericReady()const{return known_&&!sourceRejected_;}
    bool MatchesClient(const char*name)const{return known_&&entry_&&FindCatalogMap(name)==entry_;}
private:const CatalogEntry*entry_;bool known_,sourceRejected_;
};
inline LightingVariant SelectLightingVariant(const BspProfile&profile,bool hardwareKnown,bool hardwareHdr,bool mapHdr,BspLump&out){
    memset(&out,0,sizeof(out));
    if(!hardwareKnown){if(profile.lightingLdr.length&&!profile.lightingHdr.length){out=profile.lightingLdr;return kLightingLdr;}return kLightingUnknown;}
    if(hardwareHdr&&mapHdr){if(profile.lightingHdr.length){out=profile.lightingHdr;return kLightingHdr;}return kLightingUnknown;}
    if(profile.lightingLdr.length){out=profile.lightingLdr;return kLightingLdr;}return kLightingUnknown;
}
template<class Reader> bool ExactBspSource(const Reader&reader,const BspLump&lump,const void*source,bool readable,void*scratch,size_t scratchBytes){
    if(!readable||!source||!scratch||!scratchBytes||!lump.length||lump.length>kBspLightingLimit||lump.fourCC||lump.version!=1||
       uint64_t(lump.offset)>reader.Size()||uint64_t(lump.length)>reader.Size()-lump.offset)return false;
    const unsigned char*bytes=static_cast<const unsigned char*>(source);size_t done=0;
    while(done<lump.length){size_t count=lump.length-done;if(count>scratchBytes)count=scratchBytes;if(count>65536)count=65536;
        if(!reader.ReadAt(uint64_t(lump.offset)+done,scratch,count)||memcmp(scratch,bytes+done,count))return false;done+=count;
    }return true;
}
}}
#endif
