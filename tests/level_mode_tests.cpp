#include "../src/level_mode.h"
#include <assert.h>
#include <stdio.h>
int main() {
    sgt::LevelMode m;assert(m.Background()); // fail closed before first level
    m.BeforeCommand("map_background");m.Activated(true);assert(m.Background());
    m.BeforeCommand("load");assert(m.Background());m.Observe(true);assert(m.Background()); // failed command cannot enable effects in the old background
    m.Activated(false);m.Observe(false);assert(!m.Background());
    m.BeforeCommand("map_background");assert(m.Background());
    m.BeforeCommand("map");m.Activated(true);assert(m.Background()); // actual load mode overrides command guess
    m.BeforeCommand("load");m.Activated(false);m.BeforeCommand("disconnect");assert(m.Background());
    m.BeforeCommand("map");m.Activated(false);m.BeforeCommand("quit");assert(m.Background());
    m.BeforeCommand("load");m.Activated(false);m.BeforeCommand("setpause");assert(!m.Background());
    m.Activated(true);m.BeforeCommand("map");m.Observe(true);assert(m.Background());
    puts("background policy GREEN");
}
