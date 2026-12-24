# Ядра

Сами приставки эмулируют готовые ядра libretro. Их исходники берутся с GitHub на точно указанных
коммитах (`cores/cores.tsv`) и собираются без изменений скриптом `cores/build.sh`. Лицензия MIT
этого репозитория на них **не** распространяется, у каждого ядра своя:

| Файл | Приставки | Проект | Лицензия |
|---|---|---|---|
| fceumm | Dendy / NES, Famicom Disk System | libretro/libretro-fceumm | GPLv2 |
| picodrive | SG-1000, Master System, Game Gear, Mega Drive, Mega-CD, 32X, Pico | libretro/picodrive | своя, **только некоммерческое** распространение |
| snes9x2005 | Super Nintendo | libretro/snes9x2005 | Snes9x, **только некоммерческое** использование |
| gambatte | Game Boy, Game Boy Color | libretro/gambatte-libretro | GPLv2 |
| gpsp | Game Boy Advance | libretro/gpsp | GPLv2 |
| pce_fast | PC Engine / TurboGrafx-16, CD | libretro/beetle-pce-fast-libretro | GPLv2 |
| ngp | Neo Geo Pocket (Color) | libretro/beetle-ngp-libretro | GPLv2 |
| wswan | WonderSwan (Color) | libretro/beetle-wswan-libretro | GPLv2 |
| stella2014 | Atari 2600 | libretro/stella2014-libretro | GPLv2 |
| prosystem | Atari 7800 | libretro/prosystem-libretro | GPLv2 |
| handy | Atari Lynx | libretro/libretro-handy | zlib |
| pcsx_rearmed | PlayStation | libretro/pcsx_rearmed | GPLv2 |

В репозитории также лежат `libretro.h` (MIT), miniz (MIT) и шрифт GNU Unifont 16
(GPLv2+ с исключением для встраивания шрифта / SIL OFL 1.1).
