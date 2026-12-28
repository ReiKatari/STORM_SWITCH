# STORM SWITCH 20.14.0
## Русский (RU)
- **Единый дизайн экосистемы `STORM HYPER VELVET 2.0.0` (Windows, Android и установщик):** синхронизированы все 9 канонических тем в ALL CAPS (`MIDNIGHT`, `NIGHT`, `DARK`, `DAY`, `FANTASY`, `CYBERPUNK`, `WARHAMMER 40K`, `ELEMENTAL`, `STORM`), 13 гармонизированных jewel-акцентов с контрастным белым текстом `#FFFFFF` (WCAG AA >= 4.5:1), 11 канонических шрифтов (`Century Gothic` по умолчанию) и 11 цветных токенов иконок `--ico-*` с адаптацией контраста под светлую тему `DAY`; добавлена тонкая 1px огранка полей без бликовых оверлеев, 3-строчные названия игр без обрезки, живой предпросмотр оформления (`#appearancePreview`), встроенное Руководство (`GuideDialog`) и общая синхронизация настроек через `%AppData%\STORM\ecosystem_profile.json`.
- **Полная 16-язычная локализация и поддержка RTL:** добавлены нативные переводы на арабский (`ar`, RTL), украинский (`uk`), вьетнамский (`vi`), белорусский (`be`), урду (`ur`, RTL) и бенгальский (`bn`) для Desktop Qt6 (2810/2810 строк), Android (2783/2783 ключей, включая оверлей и профили) и Windows-установщика (`StormInstaller`); добавлено автоматическое переключение `Qt::RightToLeft` и RTL-верстки на Android; 6-язычные описания профилей `GameFixDatabase` доведены до 100% полноты (356 профилей).
- **Безопасность, целостность и архивы (Wave D):** добавлена аутентификация LAN Save Sync по токену сессии (`X-Storm-Sync-Token` / `Bearer`) с защитой от несанкционированного доступа, поддержка Pull-синхронизации и запрет открытого HTTP (`network_security_config.xml`); внедрена fail-closed проверка подписей Authenticode (`WinVerifyTrust`) на Windows и SHA-256 пиннинг сертификата APK на Android; усилен Single Instance на Windows (`SDDL DACL` + `WM_COPYDATA`); удалена устаревшая библиотека `junrar` и добавлена строгая защита от Zip-Slip (`canonicalPath`); усилена проверка границ бинарных парсеров (`ncz`/`nup`/ключи); добавлены `LICENSES/LGPL-2.0-or-later.txt` и `PRIVACY_POLICY.md`.
- **Надёжность, CI/CD и автоматическая верификация (Wave F):** модульно разделён `MainWindow` (`main_window_storm_dialogs.cpp`), устранены лишние спам-логи `nifm` и дублирующиеся `catch(...)`, переведены на fail-closed все сборочные скрипты (`sign_binaries.ps1`, `package_release.ps1`, `copy_apks.ps1`) с генерацией `SHA256SUMS.txt` и автодеплоем на локальный стенд; 188/188 тестов `storm_regression_gate.py`, 19/19 анти-регрессионных проверок и строгий аудит `audit-design --strict` пройдены с 0 дрифтами.

