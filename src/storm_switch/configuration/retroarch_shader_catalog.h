// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include <QAbstractItemView>
#include <QColor>
#include <QComboBox>
#include <QDialog>
#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QLocale>
#include <QMouseEvent>
#include <QObject>
#include <QPainter>
#include <QPainterPath>
#include <QPoint>
#include <QPushButton>
#include <QRect>
#include <QScreen>
#include <QSettings>
#include <QSize>
#include <QSizePolicy>
#include <QString>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include "common/settings.h"
#include "common/settings_enums.h"
#include "qt_common/config/uisettings.h"
#include "storm_switch/common/storm_lang.h"

namespace StormShaders {

inline bool IsRussianLang() {
    std::string lang = UISettings::values.language.GetValue();
    if (lang.empty()) {
        lang = QLocale::system().name().toStdString();
    }
    return lang.rfind("ru", 0) == 0;
}

struct RetroArchShaderEntry {
    const char* id;
    const char* short_name;
    const char* category_ru;
    const char* category_en;
    const char* name_ru;
    const char* name_en;
    Settings::ScalingFilter mapped_filter;
    int fsr_sharpness;
};

inline const std::vector<RetroArchShaderEntry>& GetRetroArchShaderCatalog() {
    static const std::vector<RetroArchShaderEntry> kCatalog = {
        // 0. Default / None
        {"none", "None",
         "🚫 0. Без шейдера (Стандартный рендер)",
         "🚫 0. No Shader (Standard Native Output)",
         "Без шейдера (Чистый рендер - По умолчанию)",
         "None (Clean Native Render - Default)",
         Settings::ScalingFilter::Bilinear, 80},

        // 1..15. CRT & Scanlines
        {"crt-royale", "CRT-Royale",
         "📺 1. ЭЛТ-мониторы, кинескопы и аркадные экраны (CRT and Scanlines)",
         "📺 1. CRT Monitors, Phosphor & Arcade Screens (CRT and Scanlines)",
         "CRT-Royale (Апертурная решётка Sony Trinitron + галация фосфора)",
         "CRT-Royale (Sony Trinitron Aperture Grille + Phosphor Halation)",
         Settings::ScalingFilter::Bilinear, 80},
        {"crt-guest-advanced", "CRT-Guest",
         "📺 1. ЭЛТ-мониторы, кинескопы и аркадные экраны (CRT and Scanlines)",
         "📺 1. CRT Monitors, Phosphor & Arcade Screens (CRT and Scanlines)",
         "CRT-Guest-Advanced (Эталонный мультисистемный ЭЛТ с теневой маской)",
         "CRT-Guest-Advanced (Reference Multi-System Shadow Mask CRT)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"crt-geom", "CRT-Geom",
         "📺 1. ЭЛТ-мониторы, кинескопы и аркадные экраны (CRT and Scanlines)",
         "📺 1. CRT Monitors, Phosphor & Arcade Screens (CRT and Scanlines)",
         "CRT-Geom (Выпуклый кинескоп + субпиксельный люминофор)",
         "CRT-Geom (Curved Glass Tube + Subpixel Phosphor)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"crt-lottes", "CRT-Lottes",
         "📺 1. ЭЛТ-мониторы, кинескопы и аркадные экраны (CRT and Scanlines)",
         "📺 1. CRT Monitors, Phosphor & Arcade Screens (CRT and Scanlines)",
         "CRT-Lottes (Аркадный монитор Тимоти Лоттеса + Bloom)",
         "CRT-Lottes (Timothy Lottes Arcade Cabinet Monitor + Bloom)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"crt-mattias", "CRT-Mattias",
         "📺 1. ЭЛТ-мониторы, кинескопы и аркадные экраны (CRT and Scanlines)",
         "📺 1. CRT Monitors, Phosphor & Arcade Screens (CRT and Scanlines)",
         "CRT-Mattias (Винтажный ЭЛТ-телевизор 80-х с тёплым свечением)",
         "CRT-Mattias (Vintage 80s Warm Glow CRT TV)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"crt-easymode", "CRT-Easymode",
         "📺 1. ЭЛТ-мониторы, кинескопы и аркадные экраны (CRT and Scanlines)",
         "📺 1. CRT Monitors, Phosphor & Arcade Screens (CRT and Scanlines)",
         "CRT-Easymode (Чёткий плоский ЭЛТ без геометрических искажений)",
         "CRT-Easymode (Sharp Flat CRT without Geometry Distortion)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"crt-aperture", "CRT-Aperture",
         "📺 1. ЭЛТ-мониторы, кинескопы и аркадные экраны (CRT and Scanlines)",
         "📺 1. CRT Monitors, Phosphor & Arcade Screens (CRT and Scanlines)",
         "CRT-Aperture (Яркая апертурная маска японских мониторов)",
         "CRT-Aperture (Bright Japanese Monitor Aperture Mask)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"crt-caligari", "CRT-Caligari",
         "📺 1. ЭЛТ-мониторы, кинескопы и аркадные экраны (CRT and Scanlines)",
         "📺 1. CRT Monitors, Phosphor & Arcade Screens (CRT and Scanlines)",
         "CRT-Caligari (Мягкое свечение субпиксельных пятен фосфора)",
         "CRT-Caligari (Soft Subpixel Phosphor Spot Blending)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"crt-hyllian", "CRT-Hyllian",
         "📺 1. ЭЛТ-мониторы, кинескопы и аркадные экраны (CRT and Scanlines)",
         "📺 1. CRT Monitors, Phosphor & Arcade Screens (CRT and Scanlines)",
         "CRT-Hyllian (Резкий BVM-профиль с чистыми сканлайнами)",
         "CRT-Hyllian (Sharp BVM Profile with Clean Scanlines)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"crt-yeetron", "CRT-Yeetron",
         "📺 1. ЭЛТ-мониторы, кинескопы и аркадные экраны (CRT and Scanlines)",
         "📺 1. CRT Monitors, Phosphor & Arcade Screens (CRT and Scanlines)",
         "CRT-Yeetron (Пиксель-точные сканлайны для HD/4K дисплеев)",
         "CRT-Yeetron (Pixel-Exact Scanlines for HD/4K Displays)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"crt-consumer", "CRT-Consumer",
         "📺 1. ЭЛТ-мониторы, кинескопы и аркадные экраны (CRT and Scanlines)",
         "📺 1. CRT Monitors, Phosphor & Arcade Screens (CRT and Scanlines)",
         "CRT-Consumer (Домашний аналоговый телевизор 90-х)",
         "CRT-Consumer (90s Consumer Analog TV)",
         Settings::ScalingFilter::Bilinear, 80},
        {"crt-sony-pvm-20l4", "Sony PVM-20L4",
         "📺 1. ЭЛТ-мониторы, кинескопы и аркадные экраны (CRT and Scanlines)",
         "📺 1. CRT Monitors, Phosphor & Arcade Screens (CRT and Scanlines)",
         "Sony Trinitron PVM-20L4 (Профессиональный студийный видеомонитор 800 TVL)",
         "Sony Trinitron PVM-20L4 (Pro Broadcast Video Monitor 800 TVL)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"crt-nec-xm29", "NEC XM29+",
         "📺 1. ЭЛТ-мониторы, кинескопы и аркадные экраны (CRT and Scanlines)",
         "📺 1. CRT Monitors, Phosphor & Arcade Screens (CRT and Scanlines)",
         "NEC MultiSync XM29 Plus (Эталонный аркадный RGB-монитор)",
         "NEC MultiSync XM29 Plus (Reference Arcade RGB Monitor)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"zfast-crt", "ZFast-CRT",
         "📺 1. ЭЛТ-мониторы, кинескопы и аркадные экраны (CRT and Scanlines)",
         "📺 1. CRT Monitors, Phosphor & Arcade Screens (CRT and Scanlines)",
         "ZFast-CRT (Сверхбыстрый лёгкий ЭЛТ-шейдер без нагрузки на ГП)",
         "ZFast-CRT (Ultra-Fast Lightweight CRT Shader)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"scanlines-sine-abs", "Scanlines",
         "📺 1. ЭЛТ-мониторы, кинескопы и аркадные экраны (CRT and Scanlines)",
         "📺 1. CRT Monitors, Phosphor & Arcade Screens (CRT and Scanlines)",
         "Scanlines-Sine-Abs (Классические синусоидальные строки развёртки)",
         "Scanlines-Sine-Abs (Classic Sinusoidal Scanlines)",
         Settings::ScalingFilter::NearestNeighbor, 80},

        // 16..30. Pixel-Art & Vector Upscaling
        {"xbrz-2x", "xBRZ 2x",
         "✨ 2. Пиксель-арт и векторное сглаживание (Pixel-Art and Upscaling)",
         "✨ 2. Pixel-Art & Vector Contour Upscaling (Pixel-Art and Upscaling)",
         "xBRZ 2x (Умное векторное сглаживание контуров 2x)",
         "xBRZ 2x (Smart Vector Contour Smoothing 2x)",
         Settings::ScalingFilter::ScaleForce, 80},
        {"xbrz-4x", "xBRZ 4x",
         "✨ 2. Пиксель-арт и векторное сглаживание (Pixel-Art and Upscaling)",
         "✨ 2. Pixel-Art & Vector Contour Upscaling (Pixel-Art and Upscaling)",
         "xBRZ 4x (Глубокое векторное сглаживание пиксель-арта 4x)",
         "xBRZ 4x (Deep Vector Pixel-Art Smoothing 4x)",
         Settings::ScalingFilter::ScaleForce, 80},
        {"xbrz-6x", "xBRZ 6x",
         "✨ 2. Пиксель-арт и векторное сглаживание (Pixel-Art and Upscaling)",
         "✨ 2. Pixel-Art & Vector Contour Upscaling (Pixel-Art and Upscaling)",
         "xBRZ 6x (Максимальная реконструкция спрайтов 6x)",
         "xBRZ 6x (Maximum Sprite Contour Reconstruction 6x)",
         Settings::ScalingFilter::ScaleForce, 80},
        {"scalefx", "ScaleFX",
         "✨ 2. Пиксель-арт и векторное сглаживание (Pixel-Art and Upscaling)",
         "✨ 2. Pixel-Art & Vector Contour Upscaling (Pixel-Art and Upscaling)",
         "ScaleFX (Субпиксельная интерполяция углов без размытия)",
         "ScaleFX (Subpixel Corner Interpolation without Blur)",
         Settings::ScalingFilter::ScaleForce, 80},
        {"scalefx-aa", "ScaleFX+rAA",
         "✨ 2. Пиксель-арт и векторное сглаживание (Pixel-Art and Upscaling)",
         "✨ 2. Pixel-Art & Vector Contour Upscaling (Pixel-Art and Upscaling)",
         "ScaleFX + rAA (Интерполяция контуров + обратный антиалиасинг)",
         "ScaleFX + rAA (Contour Interpolation + Reverse AA)",
         Settings::ScalingFilter::ScaleForce, 80},
        {"mmpx", "MMPX",
         "✨ 2. Пиксель-арт и векторное сглаживание (Pixel-Art and Upscaling)",
         "✨ 2. Pixel-Art & Vector Contour Upscaling (Pixel-Art and Upscaling)",
         "MMPX (Сохраняющее авторский стиль масштабирование спрайтов)",
         "MMPX (Style-Preserving Sprite Magnification)",
         Settings::ScalingFilter::ScaleForce, 80},
        {"hq2x", "HQ2x",
         "✨ 2. Пиксель-арт и векторное сглаживание (Pixel-Art and Upscaling)",
         "✨ 2. Pixel-Art & Vector Contour Upscaling (Pixel-Art and Upscaling)",
         "HQ2x (Классический фильтр высокой чёткости 2x)",
         "HQ2x (Classic High Quality 2x Filter)",
         Settings::ScalingFilter::ScaleForce, 80},
        {"hq4x", "HQ4x",
         "✨ 2. Пиксель-арт и векторное сглаживание (Pixel-Art and Upscaling)",
         "✨ 2. Pixel-Art & Vector Contour Upscaling (Pixel-Art and Upscaling)",
         "HQ4x (Классический фильтр высокой чёткости 4x)",
         "HQ4x (Classic High Quality 4x Filter)",
         Settings::ScalingFilter::ScaleForce, 80},
        {"2xsai", "2xSaI",
         "✨ 2. Пиксель-арт и векторное сглаживание (Pixel-Art and Upscaling)",
         "✨ 2. Pixel-Art & Vector Contour Upscaling (Pixel-Art and Upscaling)",
         "2xSaI (Scale and Interpolation 2x)",
         "2xSaI (Scale and Interpolation 2x)",
         Settings::ScalingFilter::Bicubic, 80},
        {"super-2xsai", "Super 2xSaI",
         "✨ 2. Пиксель-арт и векторное сглаживание (Pixel-Art and Upscaling)",
         "✨ 2. Pixel-Art & Vector Contour Upscaling (Pixel-Art and Upscaling)",
         "Super 2xSaI (Усиленная интерполяция граней 2xSaI)",
         "Super 2xSaI (Enhanced 2xSaI Edge Interpolation)",
         Settings::ScalingFilter::Bicubic, 80},
        {"super-eagle", "Super Eagle",
         "✨ 2. Пиксель-арт и векторное сглаживание (Pixel-Art and Upscaling)",
         "✨ 2. Pixel-Art & Vector Contour Upscaling (Pixel-Art and Upscaling)",
         "Super Eagle (Мягкое сглаживание диагональных ступенек)",
         "Super Eagle (Smooth Diagonal Staircase Blending)",
         Settings::ScalingFilter::Bicubic, 80},
        {"omniscale", "OmniScale",
         "✨ 2. Пиксель-арт и векторное сглаживание (Pixel-Art and Upscaling)",
         "✨ 2. Pixel-Art & Vector Contour Upscaling (Pixel-Art and Upscaling)",
         "OmniScale (Разрешение-независимая реконструкция пикселей)",
         "OmniScale (Resolution-Independent Pixel Reconstruction)",
         Settings::ScalingFilter::ScaleForce, 80},
        {"sabr-v3", "SABR v3",
         "✨ 2. Пиксель-арт и векторное сглаживание (Pixel-Art and Upscaling)",
         "✨ 2. Pixel-Art & Vector Contour Upscaling (Pixel-Art and Upscaling)",
         "SABR v3.0 (Продвинутое сглаживание наклонных линий)",
         "SABR v3.0 (Advanced Diagonal Edge Smoothing)",
         Settings::ScalingFilter::ScaleForce, 80},
        {"advmame-4x", "AdvMAME 4x",
         "✨ 2. Пиксель-арт и векторное сглаживание (Pixel-Art and Upscaling)",
         "✨ 2. Pixel-Art & Vector Contour Upscaling (Pixel-Art and Upscaling)",
         "AdvMAME Scale4x (Точное масштабирование без размытия палитры)",
         "AdvMAME Scale4x (Exact Palette-Preserving Scale4x)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"2xsal", "2xSal",
         "✨ 2. Пиксель-арт и векторное сглаживание (Pixel-Art and Upscaling)",
         "✨ 2. Pixel-Art & Vector Contour Upscaling (Pixel-Art and Upscaling)",
         "2xSal (Плавная контурная фильтрация 2D-графики)",
         "2xSal (Smooth 2D Contour Filtering)",
         Settings::ScalingFilter::Bicubic, 80},

        // 31..38. Anime, Neural & Super-Resolution
        {"anime4k-v4-restore", "Anime4K Restore",
         "🎬 3. Аниме, нейросети и супер-разрешение (Anime, AI & Super-Resolution)",
         "🎬 3. Anime, Neural Networks & Super-Resolution (Anime, AI and Super-Res)",
         "Anime4K v4.0 Restore + Upscale (Восстановление контуров аниме, JRPG и 3D)",
         "Anime4K v4.0 Restore + Upscale (Line Reconstruction for Anime, JRPG & 3D)",
         Settings::ScalingFilter::Fsr, 92},
        {"anime4k-v4-fast", "Anime4K Fast",
         "🎬 3. Аниме, нейросети и супер-разрешение (Anime, AI & Super-Resolution)",
         "🎬 3. Anime, Neural Networks & Super-Resolution (Anime, AI and Super-Res)",
         "Anime4K v4.0 Fast (Быстрое сглаживание и чёткость линий для 60+ FPS)",
         "Anime4K v4.0 Fast (High-Speed Line Clarity for 60+ FPS)",
         Settings::ScalingFilter::Fsr, 82},
        {"fsr-easu-rcas", "FSR EASU+RCAS",
         "🎬 3. Аниме, нейросети и супер-разрешение (Anime, AI & Super-Resolution)",
         "🎬 3. Anime, Neural Networks & Super-Resolution (Anime, AI and Super-Res)",
         "AMD FSR 1.0 EASU + RCAS (FidelityFX Super Resolution - Адаптивный апскейл)",
         "AMD FSR 1.0 EASU + RCAS (FidelityFX Super Resolution)",
         Settings::ScalingFilter::Fsr, 85},
        {"sgsr-v2", "SGSR v2",
         "🎬 3. Аниме, нейросети и супер-разрешение (Anime, AI & Super-Resolution)",
         "🎬 3. Anime, Neural Networks & Super-Resolution (Anime, AI and Super-Res)",
         "Snapdragon SGSR v2 (Edge-Directed Super Resolution)",
         "Snapdragon SGSR v2 (Edge-Directed Super Resolution)",
         Settings::ScalingFilter::Fsr, 75},
        {"scaleforce", "ScaleForce",
         "🎬 3. Аниме, нейросети и супер-разрешение (Anime, AI & Super-Resolution)",
         "🎬 3. Anime, Neural Networks & Super-Resolution (Anime, AI and Super-Res)",
         "ScaleForce (Высокоточное масштабирование 3D/2D текстур)",
         "ScaleForce (High-Precision 3D/2D Texture Upscaler)",
         Settings::ScalingFilter::ScaleForce, 80},
        {"ravu-zoom-r3", "RAVU-Zoom",
         "🎬 3. Аниме, нейросети и супер-разрешение (Anime, AI & Super-Resolution)",
         "🎬 3. Anime, Neural Networks & Super-Resolution (Anime, AI and Super-Res)",
         "RAVU-Zoom-R3 (Rapid and Accurate Video Upscaling)",
         "RAVU-Zoom-R3 (Rapid and Accurate Video Upscaling)",
         Settings::ScalingFilter::Fsr, 88},
        {"nnedi3-64", "NNEDI3-64",
         "🎬 3. Аниме, нейросети и супер-разрешение (Anime, AI & Super-Resolution)",
         "🎬 3. Anime, Neural Networks & Super-Resolution (Anime, AI and Super-Res)",
         "NNEDI3 64-Neurons (Нейросетевой направленный интерполятор краёв)",
         "NNEDI3 64-Neurons (Neural Network Edge-Directed Interpolator)",
         Settings::ScalingFilter::ScaleForce, 85},
        {"fsrcnn-x", "FSRCNNX",
         "🎬 3. Аниме, нейросети и супер-разрешение (Anime, AI & Super-Resolution)",
         "🎬 3. Anime, Neural Networks & Super-Resolution (Anime, AI and Super-Res)",
         "FSRCNNX (Свёрточная нейросетевая детализация мелких текстур)",
         "FSRCNNX (Convolutional Super-Resolution Detail Enhancer)",
         Settings::ScalingFilter::Fsr, 95},

        // 39..45. Windowed Sinc / Bicubic / Lanczos
        {"jinc2-sharp", "Jinc2-Sharp",
         "📐 4. Прецизионные ядра интерполяции (Lanczos / Jinc / Spline / Bicubic)",
         "📐 4. Precision Interpolation Kernels (Lanczos / Jinc / Spline / Bicubic)",
         "Jinc2-Sharp (EWA Lanczos без звона и ореолов вокруг контуров)",
         "Jinc2-Sharp (Anti-Ringing EWA Lanczos)",
         Settings::ScalingFilter::Bicubic, 80},
        {"lanczos3-sharp", "Lanczos3",
         "📐 4. Прецизионные ядра интерполяции (Lanczos / Jinc / Spline / Bicubic)",
         "📐 4. Precision Interpolation Kernels (Lanczos / Jinc / Spline / Bicubic)",
         "Lanczos3-Sharp (Трёхлепестковый синхронный фильтр Ланцоша)",
         "Lanczos3-Sharp (3-Lobe Windowed Sinc Lanczos)",
         Settings::ScalingFilter::Bicubic, 80},
        {"spline36", "Spline36",
         "📐 4. Прецизионные ядра интерполяции (Lanczos / Jinc / Spline / Bicubic)",
         "📐 4. Precision Interpolation Kernels (Lanczos / Jinc / Spline / Bicubic)",
         "Spline36 (Кинематографический сплайн-апскейлер высокой точности)",
         "Spline36 (High-Precision Cinematic Spline Upscaler)",
         Settings::ScalingFilter::Bicubic, 80},
        {"mitchell-netravali", "Mitchell",
         "📐 4. Прецизионные ядра интерполяции (Lanczos / Jinc / Spline / Bicubic)",
         "📐 4. Precision Interpolation Kernels (Lanczos / Jinc / Spline / Bicubic)",
         "Bicubic Mitchell-Netravali (Сбалансированная бикубическая фильтрация B=1/3, C=1/3)",
         "Bicubic Mitchell-Netravali (Balanced Bicubic B=1/3, C=1/3)",
         Settings::ScalingFilter::Bicubic, 80},
        {"catmull-rom", "Catmull-Rom",
         "📐 4. Прецизионные ядра интерполяции (Lanczos / Jinc / Spline / Bicubic)",
         "📐 4. Precision Interpolation Kernels (Lanczos / Jinc / Spline / Bicubic)",
         "Bicubic Catmull-Rom (Резкая бикубическая интерполяция B=0, C=0.5)",
         "Bicubic Catmull-Rom (Sharp Bicubic Interpolation B=0, C=0.5)",
         Settings::ScalingFilter::Bicubic, 85},
        {"sharp-bilinear", "Sharp-Bilinear",
         "📐 4. Прецизионные ядра интерполяции (Lanczos / Jinc / Spline / Bicubic)",
         "📐 4. Precision Interpolation Kernels (Lanczos / Jinc / Spline / Bicubic)",
         "Sharp-Bilinear (Чёткие пиксели без муара при нецелом масштабировании)",
         "Sharp-Bilinear (Shimmer-Free Crisp Pixels at Fractional Scale)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"pixel-aa", "Pixel-AA",
         "📐 4. Прецизионные ядра интерполяции (Lanczos / Jinc / Spline / Bicubic)",
         "📐 4. Precision Interpolation Kernels (Lanczos / Jinc / Spline / Bicubic)",
         "Pixel-AA (Субпиксельное сглаживание пиксельной сетки без мыла)",
         "Pixel-AA (Blur-Free Subpixel Grid Antialiasing)",
         Settings::ScalingFilter::Bilinear, 80},

        // 46..53. Handheld & LCD Matrices
        {"lcd-grid-v2", "LCD-Grid v2",
         "🕹️ 5. Портативные консоли и ЖК-матрицы (Handheld and LCD Grids)",
         "🕹️ 5. Handheld Consoles & LCD Matrices (Handheld and LCD Grids)",
         "LCD-Grid v2 (Субпиксельная RGB-сетка портативного ЖК-экрана)",
         "LCD-Grid v2 (Handheld RGB Subpixel LCD Matrix)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"zfast-lcd", "ZFast-LCD",
         "🕹️ 5. Портативные консоли и ЖК-матрицы (Handheld and LCD Grids)",
         "🕹️ 5. Handheld Consoles & LCD Matrices (Handheld and LCD Grids)",
         "ZFast-LCD (Быстрая имитация ЖК-матрицы портативной консоли)",
         "ZFast-LCD (Fast Lightweight Handheld LCD Grid)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"gba-color-lcd", "GBA LCD",
         "🕹️ 5. Портативные консоли и ЖК-матрицы (Handheld and LCD Grids)",
         "🕹️ 5. Handheld Consoles & LCD Matrices (Handheld and LCD Grids)",
         "GBA Color + LCD Grid (Тёплая цветопередача и сетка Game Boy Advance)",
         "GBA Color + LCD Grid (Warm Game Boy Advance Color & Grid)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"gbc-dotmatrix", "GBC Matrix",
         "🕹️ 5. Портативные консоли и ЖК-матрицы (Handheld and LCD Grids)",
         "🕹️ 5. Handheld Consoles & LCD Matrices (Handheld and LCD Grids)",
         "GBC Dot-Matrix (Рефлективная точечная матрица Game Boy Color)",
         "GBC Dot-Matrix (Reflective Game Boy Color Dot-Matrix)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"gb-dmg-green", "GB DMG Green",
         "🕹️ 5. Портативные консоли и ЖК-матрицы (Handheld and LCD Grids)",
         "🕹️ 5. Handheld Consoles & LCD Matrices (Handheld and LCD Grids)",
         "Game Boy DMG-01 Olive Green (Классический оливковый экран 1989 г.)",
         "Game Boy DMG-01 Olive Green (Classic 1989 Olive Dot-Matrix)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"gb-pocket-mono", "GB Pocket",
         "🕹️ 5. Портативные консоли и ЖК-матрицы (Handheld and LCD Grids)",
         "🕹️ 5. Handheld Consoles & LCD Matrices (Handheld and LCD Grids)",
         "Game Boy Pocket Silver (Монохромная матрица высокой контрастности)",
         "Game Boy Pocket Silver (High-Contrast Monochrome Matrix)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"psp-color", "PSP Color",
         "🕹️ 5. Портативные консоли и ЖК-матрицы (Handheld and LCD Grids)",
         "🕹️ 5. Handheld Consoles & LCD Matrices (Handheld and LCD Grids)",
         "PSP Color Matrix (Широкий цветовой охват экрана PlayStation Portable)",
         "PSP Color Matrix (PlayStation Portable Display Gamut)",
         Settings::ScalingFilter::Bilinear, 80},
        {"nds-color-grid", "NDS Grid",
         "🕹️ 5. Портативные консоли и ЖК-матрицы (Handheld and LCD Grids)",
         "🕹️ 5. Handheld Consoles & LCD Matrices (Handheld and LCD Grids)",
         "NDS LCD Grid (Субпиксельная сетка и гамма Nintendo DS)",
         "NDS LCD Grid (Nintendo DS Subpixel Grid & Gamma)",
         Settings::ScalingFilter::NearestNeighbor, 80},

        // 54..58. Sharpening & Micro-Contrast
        {"amd-cas", "AMD CAS",
         "⚡ 6. Повышение резкости и микроконтраста (Sharpening and Clarity)",
         "⚡ 6. Image Sharpening & Micro-Contrast (Sharpening and Clarity)",
         "AMD CAS (Contrast Adaptive Sharpening - Адаптивная резкость текстур)",
         "AMD CAS (Contrast Adaptive Sharpening)",
         Settings::ScalingFilter::Fsr, 90},
        {"lumasharpen", "LumaSharpen",
         "⚡ 6. Повышение резкости и микроконтраста (Sharpening and Clarity)",
         "⚡ 6. Image Sharpening & Micro-Contrast (Sharpening and Clarity)",
         "LumaSharpen (Контурная резкость по каналу яркости без цветовых ореолов)",
         "LumaSharpen (Luma-Channel Edge Sharpening without Chroma Halo)",
         Settings::ScalingFilter::Fsr, 85},
        {"adaptive-sharpen", "AdaptiveSharpen",
         "⚡ 6. Повышение резкости и микроконтраста (Sharpening and Clarity)",
         "⚡ 6. Image Sharpening & Micro-Contrast (Sharpening and Clarity)",
         "Adaptive Sharpen (Глубокое выделение микрорельефа поверхностей)",
         "Adaptive Sharpen (Deep Surface Micro-Detail Enhancer)",
         Settings::ScalingFilter::Fsr, 96},
        {"fine-sharp", "FineSharp",
         "⚡ 6. Повышение резкости и микроконтраста (Sharpening and Clarity)",
         "⚡ 6. Image Sharpening & Micro-Contrast (Sharpening and Clarity)",
         "FineSharp (Тонкая детализация дальних планов и текста интерфейса)",
         "FineSharp (Fine Distant Detail & UI Font Enhancer)",
         Settings::ScalingFilter::Fsr, 88},
        {"fast-sharpen", "Fast-Sharpen",
         "⚡ 6. Повышение резкости и микроконтраста (Sharpening and Clarity)",
         "⚡ 6. Image Sharpening & Micro-Contrast (Sharpening and Clarity)",
         "Fast-Sharpen (Сверхлёгкий фильтр повышения чёткости)",
         "Fast-Sharpen (Ultra-Light Clarity Filter)",
         Settings::ScalingFilter::Fsr, 78},

        // 59..64. Anti-Aliasing, De-Dithering und Debanding
        {"smaa-ultra", "SMAA Ultra",
         "🎨 7. Сглаживание граней, дизеринг и устранение бандинга (AA and Deband)",
         "🎨 7. Anti-Aliasing, De-Dithering und Debanding (AA and Deband)",
         "SMAA Ultra (Subpixel Morphological Anti-Aliasing - Морфологическое сглаживание)",
         "SMAA Ultra (Subpixel Morphological Anti-Aliasing)",
         Settings::ScalingFilter::Bicubic, 80},
        {"fxaa-quality", "FXAA Quality",
         "🎨 7. Сглаживание граней, дизеринг и устранение бандинга (AA and Deband)",
         "🎨 7. Anti-Aliasing, De-Dithering und Debanding (AA and Deband)",
         "FXAA Quality (Быстрое полноэкранное сглаживание полигональных граней)",
         "FXAA Quality (Fast Full-Screen Polygon Edge Smoothing)",
         Settings::ScalingFilter::Bilinear, 80},
        {"taa-soft-film", "Temporal AA",
         "🎨 7. Сглаживание граней, дизеринг и устранение бандинга (AA and Deband)",
         "🎨 7. Anti-Aliasing, De-Dithering und Debanding (AA and Deband)",
         "Temporal Soft AA (Мягкое кинематографическое устранение мерцания граней)",
         "Temporal Soft AA (Cinematic Edge Shimmer Reduction)",
         Settings::ScalingFilter::Bicubic, 80},
        {"deband-smooth", "Deband Pro",
         "🎨 7. Сглаживание граней, дизеринг и устранение бандинга (AA and Deband)",
         "🎨 7. Anti-Aliasing, De-Dithering und Debanding (AA and Deband)",
         "Deband Pro (Устранение ступенчатых градиентов на небе, тумане и тенях)",
         "Deband Pro (Removes Color Banding in Sky, Fog & Shadows)",
         Settings::ScalingFilter::Bicubic, 80},
        {"mdapt", "MDAPT",
         "🎨 7. Сглаживание граней, дизеринг и устранение бандинга (AA and Deband)",
         "🎨 7. Anti-Aliasing, De-Dithering und Debanding (AA and Deband)",
         "MDAPT (Слияние шахматного дизеринга в плавные полупрозрачные тени)",
         "MDAPT (Merge Dithering and Pseudo-Transparency)",
         Settings::ScalingFilter::Bilinear, 80},
        {"gdapt", "GDAPT",
         "🎨 7. Сглаживание граней, дизеринг и устранение бандинга (AA and Deband)",
         "🎨 7. Anti-Aliasing, De-Dithering und Debanding (AA and Deband)",
         "GDAPT (Градиентное сглаживание дизеринга ретро-портов)",
         "GDAPT (Gradient De-Dithering Filter)",
         Settings::ScalingFilter::Bilinear, 80},

        // 65..74. Cinema, Color Grading, HDR & Retro FX
        {"hdr-vibrance-bloom", "Fake HDR+Bloom",
         "🎞️ 8. Киноэффекты, цветокоррекция, HDR и ретро-стилизации (Cinema and Retro FX)",
         "🎞️ 8. Cinema FX, Color Grading, HDR & Retro Styling (Cinema and Retro FX)",
         "Fake HDR + Vibrance & Bloom (Сочный динамический контраст и мягкое свечение)",
         "Fake HDR + Vibrance & Bloom (Rich Dynamic Contrast & Soft Glow)",
         Settings::ScalingFilter::Fsr, 86},
        {"oled-vivid-black", "Switch OLED",
         "🎞️ 8. Киноэффекты, цветокоррекция, HDR и ретро-стилизации (Cinema and Retro FX)",
         "🎞️ 8. Cinema FX, Color Grading, HDR & Retro Styling (Cinema and Retro FX)",
         "Switch OLED Vivid (Глубокий чёрный и насыщенная палитра экрана Switch OLED)",
         "Switch OLED Vivid (Deep True Black & Vivid Switch OLED Palette)",
         Settings::ScalingFilter::Fsr, 85},
        {"vhs-pro-rewind", "VHS Pro Tape",
         "🎞️ 8. Киноэффекты, цветокоррекция, HDR и ретро-стилизации (Cinema and Retro FX)",
         "🎞️ 8. Cinema FX, Color Grading, HDR & Retro Styling (Cinema and Retro FX)",
         "VHS Pro Tape (Магнитная кассета 80-х, хроматический сдвиг и строки)",
         "VHS Pro Tape (80s Magnetic Tape, Chroma Shift & Tracking Lines)",
         Settings::ScalingFilter::Bilinear, 80},
        {"ntsc-adaptive", "NTSC Composite",
         "🎞️ 8. Киноэффекты, цветокоррекция, HDR и ретро-стилизации (Cinema and Retro FX)",
         "🎞️ 8. Cinema FX, Color Grading, HDR & Retro Styling (Cinema and Retro FX)",
         "NTSC Adaptive Composite (Аналоговый композитный ТВ-сигнал с радужным отливом)",
         "NTSC Adaptive Composite (Analog Composite TV Signal & Rainbow Artifacting)",
         Settings::ScalingFilter::Bilinear, 80},
        {"film-grain-halation", "35mm Film",
         "🎞️ 8. Киноэффекты, цветокоррекция, HDR и ретро-стилизации (Cinema and Retro FX)",
         "🎞️ 8. Cinema FX, Color Grading, HDR & Retro Styling (Cinema and Retro FX)",
         "35mm Film Grain & Halation (Аналоговая киноплёнка 35 мм с ореолом светов)",
         "35mm Film Grain & Halation (Analog 35mm Cinema Stock)",
         Settings::ScalingFilter::Bicubic, 80},
        {"technicolor-cine", "Technicolor",
         "🎞️ 8. Киноэффекты, цветокоррекция, HDR и ретро-стилизации (Cinema and Retro FX)",
         "🎞️ 8. Cinema FX, Color Grading, HDR & Retro Styling (Cinema and Retro FX)",
         "Technicolor Cine (Винтажная кинематографическая цветокоррекция)",
         "Technicolor Cine (Vintage Cinema Color Grading)",
         Settings::ScalingFilter::Bicubic, 80},
        {"cel-shading-ink", "Cel-Shading",
         "🎞️ 8. Киноэффекты, цветокоррекция, HDR и ретро-стилизации (Cinema and Retro FX)",
         "🎞️ 8. Cinema FX, Color Grading, HDR & Retro Styling (Cinema and Retro FX)",
         "Cel-Shading / Comic Ink (Комиксная тушь и выразительная обводка контуров)",
         "Cel-Shading / Comic Ink (Comic Book Ink Outline & Shading)",
         Settings::ScalingFilter::ScaleForce, 90},
        {"sepia-vintage", "Sepia Vintage",
         "🎞️ 8. Киноэффекты, цветокоррекция, HDR и ретро-стилизации (Cinema and Retro FX)",
         "🎞️ 8. Cinema FX, Color Grading, HDR & Retro Styling (Cinema and Retro FX)",
         "Sepia Vintage (Тёплая старинная фотография - Сепия)",
         "Sepia Vintage (Warm Antique Photograph Toning)",
         Settings::ScalingFilter::Bicubic, 80},
        {"night-vision-nvg", "Night Vision",
         "🎞️ 8. Киноэффекты, цветокоррекция, HDR и ретро-стилизации (Cinema and Retro FX)",
         "🎞️ 8. Cinema FX, Color Grading, HDR & Retro Styling (Cinema and Retro FX)",
         "Night Vision Goggles (Прибор ночного видения ПНВ с зелёным люминофором)",
         "Night Vision Goggles (Green Phosphor Tactical NVG)",
         Settings::ScalingFilter::NearestNeighbor, 80},
        {"kawase-glow-crt", "Kawase Glow",
         "🎞️ 8. Киноэффекты, цветокоррекция, HDR и ретро-стилизации (Cinema and Retro FX)",
         "🎞️ 8. Cinema FX, Color Grading, HDR & Retro Styling (Cinema and Retro FX)",
         "Halation & Dual-Kawase Glow (Неоновое атмосферное свечение ярких объектов)",
         "Halation & Dual-Kawase Glow (Neon Atmospheric Highlight Bloom)",
         Settings::ScalingFilter::Bicubic, 80},
    };
    return kCatalog;
}

inline QString GetLocalizedCategory(const RetroArchShaderEntry& entry) {
    const QString ru = QString::fromUtf8(entry.category_ru);
    const QString en = QString::fromUtf8(entry.category_en);
    if (ru.startsWith(QStringLiteral("🚫 0."))) {
        return StormLang(ru, en,
                         QStringLiteral("🚫 0. Kein Shader (Standard-Ausgabe)"),
                         QStringLiteral("🚫 0. Aucun shader (Rendu standard)"),
                         QStringLiteral("🚫 0. 无着色器 (标准原生渲染)"),
                         QStringLiteral("🚫 0. シェーダーなし (標準ネイティブ出力)"),
                         QStringLiteral("🚫 0. بدون مظلل (عرض قياسي)"),
                         QStringLiteral("🚫 0. Sin sombreador (Salida nativa estándar)"));
    }
    if (ru.startsWith(QStringLiteral("📺 1."))) {
        return StormLang(ru, en,
                         QStringLiteral("📺 1. CRT-Monitore, Phosphor und Arcade-Bildschirme (CRT and Scanlines)"),
                         QStringLiteral("📺 1. Moniteurs CRT, phosphore et écrans d'arcade (CRT and Scanlines)"),
                         QStringLiteral("📺 1. CRT 显像管、荧光粉与街机屏幕 (CRT and Scanlines)"),
                         QStringLiteral("📺 1. CRTモニター・蛍光体・アーケード画面 (CRT and Scanlines)"),
                         QStringLiteral("📺 1. شاشات CRT والفوسفور والأركيد (CRT and Scanlines)"),
                         QStringLiteral("📺 1. Monitores CRT, fósforo y pantallas arcade (CRT and Scanlines)"));
    }
    if (ru.startsWith(QStringLiteral("✨ 2."))) {
        return StormLang(ru, en,
                         QStringLiteral("✨ 2. Pixel-Art und Vektor-Konturenglättung (Pixel-Art and Upscaling)"),
                         QStringLiteral("✨ 2. Pixel-Art et lissage vectoriel des contours (Pixel-Art and Upscaling)"),
                         QStringLiteral("✨ 2. 像素艺术与矢量轮廓平滑放大 (Pixel-Art and Upscaling)"),
                         QStringLiteral("✨ 2. ピクセルアート＆ベクター輪郭補間 (Pixel-Art and Upscaling)"),
                         QStringLiteral("✨ 2. فن البكسل وتنعيم الحواف المتجه (Pixel-Art and Upscaling)"),
                         QStringLiteral("✨ 2. Pixel-Art y suavizado vectorial de contornos (Pixel-Art and Upscaling)"));
    }
    if (ru.startsWith(QStringLiteral("🎬 3."))) {
        return StormLang(ru, en,
                         QStringLiteral("🎬 3. Anime, Neuronale Netze und Super-Resolution (Anime, AI and Super-Res)"),
                         QStringLiteral("🎬 3. Anime, réseaux neuronaux et super-résolution (Anime, AI and Super-Res)"),
                         QStringLiteral("🎬 3. 动漫、神经网络与超分辨率 (Anime, AI and Super-Res)"),
                         QStringLiteral("🎬 3. アニメ・AI・超解像アップスケーリング (Anime, AI and Super-Res)"),
                         QStringLiteral("🎬 3. الأنمي والشبكات العصبية والدقة الفائقة (Anime, AI and Super-Res)"),
                         QStringLiteral("🎬 3. Anime, redes neuronales y superresolución (Anime, AI and Super-Res)"));
    }
    if (ru.startsWith(QStringLiteral("📐 4."))) {
        return StormLang(ru, en,
                         QStringLiteral("📐 4. Präzisions-Interpolationskerne (Lanczos / Jinc / Spline / Bicubic)"),
                         QStringLiteral("📐 4. Noyaux d'interpolation de précision (Lanczos / Jinc / Spline / Bicubic)"),
                         QStringLiteral("📐 4. 高精度插值核 (Lanczos / Jinc / Spline / Bicubic)"),
                         QStringLiteral("📐 4. 高精度補間カーネル (Lanczos / Jinc / Spline / Bicubic)"),
                         QStringLiteral("📐 4. نوى الاستيفاء الدقيقة (Lanczos / Jinc / Spline / Bicubic)"),
                         QStringLiteral("📐 4. Kernels de interpolación de precisión (Lanczos / Jinc / Spline / Bicubic)"));
    }
    if (ru.startsWith(QStringLiteral("🕹️ 5."))) {
        return StormLang(ru, en,
                         QStringLiteral("🕹️ 5. Handheld-Konsolen und LCD-Matrizen (Handheld and LCD Grids)"),
                         QStringLiteral("🕹️ 5. Consoles portables et matrices LCD (Handheld and LCD Grids)"),
                         QStringLiteral("🕹️ 5. 掌机与液晶点阵网格 (Handheld and LCD Grids)"),
                         QStringLiteral("🕹️ 5. 携帯ゲーム機＆LCDマトリクス (Handheld and LCD Grids)"),
                         QStringLiteral("🕹️ 5. الأجهزة المحمولة ومصفوفات LCD (Handheld and LCD Grids)"),
                         QStringLiteral("🕹️ 5. Consolas portátiles y matrices LCD (Handheld and LCD Grids)"));
    }
    if (ru.startsWith(QStringLiteral("⚡ 6."))) {
        return StormLang(ru, en,
                         QStringLiteral("⚡ 6. Bildschärfe und Mikrokontrast (Sharpening and Clarity)"),
                         QStringLiteral("⚡ 6. Netteté d'image et micro-contraste (Sharpening and Clarity)"),
                         QStringLiteral("⚡ 6. 图像锐化与微对比度增强 (Sharpening and Clarity)"),
                         QStringLiteral("⚡ 6. シャープネス＆マイクロコントラスト強調 (Sharpening and Clarity)"),
                         QStringLiteral("⚡ 6. زيادة الحدة والتباين الدقيق (Sharpening and Clarity)"),
                         QStringLiteral("⚡ 6. Nitidez de imagen y microcontraste (Sharpening and Clarity)"));
    }
    if (ru.startsWith(QStringLiteral("🎨 7."))) {
        return StormLang(ru, en,
                         QStringLiteral("🎨 7. Kantenglättung, De-Dithering und Debanding (AA and Deband)"),
                         QStringLiteral("🎨 7. Anticrénelage, dé-tramage et dé-bande (AA and Deband)"),
                         QStringLiteral("🎨 7. 抗锯齿、去抖动与消除色带 (AA and Deband)"),
                         QStringLiteral("🎨 7. アンチエイリアス・ディザ解除・バンディング除去 (AA and Deband)"),
                         QStringLiteral("🎨 7. تنعيم الحواف وإزالة التدرج اللوني (AA and Deband)"),
                         QStringLiteral("🎨 7. Antialiasing, eliminación de dithering y banding (AA and Deband)"));
    }
    return StormLang(ru, en,
                     QStringLiteral("🎞️ 8. Kinoeffekte, Farbkorrektur, HDR und Retro-Stile (Cinema and Retro FX)"),
                     QStringLiteral("🎞️ 8. Effets cinéma, étalonnage, HDR et style rétro (Cinema and Retro FX)"),
                     QStringLiteral("🎞️ 8. 电影特效、调色、HDR 与复古风格 (Cinema and Retro FX)"),
                     QStringLiteral("🎞️ 8. シネマ効果・色調補正・HDR・レトロ演出 (Cinema and Retro FX)"),
                     QStringLiteral("🎞️ 8. مؤثرات سينمائية وتصحيح ألوان وHDR (Cinema and Retro FX)"),
                     QStringLiteral("🎞️ 8. Efectos de cine, etalonaje, HDR y estilo retro (Cinema and Retro FX)"));
}

inline QString GetLocalizedName(const RetroArchShaderEntry& entry) {
    if (std::string(entry.id) == "none") {
        return StormLang(
            QString::fromUtf8(entry.name_ru),
            QString::fromUtf8(entry.name_en),
            QStringLiteral("Kein Shader (Sauberer Standard-Render)"),
            QStringLiteral("Aucun shader (Rendu natif propre - Par défaut)"),
            QStringLiteral("无着色器（纯净原生渲染 - 默认）"),
            QStringLiteral("シェーダーなし（クリーン標準レンダー - デフォルト）"),
            QStringLiteral("بدون مظلل (عرض أصلي نظيف - افتراضي)"),
            QStringLiteral("Sin sombreador (Renderizado nativo limpio - Predeterminado)"));
    }
    return StormLang(QString::fromUtf8(entry.name_ru), QString::fromUtf8(entry.name_en));
}

inline QString GetLocalizedShortName(int index) {
    const auto& cat = GetRetroArchShaderCatalog();
    if (index <= 0 || index >= static_cast<int>(cat.size())) {
        return StormLang(QStringLiteral("ВЫКЛ"), QStringLiteral("OFF"),
                         QStringLiteral("AUS"), QStringLiteral("DÉSACT."),
                         QStringLiteral("关闭"), QStringLiteral("オフ"),
                         QStringLiteral("معطل"), QStringLiteral("DESACT."));
    }
    return QString::fromUtf8(cat[static_cast<std::size_t>(index)].short_name);
}

inline int ResolveShaderIndex(const QString& id) {
    const auto& cat = GetRetroArchShaderCatalog();
    for (std::size_t i = 0; i < cat.size(); ++i) {
        if (id.compare(QString::fromUtf8(cat[i].id), Qt::CaseInsensitive) == 0) {
            return static_cast<int>(i);
        }
    }
    return 0;
}

inline void SyncShaderFromQSettings() {
    const auto& cat = GetRetroArchShaderCatalog();
    const int idx = std::clamp(Settings::values.post_processing_shader.GetValue(), 0, static_cast<int>(cat.size()) - 1);
    QSettings qs;
    qs.setValue(QStringLiteral("StormSwitch/RetroArchShader"), QString::fromUtf8(cat[static_cast<std::size_t>(idx)].id));
}

inline void ApplyShaderByIndex(int index) {
    const auto& cat = GetRetroArchShaderCatalog();
    const int clamped = std::clamp(index, 0, static_cast<int>(cat.size()) - 1);
    const auto& entry = cat[static_cast<std::size_t>(clamped)];
    Settings::values.post_processing_shader.SetValue(clamped);
    QSettings qs;
    qs.setValue(QStringLiteral("StormSwitch/RetroArchShader"), QString::fromUtf8(entry.id));
}

class StormShaderLivePreviewWidget : public QWidget {
public:
    enum class PreviewMode { Split = 0, After = 1, Before = 2 };

