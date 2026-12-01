#pragma once
#include <string.h>
#ifndef _WIN32
#include <strings.h>
#endif
namespace sgt {
class LevelMode {
public:
    LevelMode():background_(true) {}
    bool Background() const { return background_; }
    bool BeforeCommand(const char* name) {
        if(!name)return false;
#ifdef _WIN32
        const bool bg=!_stricmp(name,"map_background")||!_stricmp(name,"startupmenu")||!_stricmp(name,"disconnect")||!_stricmp(name,"quit")||!_stricmp(name,"exit");
#else
        const bool bg=!strcasecmp(name,"map_background")||!strcasecmp(name,"startupmenu")||!strcasecmp(name,"disconnect")||!strcasecmp(name,"quit")||!strcasecmp(name,"exit");
#endif
        // A normal map/load command may fail before a level is created. Only
        // the typed server LevelInit background argument enables game scope.
        if(!bg)return false;
        const bool changed=!background_;background_=true;return changed;
    }
    void Activated(bool b) { background_=b; }
    void Observe(bool b) { background_=b; }
private: bool background_;
};
}
