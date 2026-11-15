#ifndef SGT_AMBIENT_CONTEXT_STATE_H
#define SGT_AMBIENT_CONTEXT_STATE_H
#include <stddef.h>
#include <string.h>

namespace sgt { namespace native {

template<size_t Bytes> class ExactAmbientSnapshot {
public:
    ExactAmbientSnapshot():known_(false){}
    void Reset(){known_=false;}
    bool Matches(const void* current)const {
        return known_ && memcmp(value_,current,Bytes)==0;
    }
    bool Synchronize(const void* current) {
        if(Matches(current))return false;
        memcpy(value_,current,Bytes);known_=true;return true;
    }
private:
    bool known_;unsigned char value_[Bytes];
};

// Only a real numeric-kernel call may advance these snapshots. Status reads
// can see transient restore inputs; Matches is const and cannot turn such a
// read into a material/renderer generation change.
template<size_t ConfigBytes> class AmbientContextSnapshots {
public:
    void Reset(){average_.Reset();styles_.Reset();config_.Reset();directions_.Reset();}
    enum Change {
        kAverage=1,kStyles=2,kConfig=4,kDirections=8
    };
    bool Matches(int average,const void* styles,const void* config,const void* directions)const {
        return average_.Matches(&average)&&styles_.Matches(styles)&&
            config_.Matches(config)&&directions_.Matches(directions);
    }
    unsigned Synchronize(int average,const void* styles,const void* config,const void* directions) {
        unsigned changed=0;
        if(average_.Synchronize(&average))changed|=kAverage;
        if(styles_.Synchronize(styles))changed|=kStyles;
        if(config_.Synchronize(config))changed|=kConfig;
        if(directions_.Synchronize(directions))changed|=kDirections;
        return changed;
    }
private:
    ExactAmbientSnapshot<sizeof(int)> average_;
    ExactAmbientSnapshot<1024> styles_;
    ExactAmbientSnapshot<ConfigBytes> config_;
    ExactAmbientSnapshot<72> directions_;
};

}}
#endif