## English (EN)
- **Unified Ecosystem Design `STORM HYPER VELVET 2.0.0` (Windows, Android, and Installer):** synchronized all 9 canonical ALL CAPS themes (`MIDNIGHT`, `NIGHT`, `DARK`, `DAY`, `FANTASY`, `CYBERPUNK`, `WARHAMMER 40K`, `ELEMENTAL`, `STORM`), 13 harmonized jewel accents with `#FFFFFF` text (WCAG AA >= 4.5:1), 11 canonical fonts (`Century Gothic` default), and 11 multi-color `--ico-*` tokens with `DAY` light-theme contrast remapping; introduced crisp 1px field bevels with zero glare overlays, full 3-line auto-sizing game titles without truncation, live `#appearancePreview`, built-in `GuideDialog`, and cross-app theme sync via `%AppData%\STORM\ecosystem_profile.json`.
- **Full 16-Language Localization and RTL Support:** added native translations for Arabic (`ar`, RTL), Ukrainian (`uk`), Vietnamese (`vi`), Belarusian (`be`), Urdu (`ur`, RTL), and Bengali (`bn`) across Desktop Qt6 (2810/2810 messages), Android (2783/2783 strings including overlay and profiles), and Windows `StormInstaller`; enabled automatic `Qt::RightToLeft` and Android RTL layouts; completed 6-language metadata across all 356 `GameFixDatabase` profiles.
- **Security, Integrity, and Archives (Wave D):** added LAN Save Sync session token authentication (`X-Storm-Sync-Token` / `Bearer`) and Pull sync, enforced HTTPS-only `network_security_config.xml`, fail-closed Windows Authenticode (`WinVerifyTrust`) and Android APK SHA-256 certificate pinning, Windows SDDL DACL + `WM_COPYDATA` single-instance IPC, removed legacy `junrar` with strict Zip-Slip `canonicalPath` guards, hardened binary container bounds checks, and added `LICENSES/LGPL-2.0-or-later.txt` and `PRIVACY_POLICY.md`.
- **Reliability, CI/CD, and Verification (Wave F):** modularized `MainWindow` (`main_window_storm_dialogs.cpp`), deduplicated `nifm` stubs and redundant `catch(...)` blocks, hardened `sign_binaries.ps1`/`package_release.ps1`/`copy_apks.ps1` with fail-closed error handling and `SHA256SUMS.txt`, and achieved 188/188 PASS in `storm_regression_gate.py`, 19/19 anti-regression PASS, and 0 cross-project drift in `audit-design --strict`.

## Español (ES)
- **Diseño unificado `STORM HYPER VELVET 2.0.0` (Windows, Android e instalador):** 9 temas en mayúsculas, 13 acentos jewel con texto blanco `#FFFFFF`, 11 fuentes (`Century Gothic`), iconos `--ico-*` adaptados al tema `DAY`, biseles nítidos de 1px, vista previa en vivo, guía integrada y sincronización `ecosystem_profile.json`.
- **16 idiomas con RTL y seguridad:** nuevos idiomas (`ar`, `uk`, `vi`, `be`, `ur`, `bn`) con soporte RTL, autenticación de LAN Save Sync con token, HTTPS obligatorio, verificación fail-closed de firmas Windows/APK, eliminación de `junrar` con protección Zip-Slip y 188/188 pruebas aprobadas.

## Français (FR)
- **Design unifié `STORM HYPER VELVET 2.0.0` (Windows, Android et installateur) :** 9 thèmes ALL CAPS, 13 accents jewel à contraste `#FFFFFF`, 11 polices (`Century Gothic`), icônes `--ico-*` adaptées au mode `DAY`, bordures 1px nettes, aperçu en direct, guide intégré et synchronisation `ecosystem_profile.json`.
- **16 langues avec RTL et sécurité :** ajout de `ar`, `uk`, `vi`, `be`, `ur`, `bn` avec RTL, authentification par jeton LAN Save Sync, HTTPS strict, vérification fail-closed Authenticode/APK SHA-256, suppression de `junrar` avec garde Zip-Slip et 188/188 tests réussis.

## Deutsch (DE)
- **Einheitliches Design `STORM HYPER VELVET 2.0.0` (Windows, Android und Installer):** 9 ALL-CAPS-Themes, 13 Jewel-Akzente mit `#FFFFFF`-Kontrast, 11 Schriftarten (`Century Gothic`), `DAY`-angepasste `--ico-*`-Icons, klare 1px-Rahmen, Live-Vorschau, integriertes Handbuch und `ecosystem_profile.json`-Sync.
- **16 Sprachen mit RTL und Sicherheit:** neu `ar`, `uk`, `vi`, `be`, `ur`, `bn` inkl. RTL, Token-Authentifizierung fuer LAN Save Sync, reines HTTPS, Fail-Closed-Signaturpruefung (Authenticode/APK SHA-256), `junrar`-Entfernung mit Zip-Slip-Schutz und 188/188 bestandene Tests.

## Italiano (IT)
- **Design unificato `STORM HYPER VELVET 2.0.0` (Windows, Android e installer):** 9 temi ALL CAPS, 13 accenti jewel con testo `#FFFFFF`, 11 font (`Century Gothic`), icone `--ico-*` adattate al tema `DAY`, bordi nitidi da 1px, anteprima live, guida integrata e sincronizzazione `ecosystem_profile.json`.
- **16 lingue con RTL e sicurezza:** aggiunte `ar`, `uk`, `vi`, `be`, `ur`, `bn` con RTL, autenticazione a token LAN Save Sync, HTTPS obbligatorio, verifica fail-closed Authenticode/APK SHA-256, rimozione di `junrar` con guardia Zip-Slip e 188/188 test superati.

