<div align="center">

# ⚡ <a href="https://github.com/prolert/sourceoptimizetool">SourceOptimizeTool</a> 🛠️

**Faster saves and loads for Ghosting Mod: Renewed, and a profiler for freezes.**

A plugin for [Ghosting Mod: Renewed](https://github.com/prolert/Ghosting-Mod-Renewed), Windows x86 and Linux.

<sub>Русский: [README.ru.md](README.ru.md)</sub>

</div>

> [!IMPORTANT]
> You do not need to build or install this yourself. The plugin ships inside the official Ghosting Mod: Renewed builds, and the game loads it at startup.

> [!WARNING]
>
> ### SUPPORTED ENGINE ONLY
> The engine patches are applied only when the engine file matches a build the plugin knows. On any other engine the game takes its original path, and the plugin changes nothing.


The plugin was made for Ghosting Mod: Renewed. Half-Life 2 itself and its older builds are planned.

| Game | Engine | Supported |
|---|---|:---:|
| Ghosting Mod: Renewed (Windows, Linux) | Source SDK 2013 | ✅ |
| Half-Life 2 (Steam, latest) | Source SDK 2013 / SteamPipe | ❌ planned |
| Half-Life 2 New Engine (5135) | Source 2007 / Orange Box | ❌ planned |
| Half-Life 2 Old Engine (4104, 3420, 2707) | Source 2006 | ❌ planned |

## ℹ️What the plugin does

- **Faster loads** - less waiting on a save load and on a level change. The picture of the game does not change
- **Caches** - materials, soundscapes, ambient lighting and lightmaps are reused between loads instead of being built again
- **Freeze profiler** - writes what the game was doing during a freeze into a text report
- **Safe by design** - before every write the plugin compares the engine code with the file on disk. If they differ, nothing is patched

Texture and shadow quality, the FPS cap, physics, `host_timescale` and the tickrate are never changed.

## ⚙️Installation

1. Install [Ghosting Mod: Renewed](https://github.com/prolert/Ghosting-Mod-Renewed#️installation). The plugin is already in it
    * Windows: `ghostingmod/bin/sourceoptimizetool.dll`
    * Linux: `sourceoptimizetool.so` in the `bin` folder of the game

2. Start the game. It loads the plugin and runs `cfg/sourceoptimizetool_autoload.cfg` once

3. After an update restart the game: a loaded plugin is not replaced on the fly

## 🗒️Commands

### Main switch

- **`gh_optimize_all 0`** - remember the current settings and turn the optimizations off
- **`gh_optimize_all 1`** - bring the remembered settings back
- **`exec sourceoptimizetool_fast.cfg`** - apply the fast profile again
- **`gh_optimize_reset`** - factory settings of the plugin (not the same as the fast profile)

### Fast profile

| Command | What it does |
|---|---|
| `gh_optimize_load 1` | removes the delays the engine adds while loading |
| `gh_optimize_materials 1` | reuses material snapshots |
| `gh_optimize_saveloadfreeze 1` | lifts the local connection limit for frequent loads |
| `gh_optimize_soundscapes 1` | server cache of parsed soundscapes |
| `gh_optimize_cl_soundscapes 1` | client cache of soundscapes |
| `gh_optimize_ambient 1` | guarded cache of ambient lighting |
| `gh_optimize_lightmaps 1` | bounded CPU cache of lightmaps |
| `gh_optimize_draw 1` | draw policy during a restore |
| `gh_optimize_restore_memory 1` | memory cleanup during a restore |
| `gh_optimize_viewmodel_restore 1` | fixes the viewmodel state after a restore |
| `gh_optimize_shader_reset 0` | extra shader reset, off by default |

A setting you turned off stays off after a restart, in `autoexec.cfg` too. The optimizations are not applied on the menu background maps.

### Freeze profiler

- **`gh_optimize_trace 1`** - record events and delays; `2` is the detailed level and can cost performance; `0` stops and writes the file
- **`gh_optimize_trace_start 50 1`** - start with a threshold in ms (5..10000) and a level (1 or 2)
- **`gh_optimize_trace_stop`** - stop; wait for the message that the file is written
- **`gh_optimize_trace_mark <text>`** - put your own mark into the report
- **`gh_optimize_profile 0/1/2`** - load logs in the console: off, normal, detailed

The report is saved to `ghostingmod/diagnostics/sourceoptimizetool/sgt-trace-*.txt`.

## 🛠️Building

### Windows

You need **Visual Studio 2013** with the x86 tools and the [Ghosting Mod: Renewed](https://github.com/prolert/Ghosting-Mod-Renewed) source tree (`sp/src`) with the Source SDK 2013 headers and libraries.

```bat
set "SGT_SDK=C:\path\to\Ghosting-Mod-Renewed\sp\src"
build.cmd
build.cmd test
```

The result is `out/sourceoptimizetool.dll`. Set `SGT_VCVARS` if Visual Studio is not in its default folder.

### Linux

You need 32-bit GCC (`gcc -m32`) and Ghosting-Mod-Renewed cloned next to this repository.

```bash
./build_linux.sh
```

`SGT_SDK`, `SGT_MATH_COMPAT` and `SGT_ENGINE_BIN` override the default paths. The pure tests run before the build.

## ☑️Common questions and problems

### Is it allowed in runs?

- Yes. It is part of the official build, and the game loads it by itself

### The optimizations do nothing

- Your engine build is not one the plugin supports, so it stays out of the way
- Check `gh_optimize_all`: `0` turns everything off

### The game freezes

- Run `gh_optimize_trace_start 50 1`, reproduce the freeze, then `gh_optimize_trace_stop`
- Attach the `sgt-trace-*.txt` report to an [issue](https://github.com/prolert/sourceoptimizetool/issues)

### What is `launcher/injector.cpp`?

- A development tool: it starts the game you point it at, or attaches to a process you name, and loads the DLL into it. The game does not need it: it loads the plugin itself. It is not part of any release

### I did not find my problem

- Open an issue [here](https://github.com/prolert/sourceoptimizetool/issues) or ask in [Discord](https://discord.com/invite/8Np6brWBuz)

## 🗒️Contributing

Fixes and improvements are welcome. Read [CONTRIBUTING.md](CONTRIBUTING.md) first. Security problems go through [SECURITY.md](SECURITY.md), not a public issue.

## ⚖️License

The code of this repository is under the [MIT License](LICENSE). It is built against the Valve Source SDK 2013, which is not included here and has its own license (Source 1 SDK License).

Half-Life, Half-Life 2, Steam and Source are trademarks of Valve Corporation. This is an independent community project, not affiliated with or endorsed by Valve.

## 🩷Thanks to the contributors

[![Contributors](https://contrib.rocks/image?repo=prolert/sourceoptimizetool)](https://github.com/prolert/sourceoptimizetool/graphs/contributors)

- **Prolert**: the plugin
- **Kanoyo**: the Linux port
