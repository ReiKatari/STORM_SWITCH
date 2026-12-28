<h1 align="center">STORM SWITCH QUICKSTART AND HELP GUIDE</h1>

Official setup and troubleshooting reference for **STORM SWITCH** (Windows and Android).

---

<a id="guide-introduction"></a>
## **Quickstart overview**

- **RU (Русский)**: Для запуска игр в STORM SWITCH требуются ключи расшифровки (`prod.keys`), системная прошивка Nintendo Switch и каталог с образами игр (`NSP`, `XCI`, `NSZ`, `XCZ`). Все операции установки доступны в мастере первоначальной настройки и в разделе **Инструменты -> Установить ключи / прошивку / обновления**.
- **EN (English)**: Running titles in STORM SWITCH requires decryption keys (`prod.keys`), Nintendo Switch system firmware, and a folder containing game images (`NSP`, `XCI`, `NSZ`, `XCZ`). All setup steps are available in the initial setup wizard and under **Tools -> Install keys, firmware, or content**.
- **DE (Deutsch)**: Zum Starten von Spielen in STORM SWITCH werden Entschlüsselungsschlüssel (`prod.keys`), die Nintendo-Switch-Systemfirmware und ein Spieleordner (`NSP`, `XCI`, `NSZ`, `XCZ`) benötigt.
- **FR (Français)**: Pour lancer des jeux dans STORM SWITCH, vous avez besoin des clés de déchiffrement (`prod.keys`), du firmware système Nintendo Switch et d'un dossier contenant vos jeux (`NSP`, `XCI`, `NSZ`, `XCZ`).
- **ES (Español)**: Para ejecutar juegos en STORM SWITCH necesitas claves de descifrado (`prod.keys`), firmware del sistema Nintendo Switch y una carpeta con tus juegos (`NSP`, `XCI`, `NSZ`, `XCZ`).
- **IT (Italiano)**: Per avviare i giochi in STORM SWITCH sono necessarie le chiavi di decrittazione (`prod.keys`), il firmware di sistema Nintendo Switch e una cartella con i giochi (`NSP`, `XCI`, `NSZ`, `XCZ`).
- **PT (Português)**: Para executar jogos no STORM SWITCH são necessárias as chaves de descriptografia (`prod.keys`), o firmware do sistema Nintendo Switch e uma pasta com seus jogos (`NSP`, `XCI`, `NSZ`, `XCZ`).
- **JA (日本語)**: STORM SWITCH でゲームを起動するには、復号鍵 (`prod.keys`)、Nintendo Switch システムファームウェア、およびゲームファイル (`NSP`, `XCI`, `NSZ`, `XCZ`) を保存したフォルダが必要です。
- **KO (한국어)**: STORM SWITCH에서 게임을 실행하려면 복호화 키(`prod.keys`), Nintendo Switch 시스템 펌웨어, 게임 파일(`NSP`, `XCI`, `NSZ`, `XCZ`)이 있는 폴더가 필요합니다.
- **ZH (中文)**: 在 STORM SWITCH 中运行游戏需要解密密钥（`prod.keys`）、Nintendo Switch 系统固件以及存放游戏镜像（`NSP`、`XCI`、`NSZ`、`XCZ`）的目录。
- **HI (हिन्दी)**: STORM SWITCH में गेम चलाने के लिए डिक्रिप्शन कुंजी (`prod.keys`), Nintendo Switch सिस्टम फ़र्मवेयर और गेम फ़ाइलों (`NSP`, `XCI`, `NSZ`, `XCZ`) वाला फ़ोल्डर आवश्यक है।
- **AR (العربية)**: لتشغيل الألعاب في STORM SWITCH يلزم توفر مفاتيح فك التشفير (`prod.keys`) والبرنامج الثابت لنظام Nintendo Switch ومجلد صور الألعاب (`NSP`, `XCI`, `NSZ`, `XCZ`).
- **UK (Українська)**: Для запуску ігор у STORM SWITCH потрібні ключі розшифрування (`prod.keys`), системна прошивка Nintendo Switch та папка з образами ігор (`NSP`, `XCI`, `NSZ`, `XCZ`).
- **VI (Tiếng Việt)**: Để chạy trò chơi trong STORM SWITCH, bạn cần khóa giải mã (`prod.keys`), firmware hệ thống Nintendo Switch và thư mục chứa tệp trò chơi (`NSP`, `XCI`, `NSZ`, `XCZ`).
- **BE (Беларуская)**: Для запуску гульняў у STORM SWITCH патрэбны ключы расшыфроўкі (`prod.keys`), сістэмная прашыўка Nintendo Switch і папка з вобразамі гульняў (`NSP`, `XCI`, `NSZ`, `XCZ`).
- **UR (اردو)**: STORM SWITCH میں گیمز چلانے کے لیے ڈکرپشن کیز (`prod.keys`)، نینٹینڈو سوئچ سسٹم فرم ویئر اور گیم امیجز (`NSP`, `XCI`, `NSZ`, `XCZ`) کا فولڈر درکار ہے۔
- **BN (বাংলা)**: STORM SWITCH-এ গেম চালাতে ডিক্রিপশন কী (`prod.keys`), Nintendo Switch সিস্টেম ফার্মওয়্যার এবং গেম ইমেজ (`NSP`, `XCI`, `NSZ`, `XCZ`) ফোল্ডার প্রয়োজন।