## Português (PT-BR)
- **Design unificado `STORM HYPER VELVET 2.0.0` (Windows, Android e instalador):** 9 temas ALL CAPS, 13 destaques jewel com texto `#FFFFFF`, 11 fontes (`Century Gothic`), ícones `--ico-*` adaptados ao tema `DAY`, bordas de 1px, prévia ao vivo, guia integrado e sincronização `ecosystem_profile.json`.
- **16 idiomas com RTL e segurança:** novos idiomas `ar`, `uk`, `vi`, `be`, `ur`, `bn` com RTL, autenticação por token no LAN Save Sync, HTTPS obrigatório, verificação fail-closed de assinaturas Windows/APK, remoção do `junrar` com proteção Zip-Slip e 188/188 testes aprovados.

## 日本語 (JA)
- **統一デザイン `STORM HYPER VELVET 2.0.0` (Windows、Android、インストーラー):** 9 種類の ALL CAPS テーマ、白文字 `#FFFFFF` の 13 ジュエルアクセント、11 フォント (`Century Gothic` 既定)、`DAY` テーマ対応 `--ico-*` アイコン、1px ベベル、ライブプレビュー、ガイド画面、`ecosystem_profile.json` 同期を実装。
- **16 言語および RTL 対応とセキュリティ強化:** `ar`、`uk`、`vi`、`be`、`ur`、`bn` のネイティブ翻訳と RTL 対応を追加。LAN セーブ同期のトークン認証、HTTPS 強制、Windows/APK 署名ピン留め、`junrar` 削除と Zip-Slip 対策を実装し、188/188 テストに合格。

## 简体中文 (ZH-Hans)
- **统一设计系统 `STORM HYPER VELVET 2.0.0` (Windows、Android 与安装程序)：** 同步 9 套全大写主题、13 种 `#FFFFFF` 高对比宝石强调色、11 款标准字体 (默认 `Century Gothic`)、`DAY` 亮色主题适配的 `--ico-*` 图标、1px 清晰边框、实时外观预览、内置指南及 `ecosystem_profile.json` 跨应用同步。
- **16 种语言 RTL 支持与安全加固：** 新增阿拉伯语、乌克兰语、越南语、白俄罗斯语、乌尔都语和孟加拉语完整翻译及 RTL 布局；新增局域网存档同步令牌认证、强制 HTTPS、Windows/APK 签名强校验，移除 `junrar` 并加入 Zip-Slip 防护，188/188 回归测试全部通过。

## हिन्दी (HI)
- **एकीकृत डिज़ाइन `STORM HYPER VELVET 2.0.0` (Windows, Android और इंस्टॉलर):** 9 थीम, `#FFFFFF` कॉन्ट्रास्ट वाले 13 ज्वेल एक्सेंट, 11 फ़ॉन्ट (`Century Gothic`), `DAY` थीम के लिए `--ico-*` आइकन, 1px बॉर्डर, लाइव प्रीव्यू, अंतर्निर्मित गाइड और `ecosystem_profile.json` सिंक।
- **16 भाषाएँ, RTL और सुरक्षा:** `ar`, `uk`, `vi`, `be`, `ur`, `bn` का पूर्ण अनुवाद और RTL सपोर्ट, टोकन आधारित LAN Save Sync, अनिवार्य HTTPS, fail-closed Authenticode/APK SHA-256 सत्यापन, `junrar` निष्कासन, Zip-Slip सुरक्षा और 188/188 टेस्ट पास।

## العربية (AR)
- **تصميم موحد `STORM HYPER VELVET 2.0.0` (ويندوز وأندرويد والمثبّت):** 9 سمات قياسية، 13 لون إبراز jewel بنص أبيض عالي التباين `#FFFFFF`، 11 خطاً (`Century Gothic`)، تكييف أيقونات `--ico-*` للوضع النهاري `DAY`، حواف 1px دقيقة، معاينة مباشرة ومزامنة `ecosystem_profile.json`.
- **دعم 16 لغة مع RTL والأمان:** ترجمة عربية كاملة مع اتجاه RTL، مصادقة LAN Save Sync بالرمز السري، فرض HTTPS، التحقق الصارم من تواقيع Windows وAPK، إزالة `junrar` مع حماية Zip-Slip واجتياز 188/188 اختباراً.

