#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <map>
#include <deque>
#include <new>
#include <utility>
#include <float.h>
#ifndef _MCW_EM
#define _MCW_EM 0x0000003fu
#endif

namespace gh_ambient {

struct PointBits {
    uint32_t xyz[3];
};

struct ColorBits {
    uint32_t rgb[18];
};

struct Context {
    bool known;
    unsigned char map_sha256[32];
    uint32_t sample_count;
    uint32_t radiosity_mode;
    uint64_t material_generation;
    uint64_t renderer_generation;
    uint32_t mxcsr, x87control, x87status;

    Context() : known(false), sample_count(0), radiosity_mode(4),
        material_generation(0), renderer_generation(0), mxcsr(0), x87control(0), x87status(0) {
        memset(map_sha256, 0, sizeof(map_sha256));
    }
};

// Standalone numeric cache, NOT an engine hook. The owner must supply a verified
// context and serialize all calls. A miss/failure always requires the original
// lighting calculation. Context generation sources need live validation before
// this can be connected to a game. Construction can allocate and must occur
// behind an exception boundary in any future wrapper.
class Cache {
public:
    static const size_t kMaxEntries = 4096;
    explicit Cache(size_t capacity = kMaxEntries) :
        capacity_(capacity > kMaxEntries ? kMaxEntries : capacity),
        enabled_(false), has_context_(false), blocked_(false) {}

    void SetEnabled(bool enabled) {
        // Polling an unchanged switch must not discard entries or unblock a
        // conflicting result. Only an explicit toggle resets that latch.
        if (enabled_ == enabled) return;
        ClearEntries();
        enabled_ = enabled;
        has_context_ = false;
        blocked_ = false;
    }

    void SetContext(const Context& context) {
        if (!ValidContext(context)) {
            ClearEntries();
            has_context_ = false;
            // Retain the last context and conflict latch through unknown state.
            return;
        }
        const bool same = SameContext(context_, context);
        if (blocked_ && same) return;
        if (!has_context_ || !same) {
            ClearEntries();
            context_ = context;
            has_context_ = true;
            blocked_ = false;
        }
    }

    bool TryGet(const PointBits& point, ColorBits& output) const {
        if (!Ready() || !Finite(point.xyz, 3)) return false;
        Entries::const_iterator entry = entries_.find(point);
        if (entry == entries_.end()) return false;
        output = entry->second.color;
        return true;
    }

    bool TryReuse(const PointBits& point, ColorBits& output, uint32_t& post_mxcsr) const {
        if (!Ready() || !Finite(point.xyz, 3) ||
            (context_.mxcsr&0x1f80)!=0x1f80 || (context_.x87control&_MCW_EM)!=_MCW_EM) return false;
        Entries::const_iterator entry = entries_.find(point);
        if (entry == entries_.end() || !entry->second.verified) return false;
        output=entry->second.color; post_mxcsr=entry->second.post_mxcsr;
        return true;
    }

    bool Store(const PointBits& point, const ColorBits& color) {
        return Store(point,color,0,false);
    }
    bool Store(const PointBits& point, const ColorBits& color, uint32_t post_mxcsr, bool fp_compatible) {
        if (!Ready() || !Finite(point.xyz, 3)) return false;
        fp_compatible=fp_compatible&&((post_mxcsr^context_.mxcsr)&~0x3fu)==0;
        if (!Finite(color.rgb, 18)) {
            BlockContext();
            return false;
        }
        Entries::iterator existing = entries_.find(point);
        if (existing != entries_.end()) {
            if (memcmp(existing->second.color.rgb, color.rgb, sizeof(color.rgb)) == 0 &&
                existing->second.post_mxcsr==post_mxcsr) {
                // An incompatible original disproves this entry's replay
                // contract for the current context. Later matching colors
                // must not erase that observation and re-enable reuse.
                existing->second.fp_compatible=existing->second.fp_compatible && fp_compatible;
                existing->second.verified=existing->second.fp_compatible;
                return true;
            }
            // Identical key, different output means the context is incomplete.
            BlockContext();
            return false;
        }
        try {
            if (entries_.size() == capacity_) {
                entries_.erase(insertion_order_.front());
                insertion_order_.pop_front();
            }
            Value value; value.color=color; value.post_mxcsr=post_mxcsr;
            value.fp_compatible=fp_compatible; value.verified=false;
            entries_.insert(std::make_pair(point, value));
            insertion_order_.push_back(point);
            return true;
        } catch (const std::bad_alloc&) {
            // Also discard any partial insertion; never propagate Store's
            // allocation failure into a future game hook.
            BlockContext();
            return false;
        }
    }

