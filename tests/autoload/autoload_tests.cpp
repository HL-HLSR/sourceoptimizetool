#include "../../include/sgt_autoload_policy.h"
#include <stdio.h>
#include <string.h>
#include <wchar.h>
using namespace sgt::autoload;
static int checks = 0, failed = 0;
static void Check(bool ok, const char* label) {
    ++checks;
    if (!ok) { ++failed; printf("FAIL: %s\n", label); }
}
static Inputs Ready() {
    Inputs in;
    in.filePresent = in.clientReady = in.serverReady = in.sameOwnerThread = true;
    return in;
}
static void PolicyTests() {
    {
        Policy p; Inputs in = Ready();
        Check(p.Step(in) == kQueuePluginLoad, "ready queues plugin once");
        Check(p.GetState() == kQueuedAwaitingAttach, "queued state visible");
        in.timeMs = 1;
        Check(p.Step(in) == kNoAction, "pending load never retried");
        in.providerAttached = true;
        Check(p.Step(in) == kExecAutoloadConfig, "own queued provider runs config");
        Check(p.GetState() == kComplete, "complete state");
        Check(p.Step(in) == kNoAction, "duplicate attach does not exec twice");
        in.providerAttached = false;
        Check(p.Step(in) == kNoAction, "detach does not reload");
    }
    {
        Policy p; Inputs in = Ready(); in.providerAttached = true;
        Check(p.Step(in) == kNoAction, "manual provider suppresses plugin and config");
        Check(p.GetState() == kManualProvider, "manual provider state");
        in.providerAttached = false;
        Check(p.Step(in) == kNoAction, "manual detach does not arm autoload");
    }
    {
        Policy p; Inputs in = Ready(); in.enabled = false;
        Check(p.Step(in) == kNoAction && p.GetState() == kDisabled, "disabled safe");
        in.enabled = true;
        Check(p.Step(in) == kNoAction, "disabled startup remains terminal");
    }
    {
        Policy p; Inputs in = Ready(); in.filePresent = false;
        Check(p.Step(in) == kNoAction && p.GetState() == kMissingFile, "missing file safe");
        in.filePresent = true;
        Check(p.Step(in) == kNoAction, "missing startup remains terminal");
    }
    {
        Policy p; Inputs in = Ready(); in.knownForeignCanonical = true;
        Check(p.Step(in) == kNoAction && p.GetState() == kForeignCanonical,
            "known foreign provider blocks plugin");
    }
    for (int gate = 0; gate != 3; ++gate) {
        Policy p; Inputs in = Ready();
        if (gate == 0) in.clientReady = false;
        if (gate == 1) in.serverReady = false;
        if (gate == 2) in.sameOwnerThread = false;
        Check(p.Step(in) == kNoAction && p.GetState() == kWaitingReady,
            "each readiness gate prevents load");
        in = Ready(); in.timeMs = 20;
        Check(p.Step(in) == kQueuePluginLoad, "readiness can become available");
    }
    {
        Policy p(100); Inputs in = Ready(); in.serverReady = false; in.timeMs = 40;
        Check(p.Step(in) == kNoAction, "timeout begins at first observation");
        in.timeMs = 139;
        Check(p.Step(in) == kNoAction && p.GetState() == kWaitingReady,
            "wait below timeout");
        in.timeMs = 140; in.serverReady = true;
        Check(p.Step(in) == kNoAction && p.GetState() == kTimedOut,
            "readiness deadline inclusive and terminal");
        in.timeMs = 141;
        Check(p.Step(in) == kNoAction, "late readiness never retries");
    }
    {
        Policy p(100); Inputs in = Ready();
        Check(p.Step(in) == kQueuePluginLoad, "pending deadline setup");
        in.timeMs = 100; in.providerAttached = true;
        Check(p.Step(in) == kNoAction && p.GetState() == kTimedOut,
            "pending attachment timeout cannot execute config");
    }
    {
        Policy p(0); Inputs in = Ready();
        Check(p.Step(in) == kNoAction && p.GetState() == kTimedOut,
            "zero timeout immediately expires");
    }
    {
        Policy p(100); Inputs in = Ready(); in.serverReady = false; in.timeMs = 100;
        p.Step(in); in.timeMs = 90; in.serverReady = true;
        Check(p.Step(in) == kNoAction && p.GetState() == kTimedOut,
            "clock regression fails safe");
    }
    {
        Policy p; Inputs in = Ready(); in.serverReady = false; in.gameActive = true;
        Check(p.Step(in) == kNoAction && p.GetState() == kWaitingReadyInGame,
            "direct map pending state labeled");
        in.gameActive = false; in.serverReady = true;
        Check(p.Step(in) == kQueuePluginLoad && p.WasLateStart(),
            "seen active game retained as late start");
        Check(p.GetState() == kQueuedLateAwaitingAttach, "late queued state labeled");
        in.providerAttached = true;
        Check(p.Step(in) == kExecAutoloadConfig && p.GetState() == kCompleteLate,
            "late config completion labeled without native guard decision");
    }
    {
        Policy p; Inputs in = Ready(); p.Step(in); in.enabled = false;
        in.providerAttached = true;
        Check(p.Step(in) == kNoAction && p.GetState() == kDisabled,
            "disable during pending suppresses config");
    }
    {
        Policy p; Inputs in = Ready(); p.Step(in); in.knownForeignCanonical = true;
        in.providerAttached = true;
        Check(p.Step(in) == kNoAction && p.GetState() == kForeignCanonical,
            "foreign conflict while pending suppresses config");
    }
    {
        Policy p; Inputs in = Ready(); p.Step(in); in.sameOwnerThread = false;
        in.providerAttached = true;
        Check(p.Step(in) == kNoAction, "config also waits for owner readiness");
        in.sameOwnerThread = true;
        Check(p.Step(in) == kExecAutoloadConfig, "config after restored owner readiness");
    }
    {
        Policy p; Inputs in = Ready(); in.serverReady = false; p.Step(in);
        in.providerAttached = true;
        Check(p.Step(in) == kNoAction && p.GetState() == kManualProvider,
            "manual attachment while waiting suppresses later auto config");
    }
    {
        Policy p; Inputs in = Ready(); p.Step(in); in.filePresent = false;
        in.providerAttached = true;
        Check(p.Step(in) == kNoAction && p.GetState() == kMissingFile,
            "missing pending file suppresses config");
    }
    {
        Policy p; Inputs in = Ready(); unsigned loads = 0, configs = 0;
        for (unsigned frame = 0; frame != 20000; ++frame) {
            in.timeMs = frame;
            Action action = p.Step(in);
            if (action == kQueuePluginLoad) ++loads;
            if (action == kExecAutoloadConfig) ++configs;
        }
        Check(loads == 1 && configs == 0 && p.GetState() == kTimedOut,
            "twenty thousand pending frames load once then expire");
    }
    {
        Policy p(100); Inputs in = Ready(); in.timeMs = UINT64_MAX - 100;
        Check(p.Step(in) == kQueuePluginLoad, "large monotonic time queues safely");
        in.timeMs = UINT64_MAX; in.providerAttached = true;
        Check(p.Step(in) == kNoAction && p.GetState() == kTimedOut,
            "large clock deadline avoids addition overflow");
    }
    {
        Policy p; Inputs in = Ready(); p.Step(in); in.gameActive = true;
        Check(p.Step(in) == kNoAction && p.WasLateStart() &&
            p.GetState() == kQueuedLateAwaitingAttach,
            "game becomes active before attachment labeled late");
    }
}
static void PathTests() {
    char out[512];
    const wchar_t normal[] = L"C:\\Games With Spaces\\ghostingmod\\bin\\sourceghostingtool.dll";
    Check(BuildPluginLoadCommand(normal, sizeof(normal)/sizeof(normal[0]), out, sizeof(out)),
        "absolute path with spaces accepted");
    Check(strcmp(out, "plugin_load \"C:\\Games With Spaces\\ghostingmod\\bin\\sourceghostingtool.dll\"") == 0,
        "literal bounded quoted command");
    const wchar_t moved[] = L"D:\\Portable\\bin\\sourceghostingtool.dll";
    Check(BuildPluginLoadCommand(moved, sizeof(moved)/sizeof(moved[0]), out, sizeof(out)) &&
        strcmp(out, "plugin_load \"D:\\Portable\\bin\\sourceghostingtool.dll\"") == 0,
        "relocated local path has no development root");
    const wchar_t unicode[] = L"C:\\\x00e4\x4e2d\xd83d\xde00\\sourceghostingtool.dll";
    Check(BuildPluginLoadCommand(unicode, sizeof(unicode)/sizeof(unicode[0]), out, sizeof(out)) &&
        strcmp(out, "plugin_load \"C:\\\xc3\xa4\xe4\xb8\xad\xf0\x9f\x98\x80\\sourceghostingtool.dll\"") == 0,
        "UTF16 BMP and surrogate pair convert to UTF8");
    const wchar_t small[] = L"C:\\x.dll";
    char exact[23]; char shortOut[22];
    Check(BuildPluginLoadCommand(small, sizeof(small)/sizeof(small[0]), exact, sizeof(exact)) &&
        strcmp(exact, "plugin_load \"C:\\x.dll\"") == 0, "exact capacity includes NUL");
    memset(shortOut, 'x', sizeof(shortOut));
    Check(!BuildPluginLoadCommand(small, sizeof(small)/sizeof(small[0]), shortOut, sizeof(shortOut)) &&
        shortOut[0] == 0, "one-byte short output rejects and clears");
    const wchar_t* rejected[] = { L"", L"relative.dll", L"C:relative.dll", L"\\rooted.dll",
        L"\\\\server\\share\\x.dll", L"\\\\?\\C:\\x.dll", L"C:\\..\\x.dll", L"C:\\.\\x.dll",
        L"C:\\a\\..\\x.dll", L"C:\\x\".dll", L"C:\\x;quit.dll", L"C:\\x\r.dll",
        L"C:\\x\n.dll", L"C:\\x\t.dll", L"C:\\x.dll:stream", L"C:\\x?.dll", L"C:\\x*.dll",
        L"C:\\x|.dll", L"C:\\x<.dll", L"C:\\x>.dll", L"C:\\trailing \\x.dll",
        L"C:\\trailing.\\x.dll", L"C:\\double\\\\x.dll", L"C:\\", L"C:\\x.dll\\",
        L"C:\\bad\xd800.dll", L"C:\\bad\xdc00.dll" };
    for (size_t i = 0; i != sizeof(rejected)/sizeof(rejected[0]); ++i) {
        strcpy_s(out, "stale");
        Check(!BuildPluginLoadCommand(rejected[i], wcslen(rejected[i])+1, out, sizeof(out)) && out[0] == 0,
            "unsafe or ambiguous path rejected with cleared output");
    }
    wchar_t unterminated[] = { L'C', L':', L'\\', L'x' };
    Check(!BuildPluginLoadCommand(unterminated, 4, out, sizeof(out)), "bounded unterminated input rejected");
    Check(!BuildPluginLoadCommand(small, 0, out, sizeof(out)), "zero input bound rejected");
    Check(!BuildPluginLoadCommand(NULL, 10, out, sizeof(out)), "null input rejected");
    Check(!BuildPluginLoadCommand(small, sizeof(small)/sizeof(small[0]), NULL, 10), "null output rejected");
    Check(!BuildPluginLoadCommand(small, sizeof(small)/sizeof(small[0]), out, 0), "zero output rejected");
    const wchar_t forward[] = L"C:/folder/x.dll";
    Check(BuildPluginLoadCommand(forward, sizeof(forward)/sizeof(forward[0]), out, sizeof(out)) &&
        strcmp(out, "plugin_load \"C:/folder/x.dll\"") == 0, "drive absolute forward separators accepted");
    struct GuardedOutput { char before[8]; char value[23]; char after[8]; } guarded;
    memset(&guarded, 0x5a, sizeof(guarded));
    Check(BuildPluginLoadCommand(small, sizeof(small)/sizeof(small[0]), guarded.value,
        sizeof(guarded.value)), "exact guarded output succeeds");
    bool guardsIntact = true;
    for (size_t j = 0; j != sizeof(guarded.before); ++j)
        guardsIntact = guardsIntact && guarded.before[j] == 0x5a && guarded.after[j] == 0x5a;
    Check(guardsIntact, "successful output leaves canaries intact");
    wchar_t maximum[32768];
    for (size_t j = 0; j != sizeof(maximum)/sizeof(maximum[0]); ++j) maximum[j] = L'x';
    maximum[0] = L'C'; maximum[1] = L':'; maximum[2] = L'\\';
    Check(!BuildPluginLoadCommand(maximum, 32768, out, sizeof(out)), "maximum unterminated input rejects");
    maximum[32767] = 0;
    Check(!BuildPluginLoadCommand(maximum, 32768, out, sizeof(out)) && out[0] == 0,
        "long valid path cannot overflow small output");
    const wchar_t* devices[] = { L"C:\\NUL.dll", L"C:\\con\\x.dll", L"C:\\COM1.dll",
        L"C:\\prn.txt", L"C:\\aux", L"C:\\lpt9\\x.dll" };
    for (size_t j = 0; j != sizeof(devices)/sizeof(devices[0]); ++j)
        Check(!BuildPluginLoadCommand(devices[j], wcslen(devices[j])+1, out, sizeof(out)),
            "DOS reserved device path rejected");
}
int main() {
    PolicyTests(); PathTests();
    printf("autoload policy: %d checks, %d failures\n", checks, failed);
    return failed ? 1 : 0;
}
