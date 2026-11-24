# SourceOptimizeTool

Плагин Ghosting Mod: Renewed для Windows x86. Он ускоряет сейвлоуды и собирает
диагностику фризов. Для работы нужен клиент Ghosting Mod с поддержкой ABI SGT.
Клиент штатно загружает DLL при старте игры.

Запись нативных демок (сегменты, часы записи, GHRD) теперь живёт в самой игре,
в client.dll (`gh_demo_provider.cpp`, `gh_demo_clock.cpp`); плагин её больше не
содержит и не экспортирует `SGT_GetDemoApi`. Прежний код и документы о демках
остались в истории git (коммит a38d812).

До этого изменения снимок соответствовал коду плагина из Ghosting HL1 Movement v4.3
(SHA-256 DLL из релиза — `00b2b91b43289c36857013bb58aa6a24f8a4c4b2ca988c8a30b9ec2164873d29`).

[Список команд](docs/COMMANDS_RU.txt) и [описание интеграции](README_CURRENT_RU.md)
содержат сведения о сборках на 31 октября 2026 года.

## Сборка

Нужны Visual Studio 2013 с инструментами x86 и совместимое дерево исходников
Ghosting Mod `sp/src` с заголовками и библиотеками Source SDK 2013. Задай
`SGT_SDK` и, если Visual Studio установлена в другой каталог, `SGT_VCVARS`.
Из каталога плагина запусти `build.cmd`.

```bat
set "SGT_SDK=C:\path\to\ghosting-mod\sp\src"
build.cmd
```

Результат находится в `out/sourceoptimizetool.dll`. Для прогона основных тестов
запусти `build.cmd test`. Свежая компоновка может дать другой SHA-256 DLL
из-за отладочных метаданных.

Готовая клиентская установка использует DLL в `ghostingmod/bin` и соответствующие
`sourceoptimizetool_*.cfg` в `ghostingmod/cfg`.