---

<a id="dumping-decryption-keys"></a>
<a id="dumping-prodkeys-and-titlekeys"></a>
## **Decryption keys (`prod.keys` and `title.keys`)**

- **RU**: Извлеките `prod.keys` (и при необходимости `title.keys`) со своей консоли с помощью Lockpick_RCM. В STORM SWITCH откройте **Настройки -> Управление данными -> Установить prod.keys** (или поместите файл в каталог `keys/` папки данных эмулятора) и перезапустите приложение.
- **EN**: Dump `prod.keys` (and optionally `title.keys`) from your own console using Lockpick_RCM. In STORM SWITCH, open **Settings -> Manage Data -> Install prod.keys** (or place the file into the `keys/` subdirectory of the STORM SWITCH user data folder) and restart the app.
- **DE**: Erstelle `prod.keys` mit Lockpick_RCM von deiner Konsole und installiere die Datei über **Einstellungen -> Daten verwalten -> prod.keys installieren** (oder kopiere sie in den Ordner `keys/`).
- **FR**: Extrayez `prod.keys` depuis votre console avec Lockpick_RCM puis importez le fichier via **Paramètres -> Gérer les données -> Installer prod.keys** (ou placez-le dans `keys/`).
- **ES**: Extrae `prod.keys` de tu consola con Lockpick_RCM e instálalo desde **Ajustes -> Gestionar datos -> Instalar prod.keys** (o cópialo en la carpeta `keys/`).
- **IT**: Estrai `prod.keys` dalla tua console tramite Lockpick_RCM e installalo da **Impostazioni -> Gestisci dati -> Installa prod.keys** (oppure copialo nella cartella `keys/`).
- **PT**: Extraia `prod.keys` do seu console usando Lockpick_RCM e instale via **Configurações -> Gerenciar dados -> Instalar prod.keys** (ou copie para a pasta `keys/`).
- **JA**: Lockpick_RCM で本体から `prod.keys` を抽出し、**設定 -> データ管理 -> prod.keys をインストール** から読み込むか `keys/` フォルダに配置してください。
- **KO**: Lockpick_RCM으로 콘솔에서 `prod.keys`를 추출한 뒤 **설정 -> 데이터 관리 -> prod.keys 설치**에서 설치하거나 `keys/` 폴더에 복사하세요.
- **ZH**: 使用 Lockpick_RCM 从主机导出 `prod.keys`，然后在 **设置 -> 管理数据 -> 安装 prod.keys** 中导入，或将其放入 `keys/` 目录后重启。
- **HI**: अपनी कंसोल से Lockpick_RCM द्वारा `prod.keys` निकालें और **सेटिंग्स -> डेटा प्रबंधन -> prod.keys इंस्टॉल करें** से इंस्टॉल करें या `keys/` फ़ोल्डर में रखें।

