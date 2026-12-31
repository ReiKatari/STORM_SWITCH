# STORM SWITCH 21.0.1

> 💡 **Релиз 21.0.1** - *Полная переработка и выравнивание внешних и внутренних иконок: симметричная иконка приложения PBR 3D, безопасные адаптивные и круглые иконки Android, 24 перерисованных SVG и 8 полноценных объёмных 3D-наборов STORM PRISM 5.0.0 на ПК и Android.*

---

### 🚀 Ключевые изменения и улучшения
- 🌟 **Новая симметричная иконка приложения PBR 3D**: перегенерирован мастер `pbr_miniature_3d` (`860x860` по центру `1024x1024`, нулевое отклонение `|W-H|=0`, `|L-R|=0`, `|T-B|=0`, 4 одинаковых винта, ровная металлическая фаска по всему периметру, чистые тёмные сатиновые кнопки без перекоса) и пересобран 7-слойный `AppIcon.ico` (`16-256 px`).
- 🌟 **Исправлены адаптивные и круглые иконки Android**: для `ic_launcher_foreground.png` создан отдельный чистый символ консоли без внешней рамки и винтов (выровнен в безопасной зоне `66dp`), а для `ic_launcher_round.png` - круглый металлический диск с ровной фаской без обрезанных винтов.
- 🌟 **8 полноценных объёмных 3D-наборов `StormPrismIcons` на ПК и Android**: `storm_icons.cpp` и `StormIconPackEngine.kt` (`StormPrismIconDrawable`) переведены с плоской перекраски на настоящий рендер всех 8 объёмных 3D-оболочек `STORM PRISM 5.0.0` (`prism_crystal_3d`, `isometric_diorama_3d`, `candy_lacquer_studio`, `stained_glass_facets`, `cyber_hologram_tube`, `tactile_clay_soft3d`, `horology_microgear`, `obsidian_plasma_core`) со строго квадратным центрированием и без вложенных рамок при живом переключении.
- 🌟 **Перерисованы 24 иконки SVG на ПК**: выровнены по строгой симметричной сетке `24x24` иконки `mouse_cursor`, `vulkan`, `customize_gear`, `trash_delete`, `cloud_sync`, `fps_meter`, `refresh`, `cat_general`, `cat_graphics`, `cat_controls`, `cat_debug`, `tab_amiibo`, `sec_addons`, `antialiasing`, `gamepad`, `mods`, `cheats`, `network_online`, `network_offline`, `upscale_filter`, `resolution_scale`, `gpu_accuracy`, `docked`, `handheld`.

<details>

<summary><b>📋 Полный список изменений (нажмите, чтобы развернуть)</b></summary>

- 🔹 **Оптимизация кэша и контраста**: добавлен флаг `is_light` в ключ `QPixmapCache` в `storm_icons.cpp`, добавлен `#fda4af -> #be123c` в `kDayIconMap` для `clear_close.svg`, добавлен тёмный медальон для `isometric_diorama_3d` на ПК и Android для контраста на светлых темах.
- 🔹 **Установщик и Windows-пакет**: обновлён `AppIcon.ico` и `app_icon.png` в `StormInstaller` и всех ресурсах `Build/dist/`, все 3 Windows-бинарника (`STORM_SWITCH.exe`, `STORM_SWITCH-cli.exe`, `STORM_SWITCH-room.exe`) пересобраны и подписаны как `21.0.1`.
- 🔹 **Проверка STORM TEAM 13**: независимая визуальная проверка `storm_icons.cpp`, 24 SVG, `StormIconPackEngine.kt` и макетов Android/ICO.

</details>

<details>

<summary><b>🌐 English Changelog (click to expand)</b></summary>

- 🔸 **Symmetric PBR 3D App Icon**: regenerated the straight-on `pbr_miniature_3d` master (`860x860` centered on `1024x1024`, exact `|W-H|=0`, `|L-R|=0`, `|T-B|=0`, even 4-sided bevel, 4 uniform screws, clean satin buttons) and rebuilt the 7-layer PNG-compressed `AppIcon.ico` (`16-256 px`).
- 🔸 **Fixed Android Adaptive and Round Icons**: `ic_launcher_foreground.png` now uses a dedicated screw-free console emblem framed cleanly inside the `66dp` safe zone; `ic_launcher_round.png` uses a circular brushed-metal disc with a subtle bevel ring and zero chopped screws.
- 🔸 **True 8 Volumetric 3D `StormPrismIcons` Packs (Desktop and Android)**: upgraded `storm_icons.cpp` and `StormIconPackEngine.kt` (`StormPrismIconDrawable`) from flat tinting to native 8-pack 3D shells (`prism_crystal_3d` through `obsidian_plasma_core`) with strictly square centered bounds, live unwrapping, and frameless chrome bypass.
- 🔸 **24 Redrawn Symmetric Desktop SVGs**: straightened and redrew 24 icons on an exact `24x24` grid (including crisp `mouse_cursor`, `vulkan`, `customize_gear`, `trash_delete`, `cloud_sync`, `fps_meter`, `refresh`, category icons, and status pills).
- 🔸 **Cache and Light-Theme Contrast Fixes**: added `is_light` to the Desktop `QPixmapCache` key, added `#fda4af` to `kDayIconMap`, and added a contrast medallion behind Pack 1 (`isometric_diorama_3d`) glyphs on both Desktop and Android.

</details>

<details>

<summary><b>📦 Файлы и вложения к релизу (нажмите, чтобы развернуть)</b></summary>

- 📁 **Прикреплённые файлы**: Исполняемые файлы, инсталлятор, архивы Windows и три APK (Mainline, Legacy, SDK27) доступны в секции **Assets** ниже.
- 🛡️ **Контроль целостности**: Все бинарные файлы собраны из официального исходного кода, подписаны и проверены перед публикацией (`SHA256SUMS.txt`).
- 💻 **Установка**: Скачайте соответствующий архив, инсталлятор или APK из списка Assets и следуйте стандартным инструкциям.

</details>