    explicit StormShaderLivePreviewWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setMinimumSize(460, 290);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setMouseTracking(true);
        setCursor(Qt::SplitHCursor);

        m_timer = new QTimer(this);
        m_timer->setInterval(42); // ~24 FPS animated live preview
        connect(m_timer, &QTimer::timeout, this, [this]() {
            m_tick += 1;
            RenderFrames();
            update();
        });
        m_timer->start();
        RenderFrames();
    }

    ~StormShaderLivePreviewWidget() override {
        if (m_timer) {
            m_timer->stop();
        }
    }

    void SetShaderIndex(int idx) {
        if (m_shader_index == idx) {
            return;
        }
        m_shader_index = idx;
        RenderFrames();
        update();
    }

    void SetPreviewMode(PreviewMode mode) {
        if (m_mode == mode) {
            return;
        }
        m_mode = mode;
        setCursor(mode == PreviewMode::Split ? Qt::SplitHCursor : Qt::ArrowCursor);
        update();
    }

    PreviewMode Mode() const { return m_mode; }

protected:
    void mousePressEvent(QMouseEvent* event) override {
        if (m_mode == PreviewMode::Split && event->button() == Qt::LeftButton) {
            m_dragging = true;
            UpdateSplitFromX(event->position().x());
        }
        QWidget::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (m_dragging && m_mode == PreviewMode::Split) {
            UpdateSplitFromX(event->position().x());
        }
        QWidget::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) {
            m_dragging = false;
        }
        QWidget::mouseReleaseEvent(event);
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override {
        if (m_mode == PreviewMode::Split && event->button() == Qt::LeftButton) {
            m_split_ratio = 0.50f;
            update();
        }
        QWidget::mouseDoubleClickEvent(event);
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QRect r = rect().adjusted(2, 2, -2, -2);
        p.setPen(QPen(QColor(0, 229, 255, 160), 1.5));
        p.setBrush(QColor(6, 10, 20));
        p.drawRoundedRect(r, 8, 8);

        if (m_base_scaled.isNull() || m_filtered_scaled.isNull()) {
            return;
        }

        const QRect inner = r.adjusted(2, 2, -2, -2);
        QPainterPath clip_path;
        clip_path.addRoundedRect(inner, 6, 6);
        p.setClipPath(clip_path);

        if (m_mode == PreviewMode::Before) {
            p.drawImage(inner, m_base_scaled);
        } else if (m_mode == PreviewMode::After) {
            p.drawImage(inner, m_filtered_scaled);
        } else {
            const int split_x = inner.left() + static_cast<int>(inner.width() * m_split_ratio);
            p.save();
            p.setClipRect(QRect(inner.left(), inner.top(), split_x - inner.left(), inner.height()), Qt::IntersectClip);
            p.drawImage(inner, m_base_scaled);
            p.restore();

            p.save();
            p.setClipRect(QRect(split_x, inner.top(), inner.right() - split_x + 1, inner.height()), Qt::IntersectClip);
            p.drawImage(inner, m_filtered_scaled);
            p.restore();

            p.setPen(QPen(QColor(0, 240, 255), 2.0));
            p.drawLine(split_x, inner.top(), split_x, inner.bottom());

            const int cy = inner.center().y();
            p.setBrush(QColor(10, 18, 34, 235));
            p.setPen(QPen(QColor(0, 240, 255), 1.8));
            p.drawEllipse(QPoint(split_x, cy), 13, 13);
            p.setPen(QPen(Qt::white, 1.5));
            p.drawText(QRect(split_x - 13, cy - 13, 26, 26), Qt::AlignCenter, QStringLiteral("<>"));
        }

        auto draw_badge = [&](const QRect& box, const QString& text, const QColor& border) {
            p.setPen(border);
            p.setBrush(QColor(8, 13, 25, 200));
            p.drawRoundedRect(box, 5, 5);
            p.setPen(Qt::white);
            QFont f = p.font();
            f.setPointSize(8);
            f.setBold(true);
            p.setFont(f);
            p.drawText(box, Qt::AlignCenter, text);
        };

        const QString lbl_before = StormLang(QStringLiteral("ДО (ОРИГИНАЛ)"), QStringLiteral("BEFORE (NATIVE)"),
            QStringLiteral("VORHER"), QStringLiteral("AVANT"), QStringLiteral("原图"), QStringLiteral("適用前"), QStringLiteral("قبل"), QStringLiteral("ANTES"));
        const QString lbl_after = StormLang(QStringLiteral("ПОСЛЕ (ШЕЙДЕР)"), QStringLiteral("AFTER (SHADER)"),
            QStringLiteral("NACHHER"), QStringLiteral("APRÈS"), QStringLiteral("着色器效果"), QStringLiteral("適用後"), QStringLiteral("بعد"), QStringLiteral("DESPUÉS"));

        if (m_mode == PreviewMode::Before) {
            draw_badge(QRect(inner.left() + 8, inner.top() + 8, 128, 22), lbl_before, QColor(148, 163, 184));
        } else if (m_mode == PreviewMode::After) {
            draw_badge(QRect(inner.right() - 136, inner.top() + 8, 128, 22), lbl_after, QColor(0, 229, 255));
        } else {
            draw_badge(QRect(inner.left() + 8, inner.top() + 8, 128, 22), lbl_before, QColor(148, 163, 184));
            draw_badge(QRect(inner.right() - 136, inner.top() + 8, 128, 22), lbl_after, QColor(0, 229, 255));
        }
    }

private:
    void UpdateSplitFromX(double x) {
        const int w = std::max(1, width() - 8);
        const float raw = static_cast<float>((x - 4.0) / static_cast<double>(w));
        m_split_ratio = std::clamp(raw, 0.06f, 0.94f);
        update();
    }

