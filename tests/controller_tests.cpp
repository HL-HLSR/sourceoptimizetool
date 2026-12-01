#include "../src/config_controller.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <vector>
#ifndef _WIN32
#define sprintf_s(buf, fmt, ...) snprintf((buf), sizeof(buf), (fmt), __VA_ARGS__)
#define strcpy_s(dst, src) do { strncpy((dst), (src), sizeof(dst) - 1); (dst)[sizeof(dst) - 1] = 0; } while (0)
#endif
static int checks, failures;
static void Check(bool ok, const char* expression, const char* file, int line) { ++checks; if (!ok) { ++failures; printf("FAIL %s:%d: %s\n", file, line, expression); } }
#define CHECK(x) Check(!!(x), #x, __FILE__, __LINE__)
struct Sink : sgt::ConfigSink {
    unsigned apply_count; bool observed; std::string requested; std::vector<char> order;
    Sink() : apply_count(0), observed(false) {}
    void Apply(unsigned, bool enabled) { ++apply_count; observed = enabled; }
    sgt::ObservedFeature Observe(unsigned) { sgt::ObservedFeature o; o.flags = SGT_FEATURE_AVAILABLE | (observed ? SGT_FEATURE_APPLIED : 0); o.reason = "test buffer"; return o; }
    void PublishApplied(unsigned, bool) { order.push_back('a'); }
    void MirrorRequested(unsigned, const char* raw) { order.push_back('r'); requested = raw; }
    void PublishState(const SGT_FeatureState&) { order.push_back('s'); }
};
struct Limit : sgt::ReconnectIO {
    float value; std::string raw; unsigned writes; bool available;
    Limit(const char* v) : value(static_cast<float>(atof(v))), raw(v), writes(0), available(true) {}
    bool Available() const { return available; }
    float Value() const { return value; }
    const char* Raw() const { return raw.c_str(); }
    void SetFloat(float v) { ++writes; value=v; char s[64]; sprintf_s(s, "%g", v); raw=s; }
    void SetRaw(const char* s) { ++writes; raw=s; value=static_cast<float>(atof(s)); }
    void User(float v) { value=v; char s[64]; sprintf_s(s, "%g", v); raw=s; }
};
static void Mirrors() {
    sgt::ConfigController c; Sink s;
    c.Initialize(SGT_SETTING_MATERIALS, "2.5", true, s);
    CHECK(s.apply_count == 1); CHECK(s.requested == "2.5"); CHECK(c.wanted(SGT_SETTING_MATERIALS));
    CHECK(s.order.size() == 3); CHECK(s.order[0] == 'a'); CHECK(s.order[1] == 'r');
    c.Request(SGT_SETTING_MATERIALS, "2", true, s); CHECK(s.apply_count == 1); CHECK(s.requested == "2");
    c.Request(SGT_SETTING_MATERIALS, "0", false, s); CHECK(s.apply_count == 2); CHECK(!c.wanted(SGT_SETTING_MATERIALS));
    s.observed=true; c.Refresh(s); CHECK(c.state(SGT_SETTING_MATERIALS).flags & SGT_FEATURE_APPLIED);
    s.observed=false; c.Refresh(s); CHECK(!(c.state(SGT_SETTING_MATERIALS).flags & SGT_FEATURE_APPLIED));
    CHECK(s.apply_count == 2);
    CHECK(strcmp(sgt::SettingDefault(SGT_SETTING_MATERIALS), "1") == 0);
    CHECK(strcmp(sgt::LegacyName(SGT_SETTING_MATERIALS), "gh_fast_load_materials") == 0);
    CHECK(strcmp(sgt::CanonicalName(SGT_SETTING_MATERIALS), "gh_optimize_materials") == 0);
    CHECK(c.state(SGT_SETTING_MATERIALS).size == sizeof(SGT_FeatureState));
}
static void Reconnect() {
    const char* initial[] = { "2.0", "19.9995", "19.999999", "0", "-1" };
    for (unsigned i=0; i<sizeof(initial)/sizeof(initial[0]); ++i) {
        Limit io(initial[i]); sgt::ReconnectController r;
        r.SetEnabled(true, io); CHECK(io.writes == 0); /* wait for reliable server mode */
        r.LevelInit(false, 1, io); CHECK(io.Value() == 20.0f); CHECK(r.owned());
        r.SetEnabled(false, io); CHECK(io.raw == initial[i]); CHECK(!r.owned());
    }
    Limit near("2"); sgt::ReconnectController r; r.SetEnabled(true, near); r.LevelInit(false,1,near);
    near.User(20.0005f); r.ObserveExternal(near.Value()); r.SetEnabled(false, near);
    CHECK(near.Value() == 20.0005f); CHECK(r.user_changed()); CHECK(near.writes == 1);
    Limit back("2"); sgt::ReconnectController b; b.SetEnabled(true, back); b.LevelInit(false,1,back);
    back.User(4); b.ObserveExternal(back.Value()); back.User(20); b.ObserveExternal(back.Value());
    b.Shutdown(back); CHECK(back.Value() == 20); CHECK(back.writes == 1); CHECK(b.user_changed());
    b.SetEnabled(false,back); b.SetEnabled(true,back); back.User(2); b.LevelInit(false,1,back);
    CHECK(b.owned()); CHECK(back.Value() == 20);
    b.LevelInit(true,1,back); CHECK(back.Value() == 2); CHECK(!b.owned());
    Limit high("25.5"); sgt::ReconnectController h; h.SetEnabled(true,high); h.LevelInit(false,1,high);
    CHECK(high.writes == 0); CHECK(!h.owned()); CHECK(h.Refresh(high).flags & SGT_FEATURE_APPLIED);
    h.LevelInit(false,2,high); CHECK(!(h.Refresh(high).flags & SGT_FEATURE_APPLIED));
    Limit mp("2"); sgt::ReconnectController m; m.SetEnabled(true,mp); m.LevelInit(false,2,mp);
    CHECK(mp.writes == 0); m.LevelInit(true,1,mp); CHECK(mp.writes == 0);
}
static void Soundscapes() {
    sgt::SoundscapeController c; SGT_SoundscapeKey k; memset(&k,0,sizeof(k));
    k.size=sizeof(k); k.version=SGT_API_VERSION; k.valid=1; k.file_count=1;
    strcpy_s(k.map_name,"canals01"); k.files[0].size=3; k.files[0].crc32=123;
    CHECK(!c.Keep(SGT_HOST_SERVER,k,true)); CHECK(c.Remember(SGT_HOST_SERVER,k));
    CHECK(c.Keep(SGT_HOST_SERVER,k,true)); CHECK(!c.Keep(SGT_HOST_SERVER,k,false));
    CHECK(!c.Keep(SGT_HOST_CLIENT,k,true)); k.files[0].crc32++;
    CHECK(!c.Keep(SGT_HOST_SERVER,k,true)); k.files[0].crc32--; c.Forget(SGT_HOST_SERVER);
    CHECK(!c.Keep(SGT_HOST_SERVER,k,true)); k.file_count=65; CHECK(!c.Remember(SGT_HOST_SERVER,k));
    k.file_count=1; k.files[0].size=-2; CHECK(!c.Remember(SGT_HOST_SERVER,k));
    k.files[0].size=0; memset(k.map_name,'x',sizeof(k.map_name)); CHECK(!c.Remember(SGT_HOST_SERVER,k));
}
int main() { Mirrors(); Reconnect(); Soundscapes(); printf("controller checks %d, failures %d\n", checks, failures); return failures ? EXIT_FAILURE : EXIT_SUCCESS; }
