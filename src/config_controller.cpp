#include "config_controller.h"
#include <string.h>
namespace sgt {
static const char* const canonical[] = { "gh_optimize_load", "gh_optimize_materials", "gh_optimize_saveloadfreeze",
    "gh_optimize_soundscapes", "gh_optimize_cl_soundscapes", "gh_optimize_ambient", "gh_optimize_draw",
    "gh_optimize_lightmaps", "gh_optimize_restore_memory", "gh_optimize_profile", "gh_optimize_shader_reset" };
static const char* const legacy[] = { "_gh_optimize_load_request", "gh_fast_load_materials", "gh_fast_reconnect",
    "gh_fast_load_soundscapes", "gh_fast_load_cl_soundscapes", "", "", "", "", "gh_load_profile", "" };
const char* CanonicalName(unsigned setting) { return setting < SGT_SETTING_COUNT ? canonical[setting] : ""; }
const char* LegacyName(unsigned setting) { return setting < SGT_SETTING_COUNT ? legacy[setting] : ""; }
const char* SettingDefault(unsigned setting) { return setting <= SGT_SETTING_RESTORE_MEMORY ? "1" : "0"; }
static void Copy(char* out, size_t count, const char* text) {
    if (!count) return;
#ifdef _WIN32
    strncpy_s(out, count, text ? text : "", _TRUNCATE);
#else
    if (!text) { out[0] = 0; return; }
    size_t n = strlen(text);
    if (n >= count) n = count - 1;
    memcpy(out, text, n);
    out[n] = 0;
#endif
}
ConfigController::ConfigController() : mirroring_(false) {
    for (unsigned i=0;i<SGT_SETTING_COUNT;++i) {
        SettingState& s=settings_[i]; s.initialized=false; s.wanted=SettingDefault(i)[0]=='1'; s.raw=SettingDefault(i);
        memset(&s.status,0,sizeof(s.status)); s.status.size=sizeof(s.status); s.status.version=SGT_API_VERSION;
        s.status.setting=i; s.status.requested=s.wanted ? 1u : 0u; Copy(s.status.requested_value,sizeof(s.status.requested_value),s.raw.c_str());
        Copy(s.status.reason,sizeof(s.status.reason),"unavailable: plugin has not initialized");
    }
}
void ConfigController::Initialize(unsigned i,const char* raw,bool wanted,ConfigSink& sink) { Update(i,raw,wanted,true,sink); }
void ConfigController::Request(unsigned i,const char* raw,bool wanted,ConfigSink& sink) { Update(i,raw,wanted,false,sink); }
void ConfigController::Update(unsigned i,const char* raw,bool wanted,bool initialize,ConfigSink& sink) {
    if (i>=SGT_SETTING_COUNT || mirroring_) return;
    const std::string accepted=raw ? raw : ""; SettingState& s=settings_[i];
    const bool apply=initialize || !s.initialized || s.wanted!=wanted || (i==SGT_SETTING_PROFILE && s.raw!=accepted);
    const bool changed=s.raw!=accepted || s.wanted!=wanted || !s.initialized;
    s.initialized=true; s.raw=accepted; s.wanted=wanted;
    s.status.requested=wanted ? 1u : 0u;
    Copy(s.status.requested_value,sizeof(s.status.requested_value),accepted.c_str());
    if (changed) ++s.status.generation;
    mirroring_=true;
    if (apply) sink.Apply(i,wanted);
    Observe(i,sink);
    sink.PublishApplied(i,(s.status.flags & SGT_FEATURE_APPLIED)!=0);
    sink.MirrorRequested(i,accepted.c_str());
    sink.PublishState(s.status);
    mirroring_=false;
}
void ConfigController::Observe(unsigned i,ConfigSink& sink) {
    const ObservedFeature o=sink.Observe(i); SGT_FeatureState& state=settings_[i].status;
    if (state.flags!=o.flags || state.effective_value!=o.effective_value || strcmp(state.reason,o.reason.c_str())) ++state.generation;
    state.flags=o.flags; state.effective_value=o.effective_value; Copy(state.reason,sizeof(state.reason),o.reason.c_str());
}
void ConfigController::Refresh(ConfigSink& sink) {
    if (mirroring_) return; mirroring_=true;
    for (unsigned i=0;i<SGT_SETTING_COUNT;++i) if (settings_[i].initialized) {
        Observe(i,sink); sink.PublishApplied(i,(settings_[i].status.flags & SGT_FEATURE_APPLIED)!=0);
        sink.PublishState(settings_[i].status);
    }
    mirroring_=false;
}
void ConfigController::Reset(ConfigSink& sink) {
    for (unsigned i=0;i<SGT_SETTING_COUNT;++i) Request(i,SettingDefault(i),SettingDefault(i)[0]=='1',sink);
}
bool ConfigController::wanted(unsigned i) const { return i<SGT_SETTING_COUNT && settings_[i].wanted; }
const std::string& ConfigController::raw(unsigned i) const { return settings_[i<SGT_SETTING_COUNT ? i : 0].raw; }
const SGT_FeatureState& ConfigController::state(unsigned i) const { return settings_[i<SGT_SETTING_COUNT ? i : 0].status; }
ReconnectController::ReconnectController() : enabled_(false),mode_known_(false),dedicated_(false),owned_(false),
    user_changed_(false),max_clients_(0),ours_(0),reason_("waiting for reliable server LevelInit") {}
void ReconnectController::ObserveExternal(float current) {
    if (owned_ && current!=ours_) { owned_=false; user_changed_=true; reason_="user changed sv_max_connects_sec; left untouched"; }
}
void ReconnectController::Restore(ReconnectIO& io) {
    if (!io.Available()) { owned_=false; reason_="unavailable: sv_max_connects_sec"; return; }
    ObserveExternal(io.Value()); if (!owned_) return;
    io.SetRaw(original_.c_str());
    owned_=io.Value()==ours_; reason_=owned_ ? "restore refused; owned value retained" : "owned reconnect limit restored";
}
void ReconnectController::SetEnabled(bool enabled,ReconnectIO& io) {
    if (enabled && !enabled_) user_changed_=false;
    enabled_=enabled; if (!enabled_) Restore(io);
}
void ReconnectController::LevelInit(bool dedicated,int max_clients,ReconnectIO& io) {
    mode_known_=true; dedicated_=dedicated; max_clients_=max_clients;
    if (!io.Available()) { owned_=false; reason_="unavailable: sv_max_connects_sec"; return; }
    ObserveExternal(io.Value());
    if (!enabled_ || dedicated_ || max_clients_!=1) { Restore(io); reason_=!enabled_ ? "disabled" : "not local single player"; return; }
    if (owned_) { reason_="local single player; owned reconnect limit"; return; }
    if (user_changed_) { reason_="user changed sv_max_connects_sec; left untouched"; return; }
    if (io.Value()>=20.0f) { reason_="user limit already at least 20; left untouched"; return; }
    const float before=io.Value(); const std::string raw_before=io.Raw();
    io.SetFloat(20.0f); const float after=io.Value();
    /* Stored ConVar values are exact. A clamp/foreign callback must not become
     * our property, and a near-target original still needs restoration. */
    if (after!=20.0f || after==before) { reason_="reconnect write did not reach 20"; return; }
    original_=raw_before; ours_=after; owned_=true; reason_="local single player; owned reconnect limit";
}
void ReconnectController::Shutdown(ReconnectIO& io) { Restore(io); mode_known_=false; }
ObservedFeature ReconnectController::Refresh(ReconnectIO& io) {
    ObservedFeature o;
    if (!io.Available()) { o.reason="unavailable: sv_max_connects_sec"; return o; }
    ObserveExternal(io.Value()); o.flags=SGT_FEATURE_AVAILABLE; o.effective_value=io.Value();
    if (owned_) o.flags|=SGT_FEATURE_OWNED;
    if (enabled_ && mode_known_ && !dedicated_ && max_clients_==1 && !user_changed_ && io.Value()>=20.0f) o.flags|=SGT_FEATURE_APPLIED;
    o.reason=reason_; return o;
}
static int RoleIndex(unsigned role) { return role==SGT_HOST_CLIENT ? 0 : role==SGT_HOST_SERVER ? 1 : -1; }
static bool ValidKey(const SGT_SoundscapeKey& key) {
    if (key.size<sizeof(key) || key.version!=SGT_API_VERSION || !key.valid || key.file_count>SGT_SOUNDSCAPE_FILES
        || !memchr(key.map_name,0,sizeof(key.map_name))) return false;
    for (unsigned i=0;i<key.file_count;++i) if (key.files[i].size < -1) return false;
    return true;
}
SoundscapeController::SoundscapeController() { memset(keys_,0,sizeof(keys_)); }
bool SoundscapeController::Keep(unsigned role,const SGT_SoundscapeKey& key,bool enabled) const {
    const int i=RoleIndex(role); if (i<0 || !enabled || !ValidKey(key) || !ValidKey(keys_[i])) return false;
    const SGT_SoundscapeKey& old=keys_[i]; if (old.file_count!=key.file_count || strcmp(old.map_name,key.map_name)) return false;
    for (unsigned f=0;f<key.file_count;++f) if (old.files[f].size!=key.files[f].size ||
        (key.files[f].size>=0 && old.files[f].crc32!=key.files[f].crc32)) return false;
    return true;
}
bool SoundscapeController::Remember(unsigned role,const SGT_SoundscapeKey& key) {
    const int i=RoleIndex(role); if (i<0) return false;
    Forget(role); if (!ValidKey(key)) return false; keys_[i]=key; return true;
}
void SoundscapeController::Forget(unsigned role) { const int i=RoleIndex(role); if (i>=0) memset(&keys_[i],0,sizeof(keys_[i])); }
}