---

<a id="dumping-system-firmware"></a>
## **System firmware**

- **RU**: Системная прошивка требуется для корректного отображения системных шрифтов, апплетов (Mii, клавиатура) и запуска игр с проверкой версии ОС. Извлеките архив прошивки (`.zip` с файлами `.nca`) со своей консоли через TegraExplorer и установите через **Управление данными -> Установить прошивку**.
- **EN**: System firmware is required for system fonts, applets (Mii editor, software keyboard), and titles that check OS components. Dump firmware (`.zip` archive containing `.nca` files) from your console via TegraExplorer and install it under **Manage Data -> Install Firmware**.
- **DE**: Die Systemfirmware wird für Systemschriftarten, Applets und Spiele mit OS-Prüfung benötigt. Installiere das `.zip`-Archiv der Firmware unter **Daten verwalten -> Firmware installieren**.
- **FR**: Le firmware système est nécessaire pour les polices système, les applets et les jeux qui vérifient l'OS. Installez l'archive `.zip` via **Gérer les données -> Installer le firmware**.
- **ES**: El firmware del sistema es necesario para fuentes, applets y juegos que validan el sistema operativo. Instala el archivo `.zip` desde **Gestionar datos -> Instalar firmware**.
- **IT**: Il firmware di sistema è richiesto per font, applet e titoli che verificano il sistema operativo. Installa l'archivio `.zip` in **Gestisci dati -> Installa firmware**.
- **PT**: O firmware do sistema é necessário para fontes, applets e jogos que verificam o sistema operacional. Instale o arquivo `.zip` em **Gerenciar dados -> Instalar firmware**.
- **JA**: システムフォントやアプレット、OS 検証を行うタイトルにはシステムファームウェアが必要です。`.zip` アーカイブを **データ管理 -> ファームウェアをインストール** から導入してください。
- **KO**: 시스템 글꼴, 애플릿 및 OS 검사가 필요한 게임에는 시스템 펌웨어가 필요합니다. `.zip` 아카이브를 **데이터 관리 -> 펌웨어 설치**에서 설치하세요.
- **ZH**: 系统字体、小程序以及检测系统组件的游戏需要安装系统固件。请在 **管理数据 -> 安装固件** 中选择包含 `.nca` 文件的 `.zip` 固件包。
- **HI**: सिस्टम फ़ॉन्ट, ऐप्लेट और OS जाँच वाले गेम के लिए सिस्टम फ़र्मवेयर आवश्यक है। **डेटा प्रबंधन -> फ़र्मवेयर इंस्टॉल करें** से `.zip` फ़र्मवेयर इंस्टॉल करें।

---

<a id="dumping-games"></a>
## **Adding game folders**