    static int ClassifyShaderGroup(int idx, const RetroArchShaderEntry& entry) {
        const std::string_view id(entry.id);
        if (idx <= 0 || id == "none") return 0; // None
        if (id.find("dmg") != std::string_view::npos || id.find("gameboy") != std::string_view::npos) return 52; // Monochrome LCD
        if (idx <= 15) return 1;  // CRT / Scanlines
        if (idx <= 30) return 2;  // Pixel-Art / xBRZ / ScaleFX
        if (idx <= 38) return 3;  // Anime / Neural
        if (idx <= 45) return 4;  // Sinc / Lanczos / Spline
        if (idx <= 53) return 5;  // Handheld LCD
        if (idx <= 58) return 6;  // Sharpening / CAS
        if (idx <= 64) return 7;  // AA / Deband
        if (id.find("vhs") != std::string_view::npos || id.find("ntsc") != std::string_view::npos) return 82; // VHS / NTSC
        return 8; // Cinema / HDR / Glow
    }

    void RenderFrames() {
        constexpr int kLowW = 240;
        constexpr int kLowH = 150;
        constexpr int kHiW = 480;
        constexpr int kHiH = 300;

        QImage low(kLowW, kLowH, QImage::Format_RGB32);
        {
            QPainter sp(&low);
            sp.setRenderHint(QPainter::Antialiasing, false);

            QLinearGradient sky(0, 0, 0, kLowH - 42);
            sky.setColorAt(0.0, QColor(14, 28, 72));
            sky.setColorAt(0.65, QColor(42, 92, 168));
            sky.setColorAt(1.0, QColor(135, 206, 235));
            sp.fillRect(0, 0, kLowW, kLowH, sky);

            // Drifting pixel clouds
            const int c_off = (m_tick / 2) % kLowW;
            sp.setPen(Qt::NoPen);
            sp.setBrush(QColor(235, 245, 255, 220));
            auto draw_cloud = [&](int bx, int by) {
                const int cx = (bx + c_off) % (kLowW + 40) - 30;
                sp.drawRect(cx, by, 28, 8);
                sp.drawRect(cx + 6, by - 5, 16, 6);
            };
            draw_cloud(20, 22);
            draw_cloud(135, 34);

            // Mountain ridge silhouettes
            QPolygon mtn;
            mtn << QPoint(0, 108) << QPoint(38, 62) << QPoint(80, 96)
                << QPoint(126, 48) << QPoint(175, 92) << QPoint(216, 66)
                << QPoint(kLowW, 95) << QPoint(kLowW, 108);
            sp.setBrush(QColor(38, 56, 92));
            sp.drawPolygon(mtn);

            // Crisp diagonal geometric prism + 1px edges (great for AA/xBRZ/CAS tests)
            sp.setPen(QPen(QColor(0, 240, 255), 1));
            for (int d = -20; d <= 20; d += 5) {
                sp.drawLine(176, 18, 224 + d / 2, 70);
            }
            sp.setBrush(QColor(244, 63, 94));
            sp.drawRect(190, 44, 22, 22);
            sp.setPen(QPen(QColor(253, 224, 71), 1));
            sp.drawEllipse(193, 47, 16, 16);

            // Grass & brick tiles
            sp.fillRect(0, 108, kLowW, 7, QColor(34, 197, 94));
            sp.fillRect(0, 115, kLowW, 35, QColor(92, 54, 38));
            for (int gx = 0; gx < kLowW; gx += 12) {
                sp.fillRect(gx, 108, 6, 3, QColor(74, 222, 128));
                sp.setPen(QColor(60, 32, 20));
                sp.drawRect(gx, 115, 11, 16);
                sp.drawRect((gx + 6) % kLowW, 131, 11, 18);
            }

            // Animated Switch Hero + bobbing golden coin
            const double phase = static_cast<double>(m_tick) * 0.16;
            const int hero_y = 85 + static_cast<int>(std::round(std::sin(phase) * 3.0));
            const int hero_x = 56;
            sp.fillRect(hero_x + 2, hero_y, 14, 7, QColor(239, 68, 68));       // Hat
            sp.fillRect(hero_x + 3, hero_y + 7, 12, 8, QColor(253, 210, 175)); // Face
            sp.fillRect(hero_x + 12, hero_y + 9, 2, 2, QColor(15, 23, 42));    // Eye
            sp.fillRect(hero_x + 1, hero_y + 15, 16, 9, QColor(37, 99, 235));  // Overalls
            sp.fillRect(hero_x + 3, hero_y + 21, 5, 4, QColor(120, 53, 15));   // Boot L
            sp.fillRect(hero_x + 10, hero_y + 21, 5, 4, QColor(120, 53, 15));  // Boot R

            const int coin_w = std::max(2, static_cast<int>(std::abs(std::cos(phase * 0.9)) * 10.0));
            const int coin_y = 74 + static_cast<int>(std::round(std::cos(phase * 1.2) * 3.0));
            sp.fillRect(118 - coin_w / 2, coin_y, coin_w, 13, QColor(250, 204, 21));
            sp.fillRect(119 - coin_w / 4, coin_y + 2, std::max(1, coin_w / 2), 9, QColor(254, 249, 195));

            // Color bars & sharp HUD text
            const std::array<QColor, 6> bars = {
                QColor(239, 68, 68), QColor(34, 197, 94), QColor(59, 130, 246),
                QColor(250, 204, 21), QColor(236, 72, 153), QColor(248, 250, 252)
            };
            for (int b = 0; b < 6; ++b) {
                sp.fillRect(10 + b * 12, 134, 11, 10, bars[static_cast<std::size_t>(b)]);
            }
            sp.setPen(Qt::white);
            QFont hf = sp.font();
            hf.setPixelSize(9);
            hf.setBold(true);
            sp.setFont(hf);
            sp.drawText(8, 14, QStringLiteral("60 FPS - STORM CORE"));
        }

        // Nearest baseline ("Before" = raw sharp pixel look)
        m_base_scaled = low.scaled(kHiW, kHiH, Qt::IgnoreAspectRatio, Qt::FastTransformation)
                           .convertToFormat(QImage::Format_ARGB32);

        const auto& cat = GetRetroArchShaderCatalog();
        const int safe_idx = std::clamp(m_shader_index, 0, static_cast<int>(cat.size()) - 1);
        const auto& entry = cat[static_cast<std::size_t>(safe_idx)];
        const int group = ClassifyShaderGroup(safe_idx, entry);

        if (group == 0) {
            m_filtered_scaled = low.scaled(kHiW, kHiH, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                   .convertToFormat(QImage::Format_ARGB32);
            return;
        }

        QImage src = (group == 1 || group == 5 || group == 52 || group == 82)
            ? low.scaled(kHiW, kHiH, Qt::IgnoreAspectRatio, Qt::FastTransformation).convertToFormat(QImage::Format_ARGB32)
            : low.scaled(kHiW, kHiH, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32);
        QImage dst(kHiW, kHiH, QImage::Format_ARGB32);

        auto clamp_u8 = [](int v) -> int { return v < 0 ? 0 : (v > 255 ? 255 : v); };

        for (int y = 0; y < kHiH; ++y) {
            const QRgb* row_m1 = reinterpret_cast<const QRgb*>(src.constScanLine(std::max(0, y - 1)));
            const QRgb* row_0  = reinterpret_cast<const QRgb*>(src.constScanLine(y));
            const QRgb* row_p1 = reinterpret_cast<const QRgb*>(src.constScanLine(std::min(kHiH - 1, y + 1)));
            QRgb* out = reinterpret_cast<QRgb*>(dst.scanLine(y));

            for (int x = 0; x < kHiW; ++x) {
                const int xm1 = std::max(0, x - 1);
                const int xp1 = std::min(kHiW - 1, x + 1);
                const QRgb c0 = row_0[x];
                int r = qRed(c0), g = qGreen(c0), b = qBlue(c0);

                if (group == 1) {
                    // CRT Scanlines + Aperture Grille + Phosphor Vignette
                    const float scan = (y % 2 == 0) ? 1.12f : 0.68f;
                    float mr = 1.0f, mg = 1.0f, mb = 1.0f;
                    const int tri = x % 3;
                    if (tri == 0) { mr = 1.14f; mg = 0.88f; mb = 0.88f; }
                    else if (tri == 1) { mr = 0.88f; mg = 1.14f; mb = 0.88f; }
                    else { mr = 0.88f; mg = 0.88f; mb = 1.14f; }
                    const float nx = (static_cast<float>(x) / kHiW) * 2.0f - 1.0f;
                    const float ny = (static_cast<float>(y) / kHiH) * 2.0f - 1.0f;
                    const float vig = std::max(0.58f, 1.0f - 0.28f * (nx * nx + ny * ny));
                    r = clamp_u8(static_cast<int>(r * scan * mr * vig));
                    g = clamp_u8(static_cast<int>(g * scan * mg * vig));
                    b = clamp_u8(static_cast<int>(b * scan * mb * vig));
                } else if (group == 2 || group == 7) {
                    // Pixel-Art smooth upscale / FXAA edge blend
                    const QRgb cl = row_0[xm1], cr = row_0[xp1], cu = row_m1[x], cd = row_p1[x];
                    const int hr = (qRed(cl) + qRed(cr)) / 2;
                    const int hg = (qGreen(cl) + qGreen(cr)) / 2;
                    const int hb = (qBlue(cl) + qBlue(cr)) / 2;
                    const int vr = (qRed(cu) + qRed(cd)) / 2;
                    const int vg = (qGreen(cu) + qGreen(cd)) / 2;
                    const int vb = (qBlue(cu) + qBlue(cd)) / 2;
                    const int dh = std::abs(qRed(cl) - qRed(cr)) + std::abs(qGreen(cl) - qGreen(cr));
                    const int dv = std::abs(qRed(cu) - qRed(cd)) + std::abs(qGreen(cu) - qGreen(cd));
                    const int blend_r = (dh < dv) ? hr : vr;
                    const int blend_g = (dh < dv) ? hg : vg;
                    const int blend_b = (dh < dv) ? hb : vb;
                    r = (r * 2 + blend_r) / 3;
                    g = (g * 2 + blend_g) / 3;
                    b = (b * 2 + blend_b) / 3;
                    if (group == 2) {
                        // Subtle vibrance for Pixel-Art shaders
                        const int avg = (r + g + b) / 3;
                        r = clamp_u8(avg + static_cast<int>((r - avg) * 1.15f));
                        g = clamp_u8(avg + static_cast<int>((g - avg) * 1.15f));
                        b = clamp_u8(avg + static_cast<int>((b - avg) * 1.15f));
                    }
                } else if (group == 3) {
                    // Anime4K dark line thinning + vibrant boost
                    const int lum_c = (r * 3 + g * 6 + b) / 10;
                    const int lum_min = std::min({
                        (qRed(row_0[xm1]) * 3 + qGreen(row_0[xm1]) * 6 + qBlue(row_0[xm1])) / 10,
                        (qRed(row_0[xp1]) * 3 + qGreen(row_0[xp1]) * 6 + qBlue(row_0[xp1])) / 10,
                        (qRed(row_m1[x]) * 3 + qGreen(row_m1[x]) * 6 + qBlue(row_m1[x])) / 10,
                        (qRed(row_p1[x]) * 3 + qGreen(row_p1[x]) * 6 + qBlue(row_p1[x])) / 10
                    });
                    if (lum_c - lum_min > 36) {
                        r = clamp_u8(static_cast<int>(r * 0.78f));
                        g = clamp_u8(static_cast<int>(g * 0.78f));
                        b = clamp_u8(static_cast<int>(b * 0.78f));
                    }
                    const int avg = (r + g + b) / 3;
                    r = clamp_u8(avg + static_cast<int>((r - avg) * 1.24f));
                    g = clamp_u8(avg + static_cast<int>((g - avg) * 1.24f));
                    b = clamp_u8(avg + static_cast<int>((b - avg) * 1.24f));
                } else if (group == 4 || group == 6) {
                    // CAS / Lanczos sharpening unsharp mask
                    const QRgb cl = row_0[xm1], cr = row_0[xp1], cu = row_m1[x], cd = row_p1[x];
                    const int avg_r = (qRed(cl) + qRed(cr) + qRed(cu) + qRed(cd)) >> 2;
                    const int avg_g = (qGreen(cl) + qGreen(cr) + qGreen(cu) + qGreen(cd)) >> 2;
                    const int avg_b = (qBlue(cl) + qBlue(cr) + qBlue(cu) + qBlue(cd)) >> 2;
                    const float gain = (group == 6) ? 1.10f : 0.65f;
                    r = clamp_u8(r + static_cast<int>((r - avg_r) * gain));
                    g = clamp_u8(g + static_cast<int>((g - avg_g) * gain));
                    b = clamp_u8(b + static_cast<int>((b - avg_b) * gain));
                } else if (group == 5 || group == 52) {
                    // Handheld LCD Grid / DMG Palette
                    const bool dark_row = (y % 2 == 1);
                    const bool dark_col = (x % 2 == 1);
                    const float grid = dark_row ? (dark_col ? 0.66f : 0.78f) : (dark_col ? 0.84f : 1.05f);
                    if (group == 52) {
                        const int lum = (r * 3 + g * 6 + b) / 10;
                        r = clamp_u8(static_cast<int>((36 + lum * 0.56f) * grid));
                        g = clamp_u8(static_cast<int>((58 + lum * 0.72f) * grid));
                        b = clamp_u8(static_cast<int>((18 + lum * 0.25f) * grid));
                    } else {
                        r = clamp_u8(static_cast<int>(r * grid));
                        g = clamp_u8(static_cast<int>(g * grid));
                        b = clamp_u8(static_cast<int>(b * grid));
                    }
                } else if (group == 82) {
                    // VHS / NTSC chromatic shift + tracking scanline jitter
                    const int xr = std::min(kHiW - 1, x + 2);
                    const int xb = std::max(0, x - 2);
                    r = clamp_u8(qRed(row_0[xr]) + ((y % 4 == 0) ? 12 : -8));
                    g = clamp_u8(g + ((y % 4 == 0) ? 8 : -6));
                    b = clamp_u8(qBlue(row_0[xb]) + ((y % 4 == 0) ? 14 : -10));
                } else {
                    // Cinema / HDR / Glow
                    const int avg = (r + g + b) / 3;
                    const int lum = (r * 3 + g * 6 + b) / 10;
                    const int boost = (lum > 180) ? 22 : 0;
                    r = clamp_u8(avg + static_cast<int>((r - avg) * 1.18f) + boost + 8);
                    g = clamp_u8(avg + static_cast<int>((g - avg) * 1.14f) + boost);
                    b = clamp_u8(avg + static_cast<int>((b - avg) * 1.10f) + boost - 6);
                }
                out[x] = qRgb(r, g, b);
            }
        }
        m_filtered_scaled = std::move(dst);
    }

    QTimer* m_timer{nullptr};
    QImage m_base_scaled;
    QImage m_filtered_scaled;
    int m_shader_index{0};
    int m_tick{0};
    PreviewMode m_mode{PreviewMode::Split};
    float m_split_ratio{0.50f};
    bool m_dragging{false};
};

inline void ShowSearchableShaderPopup(QWidget* anchor, int current_index, const std::function<void(int)>& on_selected) {
    QDialog popup(anchor, Qt::Dialog | Qt::WindowCloseButtonHint);
    popup.setWindowTitle(StormLang(
        QStringLiteral("Галерея шейдеров STORM"),
        QStringLiteral("STORM Shader Gallery"),
        QStringLiteral("STORM Shader-Galerie"),
        QStringLiteral("Galerie de shaders STORM"),
        QStringLiteral("STORM 着色器画廊"),
        QStringLiteral("STORM シェーダーギャラリー"),
        QStringLiteral("معرض مظللات STORM"),
        QStringLiteral("Galería de sombreadores STORM")));

    const int popup_w = 980;
    const int popup_h = 600;
    popup.resize(popup_w, popup_h);
    if (anchor) {
        if (QWidget* win = anchor->window()) {
            const QRect wr = win->frameGeometry();
            popup.move(wr.center().x() - popup_w / 2, wr.center().y() - popup_h / 2);
        }
    }
    if (QScreen* scr = anchor ? anchor->screen() : nullptr) {
        const QRect avail = scr->availableGeometry();
        QPoint pos = popup.pos();
        pos.setX(std::clamp(pos.x(), avail.left() + 8, std::max(avail.left() + 8, avail.right() - popup_w - 8)));
        pos.setY(std::clamp(pos.y(), avail.top() + 8, std::max(avail.top() + 8, avail.bottom() - popup_h - 8)));
        popup.move(pos);
    }

    popup.setStyleSheet(QStringLiteral(
        "QDialog {"
        "  background-color: #0B0F19;"
        "  color: #E2E8F0;"
        "  border: 1.5px solid #00E5FF;"
        "  border-radius: 10px;"
        "}"
        "QLineEdit {"
        "  background-color: #131C2E;"
        "  color: #F8FAFC;"
        "  border: 1.5px solid #38BDF8;"
        "  border-radius: 7px;"
        "  padding: 6px 12px;"
        "  font-size: 12px;"
        "  font-weight: 600;"
        "  min-height: 24px;"
        "}"
        "QLineEdit:focus { border: 1.5px solid #00F0FF; background-color: #17233A; }"
        "QListWidget {"
        "  background-color: #0F172A;"
        "  border: 1px solid #1E293B;"
        "  border-radius: 8px;"
        "  padding: 4px;"
        "  outline: none;"
        "  color: #E2E8F0;"
        "  font-size: 12px;"
        "}"
        "QListWidget::item {"
        "  padding: 6px 10px;"
        "  border-radius: 5px;"
        "  margin: 1px 2px;"
        "}"
        "QListWidget::item:hover {"
        "  background-color: rgba(56, 189, 248, 0.22);"
        "  color: #FFFFFF;"
        "}"
        "QListWidget::item:selected {"
        "  background-color: rgba(2, 132, 199, 0.55);"
        "  border: 1px solid #00E5FF;"
        "  color: #FFFFFF;"
        "  font-weight: 700;"
        "}"
        "QPushButton {"
        "  background-color: #162238;"
        "  color: #E2E8F0;"
        "  border: 1px solid #334155;"
        "  border-radius: 6px;"
        "  padding: 6px 12px;"
        "  font-weight: 600;"
        "}"
        "QPushButton:hover { border-color: #38BDF8; background-color: #1E2E4A; color: #FFFFFF; }"
        "QPushButton:checked, QPushButton[stormPrimary=\"true\"] {"
        "  background-color: #0284C7;"
        "  border-color: #00E5FF;"
        "  color: #FFFFFF;"
        "}"
        "QScrollBar:vertical {"
        "  background: #0B0F19; width: 8px; margin: 2px; border-radius: 4px;"
        "}"
        "QScrollBar::handle:vertical { background: #00E5FF; min-height: 28px; border-radius: 4px; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }"
    ));

    auto* root = new QHBoxLayout(&popup);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(12);

    // Left pane: Search + Category Filter Chips + Grouped Shader List
    auto* left_col = new QVBoxLayout();
    left_col->setSpacing(8);

    auto* search_edit = new QLineEdit(&popup);
    search_edit->setClearButtonEnabled(true);
    search_edit->setPlaceholderText(StormLang(
        QStringLiteral("🔍 Быстрый поиск шейдера RetroArch (CRT, Royale, xBRZ, Anime4K, ScaleFX, CAS, LCD, VHS)..."),
        QStringLiteral("🔍 Fast search RetroArch shaders (CRT, Royale, xBRZ, Anime4K, ScaleFX, CAS, LCD, VHS)..."),
        QStringLiteral("🔍 Schnellsuche nach RetroArch-Shadern (CRT, Royale, xBRZ, Anime4K, ScaleFX, CAS, LCD, VHS)..."),
        QStringLiteral("🔍 Recherche rapide de shaders RetroArch (CRT, Royale, xBRZ, Anime4K, ScaleFX, CAS, LCD, VHS)..."),
        QStringLiteral("🔍 快速搜索 RetroArch 着色器 (CRT, Royale, xBRZ, Anime4K, ScaleFX, CAS, LCD, VHS)..."),
        QStringLiteral("🔍 RetroArch シェーダーを高速検索 (CRT, Royale, xBRZ, Anime4K, ScaleFX, CAS, LCD, VHS)..."),
        QStringLiteral("🔍 بحث سريع عن مظللات RetroArch (CRT, Royale, xBRZ, Anime4K, ScaleFX, CAS, LCD, VHS)..."),
        QStringLiteral("🔍 Búsqueda rápida de sombreadores RetroArch (CRT, Royale, xBRZ, Anime4K, ScaleFX, CAS, LCD, VHS)...")));
    left_col->addWidget(search_edit);

    // Compact category pills
    auto* chip_row = new QHBoxLayout();
    chip_row->setSpacing(4);
    struct CatChip { int id; QString label; };
    const std::vector<CatChip> chips = {
        {-1, StormLang(QStringLiteral("Все"), QStringLiteral("All"))},
        {1,  StormLang(QStringLiteral("ЭЛТ"), QStringLiteral("CRT"))},
        {2,  StormLang(QStringLiteral("Пиксель"), QStringLiteral("Pixel"))},
        {3,  StormLang(QStringLiteral("Аниме"), QStringLiteral("Anime"))},
        {5,  QStringLiteral("LCD")},
        {6,  StormLang(QStringLiteral("Резкость"), QStringLiteral("Sharp"))},
        {8,  StormLang(QStringLiteral("Кино"), QStringLiteral("FX"))},
    };
    int active_cat_filter = -1;
    std::vector<QPushButton*> chip_buttons;

    auto category_bucket = [](int idx) -> int {
        if (idx <= 0) return 0;
        if (idx <= 15) return 1;
        if (idx <= 30) return 2;
        if (idx <= 38) return 3;
        if (idx <= 45) return 4;
        if (idx <= 53) return 5;
        if (idx <= 58) return 6;
        if (idx <= 64) return 7;
        return 8;
    };

    auto* list_widget = new QListWidget(&popup);
    list_widget->setFixedWidth(400);
    list_widget->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_widget->setMouseTracking(true);

    // Right pane: Live Preview Widget + Mode Controls + Metadata Card + Action Buttons
    auto* right_col = new QVBoxLayout();
    right_col->setSpacing(8);

    auto* title_lbl = new QLabel(&popup);
    title_lbl->setStyleSheet(QStringLiteral("color:#FFFFFF; font-size:15px; font-weight:800;"));
    auto* cat_lbl = new QLabel(&popup);
    cat_lbl->setStyleSheet(QStringLiteral("color:#38BDF8; font-size:12px; font-weight:600;"));
    auto* hint_lbl = new QLabel(&popup);
    hint_lbl->setWordWrap(true);
    hint_lbl->setStyleSheet(QStringLiteral("color:#94A3B8; font-size:11px;"));

    auto* preview_widget = new StormShaderLivePreviewWidget(&popup);

    // Mode toggle row
    auto* mode_row = new QHBoxLayout();
    mode_row->setSpacing(6);
    auto* btn_split = new QPushButton(StormLang(QStringLiteral("Разделение (До/После)"), QStringLiteral("Split (Before/After)")), &popup);
    auto* btn_after = new QPushButton(StormLang(QStringLiteral("Только шейдер"), QStringLiteral("Shader Only")), &popup);
    auto* btn_before = new QPushButton(StormLang(QStringLiteral("Оригинал"), QStringLiteral("Original")), &popup);
    btn_split->setCheckable(true);
    btn_after->setCheckable(true);
    btn_before->setCheckable(true);
    btn_split->setChecked(true);
    mode_row->addWidget(btn_split);
    mode_row->addWidget(btn_after);
    mode_row->addWidget(btn_before);
    mode_row->addStretch(1);

    auto sync_mode_buttons = [&](StormShaderLivePreviewWidget::PreviewMode m) {
        btn_split->setChecked(m == StormShaderLivePreviewWidget::PreviewMode::Split);
        btn_after->setChecked(m == StormShaderLivePreviewWidget::PreviewMode::After);
        btn_before->setChecked(m == StormShaderLivePreviewWidget::PreviewMode::Before);
        preview_widget->SetPreviewMode(m);
    };
    QObject::connect(btn_split, &QPushButton::clicked, &popup, [&]() { sync_mode_buttons(StormShaderLivePreviewWidget::PreviewMode::Split); });
    QObject::connect(btn_after, &QPushButton::clicked, &popup, [&]() { sync_mode_buttons(StormShaderLivePreviewWidget::PreviewMode::After); });
    QObject::connect(btn_before, &QPushButton::clicked, &popup, [&]() { sync_mode_buttons(StormShaderLivePreviewWidget::PreviewMode::Before); });

    const auto& catalog = GetRetroArchShaderCatalog();
    const int safe_cur = std::clamp(current_index, 0, static_cast<int>(catalog.size()) - 1);
    int staged_idx = safe_cur;

    auto update_preview_for = [&](int idx) {
        const int cidx = std::clamp(idx, 0, static_cast<int>(catalog.size()) - 1);
        const auto& e = catalog[static_cast<std::size_t>(cidx)];
        preview_widget->SetShaderIndex(cidx);
        title_lbl->setText(GetLocalizedName(e));
        cat_lbl->setText(GetLocalizedCategory(e));
        hint_lbl->setText(StormLang(
            QStringLiteral("Наведите или выберите любой шейдер слева, чтобы сравнить картинку в реальном времени. Потяните ползунок <> на предпросмотре."),
            QStringLiteral("Hover or select any shader on the left to compare visuals in real time. Drag the <> split handle on the preview.")));
    };

    auto rebuild_list = [&](const QString& filter_raw) {
        list_widget->clear();
        const QString filter = filter_raw.trimmed();
        QString last_cat;
        QListWidgetItem* item_to_select = nullptr;

        for (std::size_t i = 0; i < catalog.size(); ++i) {
            const auto& entry = catalog[i];
            const int bucket = category_bucket(static_cast<int>(i));
            if (active_cat_filter != -1 && bucket != active_cat_filter) {
                continue;
            }
            const QString qid = QString::fromUtf8(entry.id);
            const QString qcat = GetLocalizedCategory(entry);
            const QString qname = GetLocalizedName(entry);
            const QString qname_en = QString::fromUtf8(entry.name_en);
            const QString qname_ru = QString::fromUtf8(entry.name_ru);

            if (!filter.isEmpty()) {
                const bool match = qname.contains(filter, Qt::CaseInsensitive) ||
                                   qname_en.contains(filter, Qt::CaseInsensitive) ||
                                   qname_ru.contains(filter, Qt::CaseInsensitive) ||
                                   qid.contains(filter, Qt::CaseInsensitive) ||
                                   qcat.contains(filter, Qt::CaseInsensitive);
                if (!match) {
                    continue;
                }
            }

            if (qcat != last_cat) {
                last_cat = qcat;
                auto* hdr_item = new QListWidgetItem(qcat);
                hdr_item->setFlags(Qt::NoItemFlags);
                QFont f = hdr_item->font();
                f.setBold(true);
                hdr_item->setFont(f);
                hdr_item->setForeground(QColor(0, 229, 255));
                hdr_item->setBackground(QColor(15, 29, 52, 210));
                hdr_item->setSizeHint(QSize(372, 28));
                list_widget->addItem(hdr_item);
            }

            auto* item = new QListWidgetItem(QStringLiteral("   ") + qname);
            item->setData(Qt::UserRole, static_cast<int>(i));
            item->setSizeHint(QSize(372, 26));
            list_widget->addItem(item);
            if (static_cast<int>(i) == staged_idx || (!item_to_select && !filter.isEmpty())) {
                item_to_select = item;
            }
        }
        if (item_to_select) {
            list_widget->setCurrentItem(item_to_select);
            list_widget->scrollToItem(item_to_select, QAbstractItemView::PositionAtCenter);
        }
    };

    for (const auto& chip : chips) {
        auto* btn = new QPushButton(chip.label, &popup);
        btn->setCheckable(true);
        btn->setChecked(chip.id == -1);
        btn->setMinimumHeight(26);
        btn->setStyleSheet(QStringLiteral("padding: 3px 8px; font-size: 11px;"));
        const int cid = chip.id;
        QObject::connect(btn, &QPushButton::clicked, &popup, [&, btn, cid]() {
            active_cat_filter = cid;
            for (QPushButton* b : chip_buttons) {
                b->setChecked(b == btn);
            }
            rebuild_list(search_edit->text());
        });
        chip_buttons.push_back(btn);
        chip_row->addWidget(btn);
    }

    left_col->addLayout(chip_row);
    left_col->addWidget(list_widget, 1);

    // Bottom buttons row
    auto* action_row = new QHBoxLayout();
    action_row->setSpacing(8);
    auto* btn_none = new QPushButton(StormLang(QStringLiteral("Без шейдера"), QStringLiteral("No Shader")), &popup);
    auto* btn_cancel = new QPushButton(StormLang(QStringLiteral("Отмена"), QStringLiteral("Cancel")), &popup);
    auto* btn_apply = new QPushButton(StormLang(QStringLiteral("Применить"), QStringLiteral("Apply")), &popup);
    btn_apply->setProperty("stormPrimary", true);
    action_row->addWidget(btn_none);
    action_row->addStretch(1);
    action_row->addWidget(btn_cancel);
    action_row->addWidget(btn_apply);

    right_col->addWidget(title_lbl);
    right_col->addWidget(cat_lbl);
    right_col->addWidget(preview_widget, 1);
    right_col->addLayout(mode_row);
    right_col->addWidget(hint_lbl);
    right_col->addLayout(action_row);

    root->addLayout(left_col, 0);
    root->addLayout(right_col, 1);

    rebuild_list(QString());
    update_preview_for(staged_idx);

    QObject::connect(search_edit, &QLineEdit::textChanged, &popup, [&](const QString& txt) {
        rebuild_list(txt);
    });

    QObject::connect(list_widget, &QListWidget::itemEntered, &popup, [&](QListWidgetItem* item) {
        if (!item || !(item->flags() & Qt::ItemIsSelectable)) {
            return;
        }
        update_preview_for(item->data(Qt::UserRole).toInt());
    });

    QObject::connect(list_widget, &QListWidget::currentItemChanged, &popup, [&](QListWidgetItem* cur, QListWidgetItem*) {
        if (!cur || !(cur->flags() & Qt::ItemIsSelectable)) {
            return;
        }
        staged_idx = cur->data(Qt::UserRole).toInt();
        update_preview_for(staged_idx);
    });

    QObject::connect(list_widget, &QListWidget::itemDoubleClicked, &popup, [&](QListWidgetItem* item) {
        if (!item || !(item->flags() & Qt::ItemIsSelectable)) {
            return;
        }
        staged_idx = item->data(Qt::UserRole).toInt();
        if (on_selected) {
            on_selected(staged_idx);
        }
        popup.accept();
    });

    QObject::connect(btn_apply, &QPushButton::clicked, &popup, [&]() {
        if (on_selected) {
            on_selected(staged_idx);
        }
        popup.accept();
    });

    QObject::connect(btn_none, &QPushButton::clicked, &popup, [&]() {
        if (on_selected) {
            on_selected(0);
        }
        popup.accept();
    });

    QObject::connect(btn_cancel, &QPushButton::clicked, &popup, &QDialog::reject);

    QObject::connect(search_edit, &QLineEdit::returnPressed, &popup, [&]() {
        if (auto* cur = list_widget->currentItem()) {
            if (cur->flags() & Qt::ItemIsSelectable) {
                staged_idx = cur->data(Qt::UserRole).toInt();
                if (on_selected) {
                    on_selected(staged_idx);
                }
                popup.accept();
            }
        }
    });

    search_edit->setFocus();
    popup.exec();
}

} // namespace StormShaders