## Українська (UK)
- **Єдиний дизайн `STORM HYPER VELVET 2.0.0` (Windows, Android та інсталятор):** 9 канонічних тем ALL CAPS, 13 jewel-акцентів із контрастним `#FFFFFF`, 11 шрифтів (`Century Gothic`), адаптація іконок `--ico-*` під тему `DAY`, чіткі 1px рамки, живий перегляд, вбудований посібник і синхронізація `ecosystem_profile.json`.
- **16 мов із RTL та безпека:** повна українська локалізація та підтримка RTL для `ar`/`ur`, токен-автентифікація LAN Save Sync, лише HTTPS, сувора перевірка підписів Windows/APK, видалення `junrar` із захистом Zip-Slip і 188/188 пройдених тестів.

## Tiếng Việt (VI)
- **Thiết kế đồng bộ `STORM HYPER VELVET 2.0.0` (Windows, Android và trình cài đặt):** 9 giao diện ALL CAPS, 13 màu nhấn jewel chữ trắng `#FFFFFF`, 11 phông chữ (`Century Gothic`), biểu tượng `--ico-*` tối ưu cho chế độ `DAY`, viền 1px sắc nét, xem trước trực tiếp và đồng bộ `ecosystem_profile.json`.
- **16 ngôn ngữ hỗ trợ RTL và bảo mật:** bổ sung tiếng Việt hoàn chỉnh cùng `ar`, `uk`, `be`, `ur`, `bn`, xác thực mã phiên LAN Save Sync, bắt buộc HTTPS, kiểm tra chữ ký Windows/APK nghiêm ngặt, gỡ `junrar` kèm chống Zip-Slip và đạt 188/188 bài kiểm tra.

## Беларуская (BE)
- **Адзіны дызайн `STORM HYPER VELVET 2.0.0` (Windows, Android і ўсталёўшчык):** 9 кананічных тэм ALL CAPS, 13 jewel-акцэнтаў з кантрасным `#FFFFFF`, 11 шрыфтоў (`Century Gothic`), адаптацыя іконак `--ico-*` пад тэму `DAY`, тонкая 1px агранка, жывы прагляд і сінхранізацыя `ecosystem_profile.json`.
- **16 моў з RTL і бяспека:** поўная беларуская лакалізацыя і падтрымка RTL, токен-аўтэнтыфікацыя LAN Save Sync, строгі HTTPS, праверка подпісаў Windows/APK, выдаленне `junrar` з абаронай Zip-Slip і 188/188 паспяховых тэстаў.

## اردو (UR)
- **متحد ڈیزائن `STORM HYPER VELVET 2.0.0` (ونڈوز، اینڈرائیڈ اور انسٹالر):** 9 معیاری تھیمز، `#FFFFFF` سفید متن کے ساتھ 13 جیول ایکسنٹس، 11 فونٹس (`Century Gothic`)، `DAY` تھیم کے لیے `--ico-*` آئیکنز، 1px بارڈر، لائیو پیش نظارہ اور `ecosystem_profile.json` ہم آہنگی۔
- **16 زبانیں مع RTL اور سیکیورٹی:** مکمل اردو ترجمہ اور RTL سپورٹ، LAN Save Sync ٹوکن توثیق، لازمی HTTPS، Windows/APK دستخط کی سخت جانچ، `junrar` کا خاتمہ مع Zip-Slip تحفظ اور 188/188 ٹیسٹ کامیاب۔

## বাংলা (BN)
- **সমন্বিত ডিজাইন `STORM HYPER VELVET 2.0.0` (Windows, Android ও ইনস্টলার):** 9টি ক্যানোনিকাল থিম, `#FFFFFF` কনট্রাস্টসহ 13টি জুয়েল অ্যাকসেন্ট, 11টি ফন্ট (`Century Gothic`), `DAY` থিমের জন্য `--ico-*` আইকন, 1px বর্ডার, লাইভ প্রিভিউ এবং `ecosystem_profile.json` সিঙ্ক।
- **16টি ভাষা, RTL ও নিরাপত্তা:** সম্পূর্ণ বাংলা অনুবাদ ও RTL সমর্থন, LAN Save Sync টোকেন অথেনটিকেশন, বাধ্যতামূলক HTTPS, fail-closed Windows/APK সিগনেচার যাচাইকরণ, `junrar` অপসারণসহ Zip-Slip সুরক্ষা এবং 188/188 টেস্ট পাস।
