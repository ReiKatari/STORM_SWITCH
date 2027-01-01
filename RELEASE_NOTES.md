# STORM SWITCH 21.1.0
> 💡 **Релиз 21.1.0** - *Новая иконка Studio Sculpture 3D (9-слойный AppIcon.ico), возврат 5 согласованных наборов иконок STORM MONOLITH, переработанное окно отчётов о сбоях с разбором Minidump, исправление меню «Вид» и полная реализация 5 новых функций, улучшенные 3D-скины контроллеров, интеграция PR #151 и обновление боковой панели постобработки на Android.*

---

### 🚀 Ключевые изменения и улучшения

- 🌟 **Новая иконка приложения Studio Sculpture 3D (Вариант 5)**: созданы и утверждены независимым арт-директором (`16/16 PASS`) мастер-иконка `1024x1024` и безопасная адаптивная Android-версия; обновлены все 6 настоящих 9-слойных файлов `.ico` (`16, 20, 24, 32, 40, 48, 64, 128, 256`), миниатюры для ПК, установщика, репозитория и все ресурсы Android (`mipmap`, `adaptive`, `round`, `notification`).
- 🌟 **5 согласованных наборов иконок `STORM MONOLITH`**: возвращены наборы `1. Простой минимал`, `2. Цветной объем (Деталь 3D)` (по умолчанию), `3. Цветной бейдж (Стекло)`, `4. Цветной вектор (Контур)` и `5. Архитектурный дуотон` на ПК и Android с сохранением 2D-центрирования и контраста в `STORM DAY`; значок кнопки «Сброс» теперь отображается как чистая круговая стрелка вместо зелёного прямоугольника.
- 🌟 **Диалог критического сбоя и безопасный разбор Minidump**: встроен прямой parser заголовков, каталога и потоков `.dmp` с проверкой границ и `std::memcpy` (ОС, ЦП, код и адрес исключения, сбойный модуль + смещение, регистры x64); устранены смешанные англоязычные термины, добавлены иконки кнопок и чёткое оформление `STORM PRISM`.
- 🌟 **Меню «Вид» и 5 полноценных функций**: устранено трёхкратное дублирование пунктов меню и горячих клавиш при закрытии настроек; добавлены отдельные иконки, выровненные справа системные `QAction::setShortcut`, флажки состояния для записи и буфера мгновенного повтора, локализация на 6 языков и доработка самих функций (Быстрое меню оверлея, Профилировщик кадров и диагностический пакет, Запись геймплея с приоритетом H.264, Буфер мгновенного повтора 30 с, Автономный ИИ-переводчик с таблицей глоссария и проверкой перевода, включая JNI и диалог на Android).
- 🌟 **Аутентичные 3D-скины геймпадов и вёрстка вкладки «Управление»**: разделён и полностью переработан дизайн `Monster Hunter Rise` (гребень Magnamalo) и `Monster Hunter Sunbreak` (крылатый герб Malzeno), добавлена детализация для `OLED White`, `Mario Red`, `Fortnite Wildcat`, `Pikachu/Eevee` и `GameCube`; устранена обрезка выпадающего списка «Оформление:» и кнопки «Применить», объединена карточка «ГИРОСКОП», кэш текстур снижен с 8 до 4 слотов (-50% ОЗУ).
- 🌟 **Интеграция PR #151 и исправления Issues #150, #152 и #100**: внедрены исправления от `@pisces312` (слияние `GameFix` с пользовательскими переопределениями в `EmulationFragment`, удаление ложного `markConfigAsUserCustom` при смене драйвера, `AtomicBoolean` в `SetupFragment`, защита от `use-after-free` в `ContentProviderUnion` и null-проверки XCI/`GetLoader`), а также переработана боковая панель постобработки на Android (шире в ландшафтном режиме, прокручиваемые пресеты, крупные ползунки и кнопки `-` / `+` для точной настройки).

<details>

<summary><b>📋 Полный список изменений (нажмите, чтобы развернуть)</b></summary>

- 🔹 **STORM PRISM 5.0.0 (`DEF-045`, `DEF-047`, `STORM DAY`)**: версия в установщике перенесена справа от заголовка без дублирования в подзаголовке, убраны метки дизайн-системы вне настроек, восстановление `icon_pack` при отмене/Esc в настройках, повышен контраст неактивных элементов в светлой теме.
- 🔹 **OpenGL профилировщик и запись**: хуки `PerfBottleneck` и `HwRecorder` подключены и к `RendererOpenGL::Composite()`.
- 🔹 **Глоссарий на ПК и Android**: `OfflineTranslatorEngine` подключён в `GameTranslator` (автономный режим и резервный словарь при недоступности сети) и в `GameTranslatorManager.kt` на Android.
- 🔹 **Автоматическая синхронизация**: обновлены `storm_prism.css` и `storm_prism.js` из стандарта `STORM TEAM 13`.

</details>

<details>

<summary><b>🌐 English Changelog (click to expand)</b></summary>

- 🔸 **New Studio Sculpture 3D App Icon (Variant 5)**: Generated and approved by an independent art director critic (`16/16 PASS`), packaged into true 9-layer `.ico` files (`16..256`) across Desktop, Installer, Repo, and Android adaptive/round/notification assets.
- 🔸 **Restored 5 `STORM MONOLITH` Icon Packs**: `minimal`, `studio_3d` (default), `neo_enamel`, `vector_ink`, and `duotone_pro` across Desktop and Android with clean frameless `refresh` reset icon and `STORM DAY` contrast.
- 🔸 **Crash Dialog & Safe Minidump Parser**: Direct bounds-checked `.dmp` stream parsing (OS, CPU, exception code/address, faulting module + offset, x64 registers), full Russian localization, and `STORM PRISM` button icons.
- 🔸 **View Menu Deduplication & 5 Full Features**: Fixed 3x action duplication after closing Settings; added proper icons, right-aligned Qt shortcuts, checkable Recording/Instant Replay actions, 6-language localization, OpenGL profiler/capture hooks, H.264-first encoder probe, full Glossary table dialog, and Android JNI/diagnostics dialog.
- 🔸 **3D Controller Skins & Controls UI**: Authentic Magnamalo (`Monster Hunter Rise`) and Malzeno (`Sunbreak`) artwork, detailing for `OLED White`, `Mario Red`, `Fortnite Wildcat`, `Pikachu/Eevee`, and `GameCube`, 2-row skin toolbar, unclipped preset bar, unified gyro card, and halved atlas cache RAM (`8 -> 4`).
- 🔸 **Community PR #151 & Issues #150 / #152 / #100**: Integrated Android GameFix merge, driver config fix, `AtomicBoolean` firmware init guard, `ContentProviderUnion` reload UAF fix, XCI/`GetLoader` null guards (thanks to `@pisces312`), and wider touch-friendly Android post-processing sidebar with `-`/`+` fine-step buttons.

</details>

<details>

<summary><b>📦 Файлы и вложения к релизу (нажмите, чтобы развернуть)</b></summary>

- 📁 **Прикреплённые файлы**: Исполняемые файлы, инсталляторы и APK-сборки доступны в секции **Assets** ниже.
- 🛡️ **Контроль целостности**: Все бинарные файлы собраны из официального исходного кода, подписаны и проверены перед публикацией.
- 💻 **Установка**: Скачайте соответствующий архив, установщик или APK из списка Assets и следуйте стандартным инструкциям.

</details>