- **RU**: Разместите дампы игр (`NSP`, `XCI`, `NSZ`, `XCZ`) в отдельном каталоге и выберите его в мастере настройки или через **Настройки -> Папки игр -> Добавить папку**. Поддерживается глубокое сканирование подкаталогов.
- **EN**: Place your game dumps (`NSP`, `XCI`, `NSZ`, `XCZ`) in a dedicated directory and select it during initial setup or via **Settings -> Manage Game Folders -> Add Folder**. Deep subfolder scanning is supported.
- **DE**: Lege deine Spiele-Dumps (`NSP`, `XCI`, `NSZ`, `XCZ`) in einem Ordner ab und füge ihn unter **Spieleordner verwalten** hinzu.
- **FR**: Placez vos dumps de jeux (`NSP`, `XCI`, `NSZ`, `XCZ`) dans un dossier dédié et ajoutez-le depuis **Gérer les dossiers de jeux**.
- **ES**: Coloca tus volcados de juegos (`NSP`, `XCI`, `NSZ`, `XCZ`) en una carpeta dedicada y agrégala en **Gestionar carpetas de juegos**.
- **IT**: Inserisci i dump dei giochi (`NSP`, `XCI`, `NSZ`, `XCZ`) in una cartella dedicata e aggiungila in **Gestisci cartelle giochi**.
- **PT**: Coloque seus dumps de jogos (`NSP`, `XCI`, `NSZ`, `XCZ`) em uma pasta dedicada e adicione-a em **Gerenciar pastas de jogos**.
- **JA**: ゲームデータ (`NSP`, `XCI`, `NSZ`, `XCZ`) を専用フォルダにまとめ、**ゲームフォルダ管理** から追加してください。
- **KO**: 게임 덤프(`NSP`, `XCI`, `NSZ`, `XCZ`)를 전용 폴더에 넣고 **게임 폴더 관리**에서 추가하세요.
- **ZH**: 将游戏镜像（`NSP`、`XCI`、`NSZ`、`XCZ`）放入专用文件夹，并在 **管理游戏文件夹** 中添加该目录。
- **HI**: अपने गेम डंप (`NSP`, `XCI`, `NSZ`, `XCZ`) को एक फ़ोल्डर में रखें और **गेम फ़ोल्डर प्रबंधित करें** से जोड़ें।

---

<a id="dumping-installed-updates"></a>
## **Installing game updates and DLC**

- **RU**: Чтобы установить патчи и дополнения (DLC) в формате `.nsp`, откройте **Управление данными -> Установить контент игры** (на ПК: **Файл -> Установить файлы в NAND**) и выберите один или несколько файлов обновлений/DLC.
- **EN**: To install game updates and DLC in `.nsp` format, open **Manage Data -> Install Game Content** (on Desktop: **File -> Install Files to NAND**) and select one or more update/DLC files.
- **DE**: Installiere Updates und DLCs im `.nsp`-Format über **Daten verwalten -> Spielinhalte installieren** (PC: **Datei -> Dateien in NAND installieren**).
- **FR**: Installez les mises à jour et DLC au format `.nsp` via **Gérer les données -> Installer du contenu de jeu** (PC : **Fichier -> Installer des fichiers dans la NAND**).
- **ES**: Instala actualizaciones y DLC en formato `.nsp` desde **Gestionar datos -> Instalar contenido de juego** (PC: **Archivo -> Instalar archivos en NAND**).
- **IT**: Installa aggiornamenti e DLC in formato `.nsp` tramite **Gestisci dati -> Installa contenuti di gioco** (PC: **File -> Installa file nella NAND**).
- **PT**: Instale atualizações e DLCs no formato `.nsp` em **Gerenciar dados -> Instalar conteúdo do jogo** (PC: **Arquivo -> Instalar arquivos na NAND**).
- **JA**: `.nsp` 形式のアップデートや DLC は、**データ管理 -> ゲームコンテンツをインストール**（PC: **ファイル -> NAND にインストール**）から導入できます。
- **KO**: `.nsp` 형식의 업데이트 및 DLC는 **데이터 관리 -> 게임 콘텐츠 설치**(PC: **파일 -> NAND에 파일 설치**)에서 설치하세요.
- **ZH**: 在 **管理数据 -> 安装游戏内容**（桌面版：**文件 -> 安装文件到 NAND**）中选择 `.nsp` 更新补丁或 DLC 文件即可安装。
- **HI**: `.nsp` प्रारूप में अपडेट और DLC इंस्टॉल करने के लिए **डेटा प्रबंधन -> गेम सामग्री इंस्टॉल करें** खोलें।

---

<a id="dumping-physical-titles-game-cards"></a>
<a id="dumping-digital-titles-eshop"></a>
## **Verifying and redumping cartridges or digital titles**

