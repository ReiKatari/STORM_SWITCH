// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QCoreApplication>
#include <QLocale>
#include <QString>
#include <string>
#include "common/settings.h"
#include "qt_common/config/shared_translation.h"
#include "qt_common/config/uisettings.h"

namespace ConfigurationShared {

struct S2LocText {
    const char* en;
    const char* ru;
    const char* ar;
    const char* de;
    const char* fr;
    const char* zh;
    const char* ja;
    const char* es;
    const char* ko;
    const char* it;
    const char* pt;
    const char* hi;
};

inline QString S2Lang12(const S2LocText& t) {
    std::string lang = UISettings::values.language.GetValue();
    if (lang.empty()) {
        lang = QLocale::system().name().toStdString();
    }
    if (lang.rfind("ru", 0) == 0 && t.ru) return QString::fromUtf8(t.ru);
    if (lang.rfind("ar", 0) == 0 && t.ar) return QString::fromUtf8(t.ar);
    if (lang.rfind("de", 0) == 0 && t.de) return QString::fromUtf8(t.de);
    if (lang.rfind("fr", 0) == 0 && t.fr) return QString::fromUtf8(t.fr);
    if (lang.rfind("zh", 0) == 0 && t.zh) return QString::fromUtf8(t.zh);
    if (lang.rfind("ja", 0) == 0 && t.ja) return QString::fromUtf8(t.ja);
    if (lang.rfind("es", 0) == 0 && t.es) return QString::fromUtf8(t.es);
    if (lang.rfind("ko", 0) == 0 && t.ko) return QString::fromUtf8(t.ko);
    if (lang.rfind("it", 0) == 0 && t.it) return QString::fromUtf8(t.it);
    if (lang.rfind("pt", 0) == 0 && t.pt) return QString::fromUtf8(t.pt);
    if (lang.rfind("hi", 0) == 0 && t.hi) return QString::fromUtf8(t.hi);
    return QString::fromUtf8(t.en);
}

inline void AppendSwitch2SettingTranslations(TranslationMap* translations, QObject*) {
    auto add = [&](u32 id, const S2LocText& label, const S2LocText& tooltip) {
        translations->insert({id, {S2Lang12(label), S2Lang12(tooltip)}});
    };

    add(Settings::values.console_hardware_mode.Id(),
        {"Console Hardware Mode",
         "Режим оборудования консоли",
         "وضع عتاد وحدة التحكم",
         "Konsolen-Hardwaremodus",
         "Mode matériel de la console",
         "主机硬件模式",
         "コンソールハードウェアモード",
         "Modo de hardware de la consola",
         "콘솔 하드웨어 모드",
         "Modalità hardware console",
         "Modo de hardware do console",
         "कंसोल हार्डवेयर मोड"},
        {"Selects automatic platform detection or forces Nintendo Switch / Nintendo Switch 2 (Ounce) hardware profile.",
         "Автоопределение платформы по игре или принудительный выбор профиля Nintendo Switch / Nintendo Switch 2 (Ounce).",
         "يحدد الكشف التلقائي عن المنصة أو يفرض ملف عتاد Nintendo Switch أو Nintendo Switch 2 (Ounce).",
         "Wählt automatische Plattformerkennung oder erzwingt das Hardwareprofil Nintendo Switch / Nintendo Switch 2 (Ounce).",
         "Sélectionne la détection automatique ou force le profil matériel Nintendo Switch / Nintendo Switch 2 (Ounce).",
         "选择按游戏自动识别平台，或强制使用 Nintendo Switch / Nintendo Switch 2 (Ounce) 硬件配置。",
         "タイトルからの自動検出、または Nintendo Switch / Nintendo Switch 2 (Ounce) ハードウェア構成を強制選択します。",
         "Selecciona la detección automática por juego o fuerza el perfil de hardware Nintendo Switch / Nintendo Switch 2 (Ounce).",
         "게임별 자동 감지 또는 Nintendo Switch / Nintendo Switch 2 (Ounce) 하드웨어 프로필을 강제 선택합니다.",
         "Seleziona il rilevamento automatico dal titolo o forza il profilo hardware Nintendo Switch / Nintendo Switch 2 (Ounce).",
         "Seleciona a detecção automática por título ou força o perfil de hardware Nintendo Switch / Nintendo Switch 2 (Ounce).",
         "गेम के अनुसार स्वचालित पहचान या Nintendo Switch / Nintendo Switch 2 (Ounce) हार्डवेयर प्रोफ़ाइल चुनता है।"});

    add(Settings::values.nx2_dlss_mode.Id(),
        {"Nintendo Switch 2 DLSS Replacement",
         "Замена DLSS для Nintendo Switch 2",
         "بديل DLSS لجهاز Nintendo Switch 2",
         "Nintendo Switch 2 DLSS-Ersatz",
         "Remplacement DLSS Nintendo Switch 2",
         "Nintendo Switch 2 DLSS 替代模式",
         "Nintendo Switch 2 DLSS 置換",
         "Reemplazo DLSS de Nintendo Switch 2",
         "Nintendo Switch 2 DLSS 대체",
         "Sostituzione DLSS Nintendo Switch 2",
         "Substituição DLSS do Nintendo Switch 2",
         "Nintendo Switch 2 DLSS प्रतिस्थापन"},
        {"Selects the GPU upscaling backend used to replace in-game Nintendo Switch 2 NVN2 DLSS dispatches.",
         "Выбирает алгоритм масштабирования GPU для замены встроенных игровых вызовов NVN2 DLSS в играх Nintendo Switch 2.",
         "يحدد محرك ترقية الرسوميات لاستبدال استدعاءات DLSS المدمجة في ألعاب Nintendo Switch 2.",
         "Wählt das GPU-Upscaling-Backend zum Ersetzen spielinterner Nintendo Switch 2 DLSS-Aufrufe.",
         "Sélectionne le moteur de mise à l'échelle GPU pour remplacer les appels DLSS natifs des jeux Nintendo Switch 2.",
         "选择用于替代 Nintendo Switch 2 游戏内 NVN2 DLSS 调用的 GPU 超分后端。",
         "Nintendo Switch 2 ゲーム内の NVN2 DLSS 呼び出しを置換する GPU アップスケーリング方式を選択します。",
         "Selecciona el motor de reescalado GPU para reemplazar las llamadas DLSS nativas en juegos de Nintendo Switch 2.",
         "Nintendo Switch 2 게임 내 NVN2 DLSS 호출을 대체할 GPU 업스케일링 백엔드를 선택합니다.",
         "Seleziona il backend di upscaling GPU per sostituire le chiamate DLSS native dei giochi Nintendo Switch 2.",
         "Seleciona o backend de upscaling de GPU para substituir chamadas DLSS nativas em jogos de Nintendo Switch 2.",
         "Nintendo Switch 2 गेम्स में इन-गेम NVN2 DLSS कॉल्स को बदलने के लिए GPU अपस्केलिंग बैकएंड चुनता है।"});

    add(Settings::values.nx2_refresh_rate.Id(),
        {"Nintendo Switch 2 Refresh Rate",
         "Частота обновления Nintendo Switch 2",
         "معدل تحديث Nintendo Switch 2",
         "Nintendo Switch 2 Bildwiederholrate",
         "Fréquence de rafraîchissement Nintendo Switch 2",
         "Nintendo Switch 2 刷新率",
         "Nintendo Switch 2 リフレッシュレート",
         "Frecuencia de actualización de Nintendo Switch 2",
         "Nintendo Switch 2 주사율",
         "Frequenza di aggiornamento Nintendo Switch 2",
         "Taxa de atualização do Nintendo Switch 2",
         "Nintendo Switch 2 रिफ्रेश दर"},
        {"Selects the virtual display refresh rate reported to Nintendo Switch 2 games (Auto, 60 Hz, or 120 Hz).",
         "Задаёт частоту обновления виртуального дисплея, сообщаемую играм Nintendo Switch 2 (Авто, 60 Гц или 120 Гц).",
         "يحدد معدل تحديث الشاشة الافتراضية المبلغ لألعاب Nintendo Switch 2 (تلقائي أو 60 هرتز أو 120 هرتز).",
         "Legt die an Nintendo Switch 2-Spiele gemeldete Bildwiederholrate fest (Automatisch, 60 Hz oder 120 Hz).",
         "Définit la fréquence d'affichage virtuel annoncée aux jeux Nintendo Switch 2 (Auto, 60 Hz ou 120 Hz).",
         "设置向 Nintendo Switch 2 游戏报告的虚拟显示刷新率（自动、60 Hz 或 120 Hz）。",
         "Nintendo Switch 2 ゲームに通知する仮想ディスプレイのリフレッシュレートを設定します（自動、60 Hz、120 Hz）。",
         "Define la frecuencia de actualización virtual informada a los juegos de Nintendo Switch 2 (Auto, 60 Hz o 120 Hz).",
         "Nintendo Switch 2 게임에 보고되는 가상 디스플레이 주사율을 설정합니다 (자동, 60 Hz 또는 120 Hz).",
         "Imposta la frequenza di aggiornamento virtuale segnalata ai giochi Nintendo Switch 2 (Auto, 60 Hz o 120 Hz).",
         "Define a taxa de atualização virtual informada aos jogos de Nintendo Switch 2 (Auto, 60 Hz ou 120 Hz).",
         "Nintendo Switch 2 गेम्स को रिपोर्ट की जाने वाली वर्चुअल डिस्प्ले रिफ्रेश दर सेट करता है (ऑटो, 60 Hz या 120 Hz)।"});

    add(Settings::values.enable_vrr.Id(),
        {"Variable Refresh Rate (VRR)",
         "Переменная частота обновления (VRR)",
         "معدل التحديث المتغير (VRR)",
         "Variable Bildwiederholrate (VRR)",
         "Fréquence de rafraîchissement variable (VRR)",
         "可变刷新率 (VRR)",
         "可変リフレッシュレート (VRR)",
         "Frecuencia de actualización variable (VRR)",
         "가변 주사율 (VRR)",
         "Frequenza di aggiornamento variabile (VRR)",
         "Taxa de atualização variável (VRR)",
         "परिवर्तनीय रिफ्रेश दर (VRR)"},
        {"Enables low-latency adaptive refresh rate presentation when supported by the Vulkan display.",
         "Включает адаптивную частоту обновления с низкой задержкой при поддержке дисплея Vulkan.",
         "يفعل العرض بمعدل تحديث متكيف منخفض التأخير عند دعم شاشة Vulkan.",
         "Aktiviert adaptive Bildwiederholraten mit geringer Latenz, sofern vom Vulkan-Display unterstützt.",
         "Active la présentation à fréquence adaptative à faible latence si prise en charge par Vulkan.",
         "在 Vulkan 显示器支持时启用低延迟自适应刷新率呈现。",
         "Vulkan ディスプレイが対応している場合、低遅延の可変リフレッシュレート出力を有効にします。",
         "Activa la presentación con frecuencia adaptativa de baja latencia si la pantalla Vulkan es compatible.",
         "Vulkan 디스플레이가 지원하는 경우 저지연 가변 주사율 출력을 활성화합니다.",
         "Abilita la presentazione a frequenza adattiva a bassa latenza se supportata dal display Vulkan.",
         "Ativa a apresentação com taxa adaptativa de baixa latência quando suportada pelo display Vulkan.",
         "Vulkan डिस्प्ले द्वारा समर्थित होने पर कम विलंबता वाला अनुकूली रिफ्रेश रेट सक्रिय करता है।"});

    add(Settings::values.nx2_cpu_topology.Id(),
        {"Nintendo Switch 2 CPU Topology",
         "Топология ЦП Nintendo Switch 2",
         "طوبولوجيا معالج Nintendo Switch 2",
         "Nintendo Switch 2 CPU-Topologie",
         "Topologie CPU Nintendo Switch 2",
         "Nintendo Switch 2 CPU 拓扑",
         "Nintendo Switch 2 CPU トポロジ",
         "Topología de CPU de Nintendo Switch 2",
         "Nintendo Switch 2 CPU 토폴로지",
         "Topologia CPU Nintendo Switch 2",
         "Topologia de CPU do Nintendo Switch 2",
         "Nintendo Switch 2 CPU टोपोलॉजी"},
        {"Selects the guest CPU core layout for Nintendo Switch 2 titles (Auto, 4-core, 6-core game, or 8-core full).",
         "Выбирает конфигурацию ядер ЦП для игр Nintendo Switch 2 (Авто, 4 ядра, 6 игровых или 8 полных ядер).",
         "يحدد توزيع أنوية المعالج لألعاب Nintendo Switch 2 (تلقائي، 4 أنوية، 6 أنوية ألعاب، أو 8 أنوية كاملة).",
         "Wählt die Gast-CPU-Kernkonfiguration für Nintendo Switch 2-Spiele (Auto, 4 Kerne, 6 Spielkerne, 8 volle Kerne).",
         "Sélectionne la configuration des coeurs CPU pour les jeux Nintendo Switch 2 (Auto, 4, 6 jeu ou 8 complets).",
         "为 Nintendo Switch 2 游戏选择客户机 CPU 核心布局（自动、4 核、6 游戏核或 8 全核）。",
         "Nintendo Switch 2 タイトル用のゲスト CPU コア構成を選択します（自動、4コア、6ゲームコア、8フルコア）。",
         "Selecciona la distribución de núcleos de CPU para juegos de Nintendo Switch 2 (Auto, 4, 6 de juego u 8 completos).",
         "Nintendo Switch 2 게임용 게스트 CPU 코어 구성을 선택합니다 (자동, 4코어, 6 게임 코어, 8 전체 코어).",
         "Seleziona la configurazione dei core CPU per i titoli Nintendo Switch 2 (Auto, 4 core, 6 gioco o 8 completi).",
         "Seleciona o layout de núcleos de CPU para títulos de Nintendo Switch 2 (Auto, 4, 6 de jogo ou 8 completos).",
         "Nintendo Switch 2 गेम्स के लिए गेस्ट CPU कोर लेआउट चुनता है (ऑटो, 4-कोर, 6 गेम कोर, या 8 पूर्ण कोर)।"});

    add(Settings::values.usb_camera_enabled.Id(),
        {"Nintendo Switch 2 USB-C Camera",
         "USB-C камера Nintendo Switch 2",
         "كاميرا USB-C لجهاز Nintendo Switch 2",
         "Nintendo Switch 2 USB-C-Kamera",
         "Caméra USB-C Nintendo Switch 2",
         "Nintendo Switch 2 USB-C 摄像头",
         "Nintendo Switch 2 USB-C カメラ",
         "Cámara USB-C de Nintendo Switch 2",
         "Nintendo Switch 2 USB-C 카메라",
         "Fotocamera USB-C Nintendo Switch 2",
         "Câmera USB-C do Nintendo Switch 2",
         "Nintendo Switch 2 USB-C कैमरा"},
        {"Enables emulated UVC USB-C camera capture for Nintendo Switch 2 titles and GameChat.",
         "Включает эмуляцию USB-C UVC-камеры для игр Nintendo Switch 2 и GameChat.",
         "يفعل محاكاة كاميرا USB-C UVC لألعاب Nintendo Switch 2 وخدمة GameChat.",
         "Aktiviert die emulierte UVC USB-C-Kamera für Nintendo Switch 2-Titel und GameChat.",
         "Active la capture de caméra UVC USB-C émulée pour les jeux Nintendo Switch 2 et GameChat.",
         "为 Nintendo Switch 2 游戏和 GameChat 启用模拟 UVC USB-C 摄像头采集。",
         "Nintendo Switch 2 タイトルおよび GameChat 用の USB-C UVC カメラエミュレーションを有効にします。",
         "Activa la captura de cámara UVC USB-C emulada para títulos de Nintendo Switch 2 y GameChat.",
         "Nintendo Switch 2 게임 및 GameChat용 에뮬레이트 USB-C UVC 카메라 캡처를 활성화합니다.",
         "Abilita la cattura fotocamera UVC USB-C emulata per i titoli Nintendo Switch 2 e GameChat.",
         "Ativa a captura de câmera UVC USB-C emulada para jogos de Nintendo Switch 2 e GameChat.",
         "Nintendo Switch 2 गेम्स और GameChat के लिए एमुलेटेड UVC USB-C कैमरा कैप्चर सक्रिय करता है।"});

    add(Settings::values.usb_camera_device.Id(),
        {"USB-C Camera Device",
         "Устройство USB-C камеры",
         "جهاز كاميرا USB-C",
         "USB-C-Kameragerät",
         "Périphérique caméra USB-C",
         "USB-C 摄像头设备",
         "USB-C カメラデバイス",
         "Dispositivo de cámara USB-C",
         "USB-C 카메라 장치",
         "Dispositivo fotocamera USB-C",
         "Dispositivo de câmera USB-C",
         "USB-C कैमरा डिवाइस"},
        {"Selects the host webcam device exposed to Nintendo Switch 2 camera services.",
         "Выбирает веб-камеру ПК, передаваемую в сервисы камеры Nintendo Switch 2.",
         "يحدد كاميرا الويب الخاصة بالجهاز المربوطة بخدمات كاميرا Nintendo Switch 2.",
         "Wählt die Host-Webcam für die Nintendo Switch 2-Kameradienste aus.",
         "Sélectionne la webcam hôte exposée aux services caméra Nintendo Switch 2.",
         "选择提供给 Nintendo Switch 2 摄像头服务的主机摄像头设备。",
         "Nintendo Switch 2 のカメラサービスに公開するホスト Web カメラを選択します。",
         "Selecciona la cámara web del equipo expuesta a los servicios de cámara de Nintendo Switch 2.",
         "Nintendo Switch 2 카메라 서비스에 연결할 호스트 웹캠 장치를 선택합니다.",
         "Seleziona la webcam host esposta ai servizi fotocamera di Nintendo Switch 2.",
         "Seleciona a webcam do computador exposta aos serviços de câmera do Nintendo Switch 2.",
         "Nintendo Switch 2 कैमरा सेवाओं को दिखाए जाने वाले होस्ट वेबकैम डिवाइस को चुनता है।"});

    add(Settings::values.mic_enabled.Id(),
        {"Built-in Microphone (GameChat)",
         "Встроенный микрофон (GameChat)",
         "الميكروفون المدمج (GameChat)",
         "Eingebautes Mikrofon (GameChat)",
         "Microphone intégré (GameChat)",
         "内置麦克风 (GameChat)",
         "内蔵マイク (GameChat)",
         "Micrófono integrado (GameChat)",
         "내장 마이크 (GameChat)",
         "Microfono integrato (GameChat)",
         "Microfone integrado (GameChat)",
         "इनबिल्ट माइक्रोफ़ोन (GameChat)"},
        {"Enables Nintendo Switch 2 built-in microphone input with echo and noise suppression.",
         "Включает встроенный микрофон Nintendo Switch 2 с подавлением эха и шума.",
         "يفعل إدخال الميكروفون المدمج لجهاز Nintendo Switch 2 مع إلغاء الصدى والضوضاء.",
         "Aktiviert das eingebaute Nintendo Switch 2-Mikrofon mit Echo- und Rauschunterdrückung.",
         "Active le microphone intégré Nintendo Switch 2 avec réduction d'écho et de bruit.",
         "启用带回声消除和降噪门的 Nintendo Switch 2 内置麦克风输入。",
         "エコー・ノイズ抑制付きの Nintendo Switch 2 内蔵マイク入力を有効にします。",
         "Activa la entrada de micrófono integrado de Nintendo Switch 2 con supresión de eco y ruido.",
         "에코 및 노이즈 억제가 포함된 Nintendo Switch 2 내장 마이크 입력을 활성화합니다.",
         "Abilita il microfono integrato Nintendo Switch 2 con soppressione eco e rumore.",
         "Ativa o microfone integrado do Nintendo Switch 2 com supressão de eco e ruído.",
         "इको और शोर दमन के साथ Nintendo Switch 2 का इनबिल्ट माइक्रोफ़ोन इनपुट सक्रिय करता है।"});

    add(Settings::values.mic_gain.Id(),
        {"Microphone Gain",
         "Усиление микрофона",
         "تضخيم الميكروفون",
         "Mikrofonverstärkung",
         "Gain du microphone",
         "麦克风增益",
         "マイクゲイン",
         "Ganancia del micrófono",
         "마이크 게인",
         "Guadagno microfono",
         "Ganho do microfone",
         "माइक्रोफ़ोन गेन"},
        {"Adjusts built-in microphone input gain (0% to 200%).",
         "Регулирует уровень усиления встроенного микрофона (от 0% до 200%).",
         "يضبط مستوى تضخيم إدخال الميكروفون المدمج (من 0% إلى 200%).",
         "Passt die Eingangsverstärkung des eingebauten Mikrofons an (0% bis 200%).",
         "Règle le gain d'entrée du microphone intégré (0 % à 200 %).",
         "调节内置麦克风输入增益（0% 至 200%）。",
         "内蔵マイクの入力ゲインを調整します（0% - 200%）。",
         "Ajusta la ganancia de entrada del micrófono integrado (0% a 200%).",
         "내장 마이크 입력 게인을 조정합니다 (0% - 200%).",
         "Regola il guadagno di ingresso del microfono integrato (0% - 200%).",
         "Ajusta o ganho de entrada do microfone integrado (0% a 200%).",
         "इनबिल्ट माइक्रोफ़ोन का इनपुट गेन समायोजित करता है (0% से 200%)।"});

    add(Settings::values.mic_push_to_talk.Id(),
        {"Microphone Push-to-Talk",
         "Режим рации для микрофона (Push-to-Talk)",
         "التحدث بالضغط للميكروفون (Push-to-Talk)",
         "Mikrofon-Sprechtaste (Push-to-Talk)",
         "Microphone Appuyer pour parler (Push-to-Talk)",
         "麦克风按键通话 (Push-to-Talk)",
         "マイク プッシュトゥトーク (Push-to-Talk)",
         "Micrófono pulsar para hablar (Push-to-Talk)",
         "마이크 눌러서 말하기 (Push-to-Talk)",
         "Microfono premi per parlare (Push-to-Talk)",
         "Microfone pressionar para falar (Push-to-Talk)",
         "माइक्रोफ़ोन पुश-टू-टॉक (Push-to-Talk)"},
        {"Transmits microphone audio only while the Push-to-Talk / C button is held.",
         "Передаёт звук с микрофона только при удержании кнопки Push-to-Talk / C.",
         "يرسل صوت الميكروفون فقط أثناء الضغط المستمر على زر التحدث / C.",
         "Überträgt Mikrofon-Audio nur, solange die Push-to-Talk- / C-Taste gedrückt wird.",
         "Transmet l'audio du microphone uniquement lorsque le bouton Push-to-Talk / C est maintenu.",
         "仅在按住按键通话 / C 键时传输麦克风音频。",
         "プッシュトゥトーク / C ボタンを押している間のみマイク音声を送信します。",
         "Transmite audio del micrófono solo mientras se mantiene pulsado el botón Push-to-Talk / C.",
         "푸시 투 토크 / C 버튼을 누르고 있는 동안에만 마이크 오디오를 전송합니다.",
         "Trasmette l'audio del microfono solo mentre viene tenuto premuto il tasto Push-to-Talk / C.",
         "Transmite o áudio do microfone apenas enquanto o botão Push-to-Talk / C estiver pressionado.",
         "केवल Push-to-Talk / C बटन दबाए रखने पर ही माइक्रोफ़ोन ऑडियो भेजता है।"});

    add(Settings::values.joycon2_mouse_hand.Id(),
        {"Joy-Con 2 Optical Mouse Hand",
         "Рука оптической мыши Joy-Con 2",
         "يد الماوس البصري Joy-Con 2",
         "Joy-Con 2 Optische Maus-Hand",
         "Main souris optique Joy-Con 2",
         "Joy-Con 2 光学鼠标手持侧",
         "Joy-Con 2 光学マウスの左右設定",
         "Mano del ratón óptico Joy-Con 2",
         "Joy-Con 2 광학 마우스 손 방향",
         "Mano mouse ottico Joy-Con 2",
         "Mão do mouse óptico Joy-Con 2",
         "Joy-Con 2 ऑप्टिकल माउस हाथ"},
        {"Selects which Joy-Con 2 optical mouse sensor receives desktop mouse movement (Right, Left, or Dual).",
         "Выбирает, какой Joy-Con 2 получает движения мыши (Правый, Левый или Оба).",
         "يحدد أي مستشعر بصري لـ Joy-Con 2 يستقبل حركة الماوس (الأيمن، الأيسر، أو كلاهما).",
         "Wählt, welcher optische Joy-Con 2-Sensor Mausbewegungen empfängt (Rechts, Links oder Beide).",
         "Sélectionne quel capteur optique Joy-Con 2 reçoit les mouvements de la souris (Droit, Gauche ou Double).",
         "选择接收桌面鼠标移动的 Joy-Con 2 光学传感器（右侧、左侧或双侧）。",
         "デスクトップのマウス移動を受け取る Joy-Con 2 光学センサー（右、左、両方）を選択します。",
         "Selecciona qué sensor óptico Joy-Con 2 recibe el movimiento del ratón (Derecho, Izquierdo o Doble).",
         "데스크톱 마우스 이동을 수신할 Joy-Con 2 광학 센서를 선택합니다 (오른쪽, 왼쪽 또는 양쪽).",
         "Seleziona quale sensore ottico Joy-Con 2 riceve i movimenti del mouse (Destro, Sinistro o Doppio).",
         "Seleciona qual sensor óptico Joy-Con 2 recebe os movimentos do mouse (Direito, Esquerdo ou Ambos).",
         "चुनता है कि कौन सा Joy-Con 2 ऑप्टिकल सेंसर माउस की गति प्राप्त करे (दायां, बायां या दोनों)।"});

    add(Settings::values.joycon2_mouse_sensitivity.Id(),
        {"Joy-Con 2 Mouse Sensitivity",
         "Чувствительность мыши Joy-Con 2",
         "حساسية ماوس Joy-Con 2",
         "Joy-Con 2 Mausempfindlichkeit",
         "Sensibilité souris Joy-Con 2",
         "Joy-Con 2 鼠标灵敏度",
         "Joy-Con 2 マウス感度",
         "Sensibilidad del ratón Joy-Con 2",
         "Joy-Con 2 마우스 감도",
         "Sensibilità mouse Joy-Con 2",
         "Sensibilidade do mouse Joy-Con 2",
         "Joy-Con 2 माउस संवेदनशीलता"},
        {"Adjusts optical sensor DPI sensitivity scaling for Joy-Con 2 mouse mode (10% to 400%).",
         "Регулирует масштаб чувствительности оптического датчика Joy-Con 2 (от 10% до 400%).",
         "يضبط مقياس حساسية DPI للمستشعر البصري في وضع ماوس Joy-Con 2 (من 10% إلى 400%).",
         "Passt die DPI-Empfindlichkeit des optischen Joy-Con 2-Sensors an (10% bis 400%).",
         "Ajuste la sensibilité DPI du capteur optique Joy-Con 2 (10 % à 400 %).",
         "调节 Joy-Con 2 鼠标模式的光学传感器 DPI 灵敏度缩放（10% 至 400%）。",
         "Joy-Con 2 マウスモードの光学センサー DPI 感度を調整します（10% - 400%）。",
         "Ajusta la sensibilidad DPI del sensor óptico para el modo ratón Joy-Con 2 (10% a 400%).",
         "Joy-Con 2 마우스 모드의 광학 센서 DPI 감도를 조정합니다 (10% - 400%).",
         "Regola la sensibilità DPI del sensore ottico per la modalità mouse Joy-Con 2 (10% - 400%).",
         "Ajusta a sensibilidade DPI do sensor óptico para o modo mouse Joy-Con 2 (10% a 400%).",
         "Joy-Con 2 माउस मोड के लिए ऑप्टिकल सेंसर DPI संवेदनशीलता को समायोजित करता है (10% से 400%)।"});
}

inline void AppendSwitch2ComboboxTranslations(ComboboxTranslationMap* translations, QObject*) {
    using namespace Settings;

    translations->insert({EnumMetadata<ConsoleHardwareMode>::Index(), {
        {static_cast<u32>(ConsoleHardwareMode::Auto), S2Lang12({
            "Auto (Detect from Title)",
            "Авто (определение по игре)",
            "تلقائي (تحديد حسب اللعبة)",
            "Automatisch (nach Spiel erkennen)",
            "Automatique (détection par jeu)",
            "自动（按游戏识别）",
            "自動（タイトルから検出）",
            "Automático (detectar por juego)",
            "자동 (게임별 감지)",
            "Automatico (rileva dal gioco)",
            "Automático (detectar por jogo)",
            "ऑटो (गेम के अनुसार पहचानें)"})},
        {static_cast<u32>(ConsoleHardwareMode::Switch1), QStringLiteral("Nintendo Switch")},
        {static_cast<u32>(ConsoleHardwareMode::Switch2Ounce), S2Lang12({
            "Nintendo Switch 2 (Ounce Hardware)",
            "Nintendo Switch 2 (поколение Ounce)",
            "Nintendo Switch 2 (عتاد Ounce)",
            "Nintendo Switch 2 (Ounce-Hardware)",
            "Nintendo Switch 2 (matériel Ounce)",
            "Nintendo Switch 2（Ounce 硬件）",
            "Nintendo Switch 2（Ounce ハードウェア）",
            "Nintendo Switch 2 (hardware Ounce)",
            "Nintendo Switch 2 (Ounce 하드웨어)",
            "Nintendo Switch 2 (hardware Ounce)",
            "Nintendo Switch 2 (hardware Ounce)",
            "Nintendo Switch 2 (Ounce हार्डवेयर)"})},
    }});

    translations->insert({EnumMetadata<Nx2DlssMode>::Index(), {
        {static_cast<u32>(Nx2DlssMode::Auto), S2Lang12({
            "Auto (Recommended)",
            "Авто (рекомендуется)",
            "تلقائي (موصى به)",
            "Automatisch (Empfohlen)",
            "Automatique (Recommandé)",
            "自动（推荐）",
            "自動（推奨）",
            "Automático (Recomendado)",
            "자동 (권장)",
            "Automatico (Consigliato)",
            "Automático (Recomendado)",
            "ऑटो (अनुशंसित)"})},
        {static_cast<u32>(Nx2DlssMode::Off), S2Lang12({
            "Off (Native Resolution)",
            "Выкл. (родное разрешение)",
            "إيقاف (الدقة الأصلية)",
            "Aus (Native Auflösung)",
            "Désactivé (Résolution native)",
            "关闭（原生分辨率）",
            "オフ（ネイティブ解像度）",
            "Desactivado (Resolución nativa)",
            "끄기 (네이티브 해상도)",
            "Disattivato (Risoluzione nativa)",
            "Desativado (Resolução nativa)",
            "बंद (मूल रिज़ॉल्यूशन)"})},
        {static_cast<u32>(Nx2DlssMode::Quality), S2Lang12({
            "FSR 3.1 / Quality",
            "FSR 3.1 / Качество",
            "FSR 3.1 / جودة",
            "FSR 3.1 / Qualität",
            "FSR 3.1 / Qualité",
            "FSR 3.1 / 质量",
            "FSR 3.1 / 品質",
            "FSR 3.1 / Calidad",
            "FSR 3.1 / 품질",
            "FSR 3.1 / Qualità",
            "FSR 3.1 / Qualidade",
            "FSR 3.1 / गुणवत्ता"})},
        {static_cast<u32>(Nx2DlssMode::Balanced), S2Lang12({
            "XeSS / Balanced",
            "XeSS / Баланс",
            "XeSS / متوازن",
            "XeSS / Ausgewogen",
            "XeSS / Équilibré",
            "XeSS / 平衡",
            "XeSS / バランス",
            "XeSS / Equilibrado",
            "XeSS / 균형",
            "XeSS / Bilanciato",
            "XeSS / Equilibrado",
            "XeSS / संतुलित"})},
        {static_cast<u32>(Nx2DlssMode::Performance), S2Lang12({
            "Host DLSS / Performance",
            "Хост DLSS / Производительность",
            "DLSS المضيف / الأداء",
            "Host-DLSS / Leistung",
            "DLSS hôte / Performances",
            "主机 DLSS / 性能",
            "ホスト DLSS / パフォーマンス",
            "DLSS del host / Rendimiento",
            "호스트 DLSS / 성능",
            "DLSS host / Prestazioni",
            "DLSS do host / Desempenho",
            "होस्ट DLSS / प्रदर्शन"})},
    }});

    translations->insert({EnumMetadata<Nx2RefreshRate>::Index(), {
        {static_cast<u32>(Nx2RefreshRate::Auto), S2Lang12({
            "Auto", "Авто", "تلقائي", "Automatisch", "Automatique", "自动", "自動",
            "Automático", "자동", "Automatico", "Automático", "ऑटो"})},
        {static_cast<u32>(Nx2RefreshRate::Hz60), S2Lang12({
            "60 Hz", "60 Гц", "60 هرتز", "60 Hz", "60 Hz", "60 Hz", "60 Hz",
            "60 Hz", "60 Hz", "60 Hz", "60 Hz", "60 Hz"})},
        {static_cast<u32>(Nx2RefreshRate::Hz120), S2Lang12({
            "120 Hz (Nintendo Switch 2)",
            "120 Гц (Nintendo Switch 2)",
            "120 هرتز (Nintendo Switch 2)",
            "120 Hz (Nintendo Switch 2)",
            "120 Hz (Nintendo Switch 2)",
            "120 Hz (Nintendo Switch 2)",
            "120 Hz (Nintendo Switch 2)",
            "120 Hz (Nintendo Switch 2)",
            "120 Hz (Nintendo Switch 2)",
            "120 Hz (Nintendo Switch 2)",
            "120 Hz (Nintendo Switch 2)",
            "120 Hz (Nintendo Switch 2)"})},
    }});

    translations->insert({EnumMetadata<Nx2CpuTopology>::Index(), {
        {static_cast<u32>(Nx2CpuTopology::Auto), S2Lang12({
            "Auto", "Авто", "تلقائي", "Automatisch", "Automatique", "自动", "自動",
            "Automático", "자동", "Automatico", "Automático", "ऑटो"})},
        {static_cast<u32>(Nx2CpuTopology::Switch1_4Core), S2Lang12({
            "4 Cores (Nintendo Switch)",
            "4 ядра (Nintendo Switch)",
            "4 أنوية (Nintendo Switch)",
            "4 Kerne (Nintendo Switch)",
            "4 coeurs (Nintendo Switch)",
            "4 核 (Nintendo Switch)",
            "4 コア (Nintendo Switch)",
            "4 núcleos (Nintendo Switch)",
            "4 코어 (Nintendo Switch)",
            "4 core (Nintendo Switch)",
            "4 núcleos (Nintendo Switch)",
            "4 कोर (Nintendo Switch)"})},
        {static_cast<u32>(Nx2CpuTopology::Switch2_6Core), S2Lang12({
            "6 Game Cores (Nintendo Switch 2)",
            "6 игровых ядер (Nintendo Switch 2)",
            "6 أنوية ألعاب (Nintendo Switch 2)",
            "6 Spielkerne (Nintendo Switch 2)",
            "6 coeurs jeu (Nintendo Switch 2)",
            "6 游戏核 (Nintendo Switch 2)",
            "6 ゲームコア (Nintendo Switch 2)",
            "6 núcleos de juego (Nintendo Switch 2)",
            "6 게임 코어 (Nintendo Switch 2)",
            "6 core di gioco (Nintendo Switch 2)",
            "6 núcleos de jogo (Nintendo Switch 2)",
            "6 गेम कोर (Nintendo Switch 2)"})},
        {static_cast<u32>(Nx2CpuTopology::Switch2_8Core), S2Lang12({
            "8 Full Cores (Nintendo Switch 2)",
            "8 полных ядер (Nintendo Switch 2)",
            "8 أنوية كاملة (Nintendo Switch 2)",
            "8 volle Kerne (Nintendo Switch 2)",
            "8 coeurs complets (Nintendo Switch 2)",
            "8 全核 (Nintendo Switch 2)",
            "8 フルコア (Nintendo Switch 2)",
            "8 núcleos completos (Nintendo Switch 2)",
            "8 전체 코어 (Nintendo Switch 2)",
            "8 core completi (Nintendo Switch 2)",
            "8 núcleos completos (Nintendo Switch 2)",
            "8 पूर्ण कोर (Nintendo Switch 2)"})},
    }});

    translations->insert({EnumMetadata<JoyCon2MouseHand>::Index(), {
        {static_cast<u32>(JoyCon2MouseHand::Right), S2Lang12({
            "Right Joy-Con 2", "Правый Joy-Con 2", "Joy-Con 2 الأيمن", "Rechter Joy-Con 2",
            "Joy-Con 2 droit", "右侧 Joy-Con 2", "右 Joy-Con 2", "Joy-Con 2 derecho",
            "오른쪽 Joy-Con 2", "Joy-Con 2 destro", "Joy-Con 2 direito", "दायां Joy-Con 2"})},
        {static_cast<u32>(JoyCon2MouseHand::Left), S2Lang12({
            "Left Joy-Con 2", "Левый Joy-Con 2", "Joy-Con 2 الأيسر", "Linker Joy-Con 2",
            "Joy-Con 2 gauche", "左侧 Joy-Con 2", "左 Joy-Con 2", "Joy-Con 2 izquierdo",
            "왼쪽 Joy-Con 2", "Joy-Con 2 sinistro", "Joy-Con 2 esquerdo", "बायां Joy-Con 2"})},
        {static_cast<u32>(JoyCon2MouseHand::Both), S2Lang12({
            "Dual Joy-Con 2", "Оба Joy-Con 2", "كلا Joy-Con 2", "Beide Joy-Con 2",
            "Double Joy-Con 2", "双侧 Joy-Con 2", "両方の Joy-Con 2", "Doble Joy-Con 2",
            "양쪽 Joy-Con 2", "Doppio Joy-Con 2", "Ambos Joy-Con 2", "दोनों Joy-Con 2"})},
    }});

    translations->insert({EnumMetadata<MouseMode>::Index(), {
        {static_cast<u32>(MouseMode::Off), S2Lang12({
            "Off", "Выкл.", "إيقاف", "Aus", "Désactivé", "关闭", "オフ",
            "Desactivado", "끄기", "Disattivato", "Desativado", "बंद"})},
        {static_cast<u32>(MouseMode::HidMouse), S2Lang12({
            "HID Mouse", "HID-мышь", "ماوس HID", "HID-Maus", "Souris HID", "HID 鼠标",
            "HID マウス", "Ratón HID", "HID 마우스", "Mouse HID", "Mouse HID", "HID माउस"})},
        {static_cast<u32>(MouseMode::MousePanning), S2Lang12({
            "Mouse Panning", "Панорамирование мышью", "تحريك الكاميرا بالماوس", "Maus-Schwenken",
            "Panoramique souris", "鼠标平移视角", "マウスパンニング", "Movimiento de cámara con ratón",
            "마우스 패닝", "Panoramica mouse", "Panorâmica com mouse", "माउस पैनिंग"})},
        {static_cast<u32>(MouseMode::TouchVirtualCursor), S2Lang12({
            "Touch Virtual Cursor", "Виртуальный сенсорный курсор", "مؤشر اللمس الافتراضي",
            "Virtueller Touch-Cursor", "Curseur tactile virtuel", "虚拟触控光标",
            "仮想タッチカーソル", "Cursor táctil virtual", "가상 터치 커서",
            "Cursore touch virtuale", "Cursor de toque virtual", "वर्चुअल टच कर्सर"})},
        {static_cast<u32>(MouseMode::JoyCon2Mouse), S2Lang12({
            "Joy-Con 2 Optical Mouse", "Оптическая мышь Joy-Con 2", "ماوس Joy-Con 2 البصري",
            "Joy-Con 2 Optische Maus", "Souris optique Joy-Con 2", "Joy-Con 2 光学鼠标",
            "Joy-Con 2 光学マウス", "Ratón óptico Joy-Con 2", "Joy-Con 2 광학 마우스",
            "Mouse ottico Joy-Con 2", "Mouse óptico Joy-Con 2", "Joy-Con 2 ऑप्टिकल माउस"})},
    }});
}

} // namespace ConfigurationShared
