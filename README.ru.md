<div align="center">

# ⚡ <a href="https://github.com/HL-HLSR/sourceoptimizetool">SourceOptimizeTool</a> 🛠️

**Быстрые сохранения и загрузки для Ghosting Mod: Renewed и профилировщик фризов.**

Плагин для [Ghosting Mod: Renewed](https://github.com/HL-HLSR/Ghosting-Mod-Renewed), Windows x86 и Linux.

<sub>English: [README.md](README.md)</sub>

</div>

> [!IMPORTANT]
> Собирать и ставить плагин самому не нужно. Он входит в официальные сборки Ghosting Mod: Renewed, и игра загружает его при запуске.

> [!WARNING]
>
> ### ТОЛЬКО ПОДДЕРЖИВАЕМЫЙ ДВИЖОК
> Патчи движка ставятся, только если файл движка совпадает со сборкой, которую плагин знает. На любом другом движке игра идёт своим обычным путём, и плагин ничего не меняет.


Плагин сделан под Ghosting Mod: Renewed. Сама Half-Life 2 и её старые сборки в планах.

| Игра | Движок | Поддержка |
|---|---|:---:|
| Ghosting Mod: Renewed (Windows, Linux) | Source SDK 2013 | ✅ |
| Half-Life 2 (Steam, последняя) | Source SDK 2013 / SteamPipe | ❌ в планах |
| Half-Life 2 New Engine (5135) | Source 2007 / Orange Box | ❌ в планах |
| Half-Life 2 Old Engine (4104, 3420, 2707) | Source 2006 | ❌ в планах |

## ℹ️Что делает плагин

- **Быстрые загрузки** - меньше ждать при загрузке сейва и при смене уровня. Картинка игры не меняется
- **Кэши** - материалы, soundscapes, фоновое освещение и lightmaps берутся из кэша, а не строятся заново при каждой загрузке
- **Профилировщик фризов** - пишет в текстовый отчёт, чем игра была занята во время фриза
- **Осторожность** - перед каждой записью плагин сверяет код движка с файлом на диске. Если они расходятся, ничего не патчится

Качество текстур и теней, ограничение FPS, физика, `host_timescale` и tickrate не меняются никогда.

## ⚙️Установка

1. Установи [Ghosting Mod: Renewed](https://github.com/HL-HLSR/Ghosting-Mod-Renewed/blob/renewed/README.ru.md). Плагин уже внутри
    * Windows: `ghostingmod/bin/sourceoptimizetool.dll`
    * Linux: `sourceoptimizetool.so` в папке `bin` игры

2. Запусти игру. Она загрузит плагин и один раз выполнит `cfg/sourceoptimizetool_autoload.cfg`

3. После обновления перезапусти игру: загруженный плагин на лету не заменяется

## 🗒️Команды

### Общий выключатель

- **`gh_optimize_all 0`** - запомнить текущие настройки и выключить оптимизации
- **`gh_optimize_all 1`** - вернуть запомненные настройки
- **`exec sourceoptimizetool_fast.cfg`** - заново применить быстрый профиль
- **`gh_optimize_reset`** - заводские настройки плагина (это не быстрый профиль)

### Быстрый профиль

| Команда | Что делает |
|---|---|
| `gh_optimize_load 1` | убирает задержки, которые движок добавляет при загрузке |
| `gh_optimize_materials 1` | повторно использует снимки материалов |
| `gh_optimize_saveloadfreeze 1` | снимает локальный лимит подключений при частых загрузках |
| `gh_optimize_soundscapes 1` | серверный кэш разобранных soundscapes |
| `gh_optimize_cl_soundscapes 1` | клиентский кэш soundscapes |
| `gh_optimize_ambient 1` | защищённый кэш фонового освещения |
| `gh_optimize_lightmaps 1` | ограниченный кэш lightmaps на процессоре |
| `gh_optimize_draw 1` | политика отрисовки при восстановлении сейва |
| `gh_optimize_restore_memory 1` | очистка памяти при восстановлении сейва |
| `gh_optimize_viewmodel_restore 1` | чинит состояние оружия в руках после загрузки |
| `gh_optimize_shader_reset 0` | дополнительный сброс шейдеров, по умолчанию выключен |

Настройка, которую ты выключил, остаётся выключенной после перезапуска, в том числе в `autoexec.cfg`. На фоновых картах меню оптимизации не применяются.

### Профилировщик фризов

- **`gh_optimize_trace 1`** - запись событий и задержек; `2` - подробный уровень, может стоить производительности; `0` останавливает и пишет файл
- **`gh_optimize_trace_start 50 1`** - старт с порогом в мс (5..10000) и уровнем (1 или 2)
- **`gh_optimize_trace_stop`** - остановить; дождись сообщения, что файл записан
- **`gh_optimize_trace_mark <текст>`** - своя пометка в отчёте
- **`gh_optimize_profile 0/1/2`** - логи загрузки в консоли: выкл, обычные, подробные

Отчёт сохраняется в `ghostingmod/diagnostics/sourceoptimizetool/sgt-trace-*.txt`.

## 🛠️Сборка

### Windows

Нужны **Visual Studio 2013** с инструментами x86 и дерево исходников [Ghosting Mod: Renewed](https://github.com/HL-HLSR/Ghosting-Mod-Renewed) (`sp/src`) с заголовками и библиотеками Source SDK 2013.

```bat
set "SGT_SDK=C:\path\to\Ghosting-Mod-Renewed\sp\src"
build.cmd
build.cmd test
```

Результат - `out/sourceoptimizetool.dll`. Если Visual Studio стоит не в папке по умолчанию, задай `SGT_VCVARS`.

### Linux

Нужны 32-битный GCC (`gcc -m32`) и Ghosting-Mod-Renewed, склонированный рядом с этим репозиторием.

```bash
./build_linux.sh
```

`SGT_SDK`, `SGT_MATH_COMPAT` и `SGT_ENGINE_BIN` меняют пути по умолчанию. Перед сборкой запускаются чистые тесты.

## ☑️Частые вопросы и проблемы

### Можно ли с ним бегать раны?

- Да. Он входит в официальную сборку, и игра загружает его сама

### Оптимизации ничего не дают

- Твоя сборка движка не из тех, что плагин поддерживает, поэтому он не вмешивается
- Проверь `gh_optimize_all`: `0` выключает всё

### Игра фризит

- Выполни `gh_optimize_trace_start 50 1`, повтори фриз, потом `gh_optimize_trace_stop`
- Приложи отчёт `sgt-trace-*.txt` к [issue](https://github.com/HL-HLSR/sourceoptimizetool/issues)

### Что такое `launcher/injector.cpp`?

- Инструмент для разработки: запускает указанную тобой игру или подключается к процессу, который ты назвал, и загружает в него DLL. Игре он не нужен, она загружает плагин сама. В релизы он не входит

### Не нашёл свою проблему

- Создай issue [тут](https://github.com/HL-HLSR/sourceoptimizetool/issues) или спроси в [Discord](https://discord.com/invite/8Np6brWBuz)

## 🗒️Как помочь

Исправления и улучшения приветствуются. Сначала прочитай [CONTRIBUTING.md](CONTRIBUTING.md). О проблемах безопасности пиши по [SECURITY.md](SECURITY.md), а не в открытый issue.

## ⚖️Лицензия

Код этого репозитория распространяется по [лицензии MIT](LICENSE). Он собирается с Valve Source SDK 2013, которого здесь нет и у которого своя лицензия (Source 1 SDK License).

Half-Life, Half-Life 2, Steam и Source - товарные знаки Valve Corporation. Это независимый проект сообщества, он не связан с Valve и не одобрен ею.

## 🩷Благодарность участникам проекта

[![Contributors](https://contrib.rocks/image?repo=HL-HLSR/sourceoptimizetool)](https://github.com/HL-HLSR/sourceoptimizetool/graphs/contributors)

- **Prolert**: плагин
- **Kanoyo**: порт на Linux