- **RU**: Ошибка зашифрованного образа означает повреждённый дамп или несовпадение ключей. Сделайте повторный дамп картриджа (`XCI`) или цифровой копии (`NSP`) со своей консоли с помощью nxdumptool, убедитесь в целостности файла и обновите `prod.keys` до актуальной версии прошивки.
- **EN**: An encrypted ROM error indicates a corrupted dump or outdated keys. Redump your physical game card (`XCI`) or digital title (`NSP`) from your own console using nxdumptool, verify file integrity, and update `prod.keys` to match your firmware version.
- **DE**: Ein Fehler wegen verschlüsselter ROMs deutet auf einen beschädigten Dump oder veraltete Schlüssel hin. Erstelle den Dump mit nxdumptool neu und aktualisiere `prod.keys`.
- **FR**: Une erreur de ROM chiffrée indique un dump corrompu ou des clés obsolètes. Réextrayez votre cartouche (`XCI`) ou titre numérique (`NSP`) avec nxdumptool et mettez à jour `prod.keys`.
- **ES**: Un error de ROM cifrada indica un volcado dañado o claves desactualizadas. Vuelve a volcar tu cartucho (`XCI`) o título digital (`NSP`) con nxdumptool y actualiza `prod.keys`.
- **IT**: Un errore di ROM crittografata indica un dump danneggiato o chiavi obsolete. Esegui nuovamente il dump della cartuccia (`XCI`) o del titolo digitale (`NSP`) con nxdumptool e aggiorna `prod.keys`.
- **PT**: Um erro de ROM criptografada indica um dump corrompido ou chaves desatualizadas. Refaça o dump do cartucho (`XCI`) ou título digital (`NSP`) com nxdumptool e atualize `prod.keys`.
- **JA**: 暗号化 ROM エラーは破損したダンプまたは古い鍵が原因です。nxdumptool でゲームカード (`XCI`) やデジタル版 (`NSP`) を再抽出し、`prod.keys` を最新にしてください。
- **KO**: 암호화된 ROM 오류는 손상된 덤프 또는 구버전 키 때문입니다. nxdumptool로 게임 카드(`XCI`) 또는 디지털 타이틀(`NSP`)을 다시 덤프하고 `prod.keys`를 최신으로 갱신하세요.
- **ZH**: 加密镜像错误通常表示转储损坏或密钥过旧。请使用 nxdumptool 重新导出卡带（`XCI`）或数字版游戏（`NSP`），并更新 `prod.keys`。
- **HI**: एन्क्रिप्टेड ROM त्रुटि क्षतिग्रस्त डंप या पुरानी कुंजी का संकेत है। nxdumptool से अपना गेम कार्ड (`XCI`) या डिजिटल टाइटल (`NSP`) पुनः डंप करें और `prod.keys` अपडेट करें।

---

<a id="mali-g57-low-ram-tuning"></a>
## **Performance optimization (1X-6X scaling, 60 FPS and mobile Mali-G57 / SM-A075F tuning)**

- **RU**: STORM SWITCH включает автоматическую адаптацию под мобильные GPU начального и среднего класса (включая **ARM Mali-G57 MC2 / Samsung Galaxy A07 SM-A075F** с 3.5-4 ГБ ОЗУ): включается режим ограниченного бюджета VRAM/ОЗУ, быстрая декомпрессия текстур и тепловой троттлинг без сброса кадров. Для настольных ПК и флагманов Android доступны масштабирование **1X-6X**, **AMD FSR 3.1 / CAS / OmniScale HQ**, асинхронная компиляция шейдеров и база автопрофилей **GameFix Database**.
- **EN**: STORM SWITCH automatically tunes memory and thermal profiles for budget and mid-range mobile GPUs (including **ARM Mali-G57 MC2 / Samsung Galaxy A07 SM-A075F** with 3.5-4 GB RAM), capping texture cache footprint and preventing thermal spikes. Desktop and flagship mobile devices support **1X-6X** resolution scaling, **AMD FSR 3.1 / CAS / OmniScale HQ**, asynchronous shader compilation, and automatic per-game tuning via **GameFix Database**.
