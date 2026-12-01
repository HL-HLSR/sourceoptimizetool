#ifndef SGT_CONFIG_CONTROLLER_H
#define SGT_CONFIG_CONTROLLER_H
#include "../include/sgt_api.h"
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif
#include <string>
namespace sgt {
const char* CanonicalName(unsigned setting);
const char* LegacyName(unsigned setting);
const char* SettingDefault(unsigned setting);
struct ObservedFeature {
    unsigned flags;
    float effective_value;
    std::string reason;
    ObservedFeature() : flags(0), effective_value(0), reason("unavailable: no component adapter") {}
};
class ConfigSink {
public:
    virtual ~ConfigSink() {}
    virtual void Apply(unsigned setting, bool enabled) = 0;
    virtual ObservedFeature Observe(unsigned setting) = 0;
    virtual void PublishApplied(unsigned setting, bool applied) = 0;
    virtual void MirrorRequested(unsigned setting, const char* raw) = 0;
    virtual void PublishState(const SGT_FeatureState& state) = 0;
};
class ConfigController {
public:
    ConfigController();
    void Initialize(unsigned setting, const char* raw, bool wanted, ConfigSink& sink);
    void Request(unsigned setting, const char* raw, bool wanted, ConfigSink& sink);
    void Refresh(ConfigSink& sink);
    void Reset(ConfigSink& sink);
    bool wanted(unsigned setting) const;
    const std::string& raw(unsigned setting) const;
    const SGT_FeatureState& state(unsigned setting) const;
    bool mirroring() const { return mirroring_; }
private:
    struct SettingState { bool initialized, wanted; std::string raw; SGT_FeatureState status; };
    SettingState settings_[SGT_SETTING_COUNT];
    bool mirroring_;
    void Update(unsigned setting, const char* raw, bool wanted, bool initialize, ConfigSink& sink);
    void Observe(unsigned setting, ConfigSink& sink);
};
class ReconnectIO {
public:
    virtual ~ReconnectIO() {}
    virtual bool Available() const = 0;
    virtual float Value() const = 0;
    virtual const char* Raw() const = 0;
    virtual void SetFloat(float value) = 0;
    virtual void SetRaw(const char* value) = 0;
};
class ReconnectController {
public:
    ReconnectController();
    void SetEnabled(bool enabled, ReconnectIO& io);
    void LevelInit(bool dedicated, int max_clients, ReconnectIO& io);
    void Shutdown(ReconnectIO& io);
    void ObserveExternal(float current);
    ObservedFeature Refresh(ReconnectIO& io);
    bool owned() const { return owned_; }
    bool user_changed() const { return user_changed_; }
private:
    bool enabled_, mode_known_, dedicated_, owned_, user_changed_;
    int max_clients_;
    float ours_;
    std::string original_, reason_;
    void Restore(ReconnectIO& io);
};
class SoundscapeController {
public:
    SoundscapeController();
    bool Keep(unsigned role, const SGT_SoundscapeKey& key, bool enabled) const;
    bool Remember(unsigned role, const SGT_SoundscapeKey& key);
    void Forget(unsigned role);
private:
    SGT_SoundscapeKey keys_[2];
};
}
#endif
