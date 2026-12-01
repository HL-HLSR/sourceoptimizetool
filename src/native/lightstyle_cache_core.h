#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <float.h>
#ifndef _MCW_EM
#define _MCW_EM 0x0000003fu
#endif
namespace gh_style {
struct Key {uint32_t size,flags,styleIds,styleValues[4],mxcsr,x87control,x87status;};
inline bool MaskedEnvironment(const Key&key){return (key.mxcsr&0x1f80)==0x1f80&&(key.x87control&_MCW_EM)==_MCW_EM;}
inline bool FiniteOutputs(const void*const output[4],size_t layerBytes,unsigned layers){
    if(!layerBytes||(layerBytes&15)||layerBytes>0x40000||layers<1||layers>4)return false;
    for(unsigned k=0;k<layers;++k){if(!output[k])return false;const uint32_t*p=static_cast<const uint32_t*>(output[k]);
        for(size_t i=0;i<layerBytes/4;++i)if((p[i]&0x7f800000)==0x7f800000)return false;
    }return true;
}
class ShadowCache {
public:
    enum {kEntries=32768,kLimit=64*1024*1024};
    ShadowCache():entries_(NULL),bytes_(0),count_(0),blocked_(false){}
    ~ShadowCache(){Clear();free(entries_);}
    bool Initialize(){if(!entries_)entries_=static_cast<Entry*>(calloc(kEntries,sizeof(Entry)));return entries_!=NULL;}
    bool Matches(size_t index,const Key&key,const void*input,size_t inputBytes,size_t layerBytes,unsigned layers)const{
        if(blocked_||!entries_||index>=kEntries||!input||layers<1||layers>4||layerBytes==0||!MaskedEnvironment(key))return false;
        const Entry&e=entries_[index];return e.data&&e.inputBytes==inputBytes&&e.layerBytes==layerBytes&&e.layers==layers&&
            memcmp(&e.key,&key,sizeof(key))==0&&memcmp(e.data,input,inputBytes)==0;
    }
    bool CompareOutput(size_t index,const void*const output[4])const{
        if(!entries_||index>=kEntries||!entries_[index].data)return false;
        const Entry&e=entries_[index];for(unsigned i=0;i<e.layers;++i)if(!output[i]||memcmp(e.data+e.inputBytes+i*e.layerBytes,output[i],e.layerBytes))return false;
        return true;
    }
    bool Remember(size_t index,const Key&key,const void*input,size_t inputBytes,const void*const output[4],size_t layerBytes,unsigned layers,uint32_t postMxcsr=0,bool fpCompatible=false){
        if(blocked_||!entries_||index>=kEntries||!input||!inputBytes||layers<1||layers>4||!layerBytes||layerBytes>0x40000||!MaskedEnvironment(key)||!FiniteOutputs(output,layerBytes,layers))return false;
        for(unsigned i=0;i<layers;++i)if(!output[i])return false;
        const size_t total=inputBytes+layerBytes*layers;if(total<inputBytes||total>kLimit)return false;
        Entry&e=entries_[index];const size_t old=e.data?e.inputBytes+e.layerBytes*e.layers:0;
        if(total>kLimit-(bytes_-old))return false;
        // A replacement may discard only our diagnostic comparison entry.
        if(e.data){free(e.data);bytes_-=old;--count_;memset(&e,0,sizeof(e));}
        e.data=static_cast<unsigned char*>(malloc(total));if(!e.data)return false;
        e.key=key;e.inputBytes=inputBytes;e.layerBytes=layerBytes;e.layers=layers;e.postMxcsr=postMxcsr;e.fpCompatible=fpCompatible&&((postMxcsr^key.mxcsr)&~0x3f)==0;
        memcpy(e.data,input,inputBytes);for(unsigned i=0;i<layers;++i)memcpy(e.data+inputBytes+i*layerBytes,output[i],layerBytes);
        bytes_+=total;++count_;return true;
    }
    bool Confirm(size_t index,const Key&key,const void*input,size_t inputBytes,const void*const output[4],size_t layerBytes,unsigned layers,uint32_t postMxcsr,bool fpCompatible){
        if(!Matches(index,key,input,inputBytes,layerBytes,layers))return false;
        Entry&e=entries_[index];
        if(!FiniteOutputs(output,layerBytes,layers)||!CompareOutput(index,output)||e.postMxcsr!=postMxcsr){blocked_=true;return false;}
        // Require two real original executions with the same complete input,
        // output and post-SSE state. x87 status must be unchanged by both.
        e.verified=e.fpCompatible&&fpCompatible;
        return true;
    }
    bool TryReuse(size_t index,const Key&key,const void*input,size_t inputBytes,void*const output[4],size_t layerBytes,unsigned layers,uint32_t&postMxcsr)const{
        if(!Matches(index,key,input,inputBytes,layerBytes,layers))return false;
        const Entry&e=entries_[index];if(!e.verified||!e.fpCompatible)return false;
        for(unsigned i=0;i<layers;++i)if(!output[i])return false;
        for(unsigned i=0;i<layers;++i)memcpy(output[i],e.data+e.inputBytes+i*layerBytes,layerBytes);
        postMxcsr=e.postMxcsr;return true;
    }
    void Clear(){if(entries_)for(size_t i=0;i<kEntries;++i){free(entries_[i].data);memset(&entries_[i],0,sizeof(Entry));}bytes_=0;count_=0;}
    size_t Bytes()const{return bytes_;}size_t Count()const{return count_;}bool Blocked()const{return blocked_;}
private:
    struct Entry {Key key;size_t inputBytes,layerBytes;unsigned layers;unsigned char*data;uint32_t postMxcsr;bool fpCompatible,verified;};
    ShadowCache(const ShadowCache&);ShadowCache&operator=(const ShadowCache&);
    Entry*entries_;size_t bytes_,count_;bool blocked_;
};
inline bool CanonicalInput(const void*const layers[4],size_t texels,unsigned count){
    if(texels<1||texels>16384||count<1||count>4)return false;
    for(unsigned k=0;k<count;++k){if(!layers[k])return false;const uint32_t*p=static_cast<const uint32_t*>(layers[k]);
        for(size_t i=0;i<texels;++i,p+=4)if(p[0]||p[1]||p[2]||p[3]!=0x3f800000)return false;
    }return true;
}
}