    size_t Size() const { return entries_.size(); }
    size_t VerifiedCount() const {
        size_t count=0;
        for(Entries::const_iterator i=entries_.begin();i!=entries_.end();++i) if(i->second.verified)++count;
        return count;
    }
    size_t Capacity() const { return capacity_; }
    bool Ready() const {
        return enabled_ && has_context_ && !blocked_ && capacity_ != 0;
    }
    bool Blocked() const { return blocked_; }
    bool MatchesContext(const Context& context) const {
        return Ready() && SameContext(context_,context);
    }
    // Status polling runs at another callsite. This predicate is ONLY for
    // reporting whether verified entries remain ready, never for reuse.
    bool MatchesPolicyContext(const Context& context) const {
        Context policy=context;
        // Sticky exception/condition flags at the console are unrelated to
        // those at the whitelisted numeric callsite. All control modes and
        // input identities still have to agree. SetContext/TryReuse continue
        // to use the complete, unchanged FP key inside the real hook.
        policy.mxcsr=(context.mxcsr&~0x3fu)|(context_.mxcsr&0x3fu);
        policy.x87status=context_.x87status;
        return Ready() && SameContext(context_,policy);
    }

private:
    struct PointLess {
        bool operator()(const PointBits& left, const PointBits& right) const {
            for (size_t i = 0; i < 3; ++i) {
                if (left.xyz[i] != right.xyz[i])
                    return left.xyz[i] < right.xyz[i];
            }
            return false;
        }
    };
    struct Value { ColorBits color; uint32_t post_mxcsr; bool fp_compatible,verified; };
    typedef std::map<PointBits, Value, PointLess> Entries;

    static bool Finite(const uint32_t* bits, size_t count) {
        for (size_t i = 0; i < count; ++i)
            if ((bits[i] & 0x7f800000u) == 0x7f800000u) return false;
        return true;
    }

    static bool ValidContext(const Context& context) {
        // Only the measured static-prop/radiosity-4 case is in scope.
        return context.known && context.radiosity_mode == 4 &&
            context.sample_count >= 1 && context.sample_count <= 162;
    }

    static bool SameContext(const Context& left, const Context& right) {
        // Do not compare struct padding, which is not initialized by Context.
        return left.known == right.known &&
            memcmp(left.map_sha256, right.map_sha256, sizeof(left.map_sha256)) == 0 &&
            left.sample_count == right.sample_count &&
            left.radiosity_mode == right.radiosity_mode &&
            left.material_generation == right.material_generation &&
            left.renderer_generation == right.renderer_generation &&
            left.mxcsr==right.mxcsr && left.x87control==right.x87control &&
            left.x87status==right.x87status;
    }

    void ClearEntries() {
        entries_.clear();
        insertion_order_.clear();
    }

    void BlockContext() {
        ClearEntries();
        blocked_ = true;
    }

    Cache(const Cache&);
    Cache& operator=(const Cache&);

    size_t capacity_;
    bool enabled_;
    bool has_context_;
    bool blocked_;
    Context context_;
    Entries entries_;
    std::deque<PointBits> insertion_order_;
};

}
