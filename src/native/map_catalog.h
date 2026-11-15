#ifndef SGT_MAP_CATALOG_H
#define SGT_MAP_CATALOG_H
#include "bsp_profile.h"
namespace sgt { namespace native {
struct CatalogDependency {
    const char*name;const char*sha256;unsigned char digest[32];uint64_t fileBytes;
    uint32_t lumpOffset,lumpId,lumpVersion,lumpLength,mapRevision;
};
struct CatalogEntry {
    const char*name;const char*sha256;unsigned char digest[32],profileDigest[32];
    BspProfile profile;const CatalogDependency*dependencies;size_t dependencyCount;
    bool dependenciesSupported;
};
}}
#include "generated_map_catalog.h"
namespace sgt { namespace native {
// Accepted engine forms: basename, basename.bsp, maps/basename.bsp.
// Names use ASCII letters/digits/underscore, normalized to lowercase; no trim.
inline bool CanonicalName(const char*input,char*output,size_t capacity){
    if(!output||!capacity)return false;
    char text[73];size_t length=0;
    if(input){
        while(length<sizeof(text)&&input[length]){
            const unsigned char c=static_cast<unsigned char>(input[length]);
            text[length]=static_cast<char>(c>='A'&&c<='Z'?c+('a'-'A'):c);++length;
        }
    }
    if(!length||length==sizeof(text)){output[0]=0;return false;}
    text[length]=0;size_t start=0,end=length;
    const bool path=length>5&&!memcmp(text,"maps/",5);if(path)start=5;
    const bool extension=end>=4&&!memcmp(text+end-4,".bsp",4);if(extension)end-=4;
    if((path&&!extension)||end<=start||end-start>63||end-start>=capacity){output[0]=0;return false;}
    for(size_t i=start;i<end;++i)if(!((text[i]>='a'&&text[i]<='z')||
        (text[i]>='0'&&text[i]<='9')||text[i]=='_')){output[0]=0;return false;}
    memcpy(output,text+start,end-start);output[end-start]=0;return true;
}
inline const CatalogEntry*GetMapCatalog(size_t&count){
    count=sizeof(kGeneratedMapCatalog)/sizeof(kGeneratedMapCatalog[0]);return kGeneratedMapCatalog;
}
inline const CatalogEntry*FindCatalogMap(const char*name){
    char canonical[64];if(!CanonicalName(name,canonical,sizeof(canonical)))return NULL;
    size_t count=0;const CatalogEntry*rows=GetMapCatalog(count);size_t first=0,last=count;
    while(first<last){const size_t mid=first+(last-first)/2;const int order=strcmp(canonical,rows[mid].name);
        if(!order)return rows+mid;if(order<0)last=mid;else first=mid+1;
    }return NULL;
}
}}
#endif
