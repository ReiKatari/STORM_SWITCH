# STORM SWITCH 21.0.2

> 💡 **Релиз 21.0.2** - *Математическое 2D-центрирование всех 83 внутренних иконок (погрешность <= 0.50 px), строго симметричные 8 объёмных 3D-оболочек STORM PRISM 5.0.0, чётные размеры иконок и выравнивание кнопок на ПК и Android.*

---

### 🚀 Ключевые изменения и улучшения
- 🌟 **Двухпроходное автоцентрирование всех 83 SVG на ПК**: `storm_icons.cpp` вычисляет точную объединённую рамку каждого значка (с учётом половины толщины обводки) и строго центрирует её по `(12.0, glyph_center_y)` - устранено смещение у `play`, `docked`, `ram_chip`, `refresh`, `search`, `download_arrow`, `customize_gear`, `key_lock`, `volume_low`, `cat_debug`, `frametime`, `folder`, `plus_folder` и `cat_filesystem` (проверено 83/83, макс. ошибка `0.50 px` на `48x48`).
- 🌟 **Строго симметричные 8 объёмных 3D-наборов `STORM PRISM 5.0.0` (ПК и Android)**: убраны перекошенные диагональные полигоны и смещённый блик в `prism_crystal_3d`, выровнены общие центры рамок/медальонов/значков в `isometric_diorama_3d` (`9.8`), `candy_lacquer_studio` (`11.2`), `tactile_clay_soft3d` (`12.0`) и зеркально отсимметрированы грани в `stained_glass_facets`.
- 🌟 **Чётные размеры иконок и симметричные отступы кнопок на ПК**: кнопки разделов в футере переведены в `ToolButtonIconOnly` (`18x18` в `28x28`, убран скрытый индикатор меню `::menu-indicator`), пилюли статуса и сетевая кнопка - на `16x16` (вместо нечётных `15x15`), кнопка настройки футера - `18x18` в `30x30`, иконки списков и вкладок настроек - `20x20`, выровнены горизонтальные отступы кнопок при нажатии (`5px 12px 3px 12px`).
- 🌟 **Сохранение пропорций иконок на Android**: `StormPrismIconDrawable` рассчитывает масштаб значка по `max(intrinsicWidth, intrinsicHeight)` и центрирует его внутри квадратной 3D-оболочки без растягивания; расширен список служебных элементов `isChromeOnlyKey` (`indicator`, `check`, `radio`, `switch`, `thumb`, `divider`, `handle`).

<details>

<summary><b>📋 Полный список изменений (нажмите, чтобы развернуть)</b></summary>

- 🔹 **ПК (`storm_icons.cpp`)**: добавлены `ParsedShape` и `BuildStyle`, оптический сдвиг `+0.45` по X для треугольника `play`, симметричная верхняя дуга блика и центрированный блик `6.5..17.5` в `prism_crystal_3d`, сохранён `kDayIconMap`.
- 🔹 **Интерфейс ПК**: обновлены `main_window_widgets.cpp`, `main_window_widgets_statusbar.cpp`, `multiplayer/state.cpp`, `configure_dialog.cpp`, `configure_per_game.cpp`, `storm_design_engine.cpp`.
- 🔹 **Android (`StormIconPackEngine.kt`)**: симметризация оболочек `prism_crystal_3d`, `candy_lacquer_studio`, `stained_glass_facets`, `tactile_clay_soft3d`, пропорциональное вписывание неквадратных векторных иконок.
- 🔹 **Проверка STORM TEAM 13**: математический контроль центрирования `83/83` и независимая верификация UI/UX.

</details>

<details>

<summary><b>🌐 English Changelog (click to expand)</b></summary>

- 🔸 **Two-Pass Mathematical 2D Centering for All 83 Desktop SVGs**: `storm_icons.cpp` computes the exact union bounding box (including half stroke width) of every icon and centers it on `(12.0, glyph_center_y)`, eliminating off-center drift across `play`, `docked`, `ram_chip`, `refresh`, `search`, `download_arrow`, `customize_gear`, `key_lock`, `volume_low`, `cat_debug`, `frametime`, `folder`, `plus_folder`, and `cat_filesystem` (`83/83` verified, max error `0.50 px` at `48x48`).
- 🔸 **Strictly Symmetric 8 Volumetric 3D `STORM PRISM 5.0.0` Pack Shells (Desktop and Android)**: removed diagonal slashes and off-center highlight in `prism_crystal_3d`, unified outer-shell/medallion/glyph centers in `isometric_diorama_3d` (`9.8`), `candy_lacquer_studio` (`11.2`), and `tactile_clay_soft3d` (`12.0`), and mirrored crystal facets in `stained_glass_facets`.
- 🔸 **Even Icon Sizes and Symmetric Button Chrome (Desktop)**: footer section buttons use `ToolButtonIconOnly` (`18x18` in `28x28` with hidden `::menu-indicator`), status pills and network button use `16x16` (replacing odd `15x15`), footer customize button uses `18x18` in `30x30`, settings lists/tabs use `20x20`, and pressed buttons keep symmetric horizontal padding (`5px 12px 3px 12px`).
- 🔸 **Aspect-Preserving Android Drawables**: `StormPrismIconDrawable` scales inner glyphs by `max(intrinsicWidth, intrinsicHeight)` so non-square vectors never stretch, and `isChromeOnlyKey` bypasses tiny inline indicators/checks/switches/handles.

</details>

<details>

<summary><b>📦 Файлы и вложения к релизу (нажмите, чтобы развернуть)</b></summary>

- 📁 **Прикреплённые файлы**: Исполняемые файлы, инсталлятор, архивы Windows и три APK (Mainline, Legacy, SDK27) доступны в секции **Assets** ниже.
- 🛡️ **Контроль целостности**: Все бинарные файлы собраны из официального исходного кода, подписаны и проверены перед публикацией (`SHA256SUMS.txt`).
- 💻 **Установка**: Скачайте соответствующий архив, инсталлятор или APK из списка Assets и следуйте стандартным инструкциям.

</details>
