// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QKeyEvent>
#include <QtGlobal>
#include <qnamespace.h>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#ifdef near
#undef near
#endif
#ifdef far
#undef far
#endif
#endif

namespace StormInput {

namespace detail {

inline bool IsLayoutInvariantQtKey(int key) {
    if (key >= Qt::Key_F1 && key <= Qt::Key_F24) {
        return true;
    }
    switch (key) {
    case Qt::Key_Escape:
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
    case Qt::Key_Backspace:
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
    case Qt::Key_Shift:
    case Qt::Key_Control:
    case Qt::Key_Alt:
    case Qt::Key_AltGr:
    case Qt::Key_Meta:
    case Qt::Key_Super_L:
    case Qt::Key_Super_R:
    case Qt::Key_Insert:
    case Qt::Key_Delete:
    case Qt::Key_Home:
    case Qt::Key_End:
    case Qt::Key_PageUp:
    case Qt::Key_PageDown:
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Up:
    case Qt::Key_Down:
    case Qt::Key_CapsLock:
    case Qt::Key_NumLock:
    case Qt::Key_ScrollLock:
    case Qt::Key_Print:
    case Qt::Key_SysReq:
    case Qt::Key_Pause:
    case Qt::Key_Menu:
        return true;
    default:
        return false;
    }
}

inline int CyrillicToUsQwertyQtKey(int key) {
    switch (key) {
    // Row 0: Yo -> `
    case 0x0401: // CYRILLIC CAPITAL LETTER IO
    case 0x0451: // CYRILLIC SMALL LETTER IO
        return Qt::Key_QuoteLeft;
    // Row 1: Й Ц У К Е Н Г Ш Щ З Х Ъ
    case 0x0419: case 0x0439: return Qt::Key_Q;
    case 0x0426: case 0x0446: return Qt::Key_W;
    case 0x0423: case 0x0443: return Qt::Key_E;
    case 0x041A: case 0x043A: return Qt::Key_R;
    case 0x0415: case 0x0435: return Qt::Key_T;
    case 0x041D: case 0x043D: return Qt::Key_Y;
    case 0x0413: case 0x0433: return Qt::Key_U;
    case 0x0428: case 0x0448: return Qt::Key_I;
    case 0x0429: case 0x0449: return Qt::Key_O;
    case 0x0417: case 0x0437: return Qt::Key_P;
    case 0x0425: case 0x0445: return Qt::Key_BracketLeft;
    case 0x042A: case 0x044A:
    case 0x0407: case 0x0457: // Ukrainian Yi
        return Qt::Key_BracketRight;
    // Row 2: Ф Ы В А П Р О Л Д Ж Э
    case 0x0424: case 0x0444: return Qt::Key_A;
    case 0x042B: case 0x044B:
    case 0x0406: case 0x0456: // Ukrainian I
        return Qt::Key_S;
    case 0x0412: case 0x0432: return Qt::Key_D;
    case 0x0410: case 0x0430: return Qt::Key_F;
    case 0x041F: case 0x043F: return Qt::Key_G;
    case 0x0420: case 0x0440: return Qt::Key_H;
    case 0x041E: case 0x043E: return Qt::Key_J;
    case 0x041B: case 0x043B: return Qt::Key_K;
    case 0x0414: case 0x0434: return Qt::Key_L;
    case 0x0416: case 0x0436: return Qt::Key_Semicolon;
    case 0x042D: case 0x044D:
    case 0x0404: case 0x0454: // Ukrainian Ye
        return Qt::Key_Apostrophe;
    // Row 3: Я Ч С М И Т Ь Б Ю
    case 0x042F: case 0x044F: return Qt::Key_Z;
    case 0x0427: case 0x0447: return Qt::Key_X;
    case 0x0421: case 0x0441: return Qt::Key_C;
    case 0x041C: case 0x043C: return Qt::Key_V;
    case 0x0418: case 0x0438: return Qt::Key_B;
    case 0x0422: case 0x0442: return Qt::Key_N;
    case 0x042C: case 0x044C: return Qt::Key_M;
    case 0x0411: case 0x0431: return Qt::Key_Comma;
    case 0x042E: case 0x044E: return Qt::Key_Period;
    case 0x0490: case 0x0491: // Ukrainian Ghe with upturn
        return Qt::Key_Backslash;
    default:
        return 0;
    }
}

#ifdef _WIN32
inline int WinVkToUsQtKey(UINT vk) {
    if (vk >= '0' && vk <= '9') {
        return Qt::Key_0 + static_cast<int>(vk - '0');
    }
    if (vk >= 'A' && vk <= 'Z') {
        return Qt::Key_A + static_cast<int>(vk - 'A');
    }
    switch (vk) {
    case VK_OEM_1: return Qt::Key_Semicolon;
    case VK_OEM_PLUS: return Qt::Key_Equal;
    case VK_OEM_COMMA: return Qt::Key_Comma;
    case VK_OEM_MINUS: return Qt::Key_Minus;
    case VK_OEM_PERIOD: return Qt::Key_Period;
    case VK_OEM_2: return Qt::Key_Slash;
    case VK_OEM_3: return Qt::Key_QuoteLeft;
    case VK_OEM_4: return Qt::Key_BracketLeft;
    case VK_OEM_5: return Qt::Key_Backslash;
    case VK_OEM_6: return Qt::Key_BracketRight;
    case VK_OEM_7: return Qt::Key_Apostrophe;
    case VK_OEM_102: return Qt::Key_Less;
    default: return 0;
    }
}
#endif

} // namespace detail

inline int ResolveCanonicalPhysicalQtKeyFromScancode(quint32 native_scancode, int fallback_key,
                                                     Qt::KeyboardModifiers mods = Qt::NoModifier,
                                                     quint32 native_vk = 0) {
    if (detail::IsLayoutInvariantQtKey(fallback_key)) {
        return fallback_key;
    }

#ifdef _WIN32
    if (native_vk != 0) {
        if (native_vk >= VK_NUMPAD0 && native_vk <= VK_NUMPAD9) {
            return Qt::Key_0 + static_cast<int>(native_vk - VK_NUMPAD0);
        }
        switch (native_vk) {
        case VK_MULTIPLY: return Qt::Key_Asterisk;
        case VK_ADD: return Qt::Key_Plus;
        case VK_SEPARATOR: return Qt::Key_Comma;
        case VK_SUBTRACT: return Qt::Key_Minus;
        case VK_DECIMAL: return Qt::Key_Period;
        case VK_DIVIDE: return Qt::Key_Slash;
        default: break;
        }
    }
#endif

    if ((mods & Qt::KeypadModifier) != 0 && fallback_key != Qt::Key_unknown && fallback_key != 0) {
        if (fallback_key == Qt::Key_Comma) {
            return Qt::Key_Period;
        }
        return fallback_key;
    }

#ifdef _WIN32
    if (native_scancode != 0 && (native_scancode & 0x100u) == 0) {
        const quint32 sc = native_scancode & 0xFFu;
        switch (sc) {
        case 0x02: return Qt::Key_1;
        case 0x03: return Qt::Key_2;
        case 0x04: return Qt::Key_3;
        case 0x05: return Qt::Key_4;
        case 0x06: return Qt::Key_5;
        case 0x07: return Qt::Key_6;
        case 0x08: return Qt::Key_7;
        case 0x09: return Qt::Key_8;
        case 0x0A: return Qt::Key_9;
        case 0x0B: return Qt::Key_0;
        case 0x0C: return Qt::Key_Minus;
        case 0x0D: return Qt::Key_Equal;
        case 0x10: return Qt::Key_Q;
        case 0x11: return Qt::Key_W;
        case 0x12: return Qt::Key_E;
        case 0x13: return Qt::Key_R;
        case 0x14: return Qt::Key_T;
        case 0x15: return Qt::Key_Y;
        case 0x16: return Qt::Key_U;
        case 0x17: return Qt::Key_I;
        case 0x18: return Qt::Key_O;
        case 0x19: return Qt::Key_P;
        case 0x1A: return Qt::Key_BracketLeft;
        case 0x1B: return Qt::Key_BracketRight;
        case 0x1E: return Qt::Key_A;
        case 0x1F: return Qt::Key_S;
        case 0x20: return Qt::Key_D;
        case 0x21: return Qt::Key_F;
        case 0x22: return Qt::Key_G;
        case 0x23: return Qt::Key_H;
        case 0x24: return Qt::Key_J;
        case 0x25: return Qt::Key_K;
        case 0x26: return Qt::Key_L;
        case 0x27: return Qt::Key_Semicolon;
        case 0x28: return Qt::Key_Apostrophe;
        case 0x29: return Qt::Key_QuoteLeft;
        case 0x2B: return Qt::Key_Backslash;
        case 0x2C: return Qt::Key_Z;
        case 0x2D: return Qt::Key_X;
        case 0x2E: return Qt::Key_C;
        case 0x2F: return Qt::Key_V;
        case 0x30: return Qt::Key_B;
        case 0x31: return Qt::Key_N;
        case 0x32: return Qt::Key_M;
        case 0x33: return Qt::Key_Comma;
        case 0x34: return Qt::Key_Period;
        case 0x35: return Qt::Key_Slash;
        case 0x56: return Qt::Key_Less;
        default: break;
        }

        static const HKL us_hkl = LoadKeyboardLayoutW(L"00000409", 0);
        if (us_hkl != nullptr) {
            const UINT mapped_vk = MapVirtualKeyExW(sc, MAPVK_VSC_TO_VK_EX, us_hkl);
            if (const int mapped = detail::WinVkToUsQtKey(mapped_vk); mapped != 0) {
                return mapped;
            }
        }
    }
#elif !defined(__APPLE__)
    if (native_scancode != 0) {
        switch (native_scancode) {
        case 10: return Qt::Key_1;
        case 11: return Qt::Key_2;
        case 12: return Qt::Key_3;
        case 13: return Qt::Key_4;
        case 14: return Qt::Key_5;
        case 15: return Qt::Key_6;
        case 16: return Qt::Key_7;
        case 17: return Qt::Key_8;
        case 18: return Qt::Key_9;
        case 19: return Qt::Key_0;
        case 20: return Qt::Key_Minus;
        case 21: return Qt::Key_Equal;
        case 24: return Qt::Key_Q;
        case 25: return Qt::Key_W;
        case 26: return Qt::Key_E;
        case 27: return Qt::Key_R;
        case 28: return Qt::Key_T;
        case 29: return Qt::Key_Y;
        case 30: return Qt::Key_U;
        case 31: return Qt::Key_I;
        case 32: return Qt::Key_O;
        case 33: return Qt::Key_P;
        case 34: return Qt::Key_BracketLeft;
        case 35: return Qt::Key_BracketRight;
        case 38: return Qt::Key_A;
        case 39: return Qt::Key_S;
        case 40: return Qt::Key_D;
        case 41: return Qt::Key_F;
        case 42: return Qt::Key_G;
        case 43: return Qt::Key_H;
        case 44: return Qt::Key_J;
        case 45: return Qt::Key_K;
        case 46: return Qt::Key_L;
        case 47: return Qt::Key_Semicolon;
        case 48: return Qt::Key_Apostrophe;
        case 49: return Qt::Key_QuoteLeft;
        case 51: return Qt::Key_Backslash;
        case 52: return Qt::Key_Z;
        case 53: return Qt::Key_X;
        case 54: return Qt::Key_C;
        case 55: return Qt::Key_V;
        case 56: return Qt::Key_B;
        case 57: return Qt::Key_N;
        case 58: return Qt::Key_M;
        case 59: return Qt::Key_Comma;
        case 60: return Qt::Key_Period;
        case 61: return Qt::Key_Slash;
        case 94: return Qt::Key_Less;
        default: break;
        }
    }
#else
    // macOS Carbon kVK_ANSI_* virtual key codes
    switch (native_vk) {
    case 0x00: return Qt::Key_A;
    case 0x01: return Qt::Key_S;
    case 0x02: return Qt::Key_D;
    case 0x03: return Qt::Key_F;
    case 0x04: return Qt::Key_H;
    case 0x05: return Qt::Key_G;
    case 0x06: return Qt::Key_Z;
    case 0x07: return Qt::Key_X;
    case 0x08: return Qt::Key_C;
    case 0x09: return Qt::Key_V;
    case 0x0A: return Qt::Key_Less;
    case 0x0B: return Qt::Key_B;
    case 0x0C: return Qt::Key_Q;
    case 0x0D: return Qt::Key_W;
    case 0x0E: return Qt::Key_E;
    case 0x0F: return Qt::Key_R;
    case 0x10: return Qt::Key_Y;
    case 0x11: return Qt::Key_T;
    case 0x12: return Qt::Key_1;
    case 0x13: return Qt::Key_2;
    case 0x14: return Qt::Key_3;
    case 0x15: return Qt::Key_4;
    case 0x16: return Qt::Key_6;
    case 0x17: return Qt::Key_5;
    case 0x18: return Qt::Key_Equal;
    case 0x19: return Qt::Key_9;
    case 0x1A: return Qt::Key_7;
    case 0x1B: return Qt::Key_Minus;
    case 0x1C: return Qt::Key_8;
    case 0x1D: return Qt::Key_0;
    case 0x1E: return Qt::Key_BracketRight;
    case 0x1F: return Qt::Key_O;
    case 0x20: return Qt::Key_U;
    case 0x21: return Qt::Key_BracketLeft;
    case 0x22: return Qt::Key_I;
    case 0x23: return Qt::Key_P;
    case 0x25: return Qt::Key_L;
    case 0x26: return Qt::Key_J;
    case 0x27: return Qt::Key_Apostrophe;
    case 0x28: return Qt::Key_K;
    case 0x29: return Qt::Key_Semicolon;
    case 0x2A: return Qt::Key_Backslash;
    case 0x2B: return Qt::Key_Comma;
    case 0x2C: return Qt::Key_Slash;
    case 0x2D: return Qt::Key_N;
    case 0x2E: return Qt::Key_M;
    case 0x2F: return Qt::Key_Period;
    case 0x32: return Qt::Key_QuoteLeft;
    default: break;
    }
#endif

    if (const int cyr = detail::CyrillicToUsQwertyQtKey(fallback_key); cyr != 0) {
        return cyr;
    }
    if (fallback_key >= 'a' && fallback_key <= 'z') {
        return Qt::Key_A + (fallback_key - 'a');
    }
    return fallback_key;
}

inline int ResolveCanonicalPhysicalQtKey(const QKeyEvent* event) {
    if (!event) {
        return Qt::Key_unknown;
    }
    return ResolveCanonicalPhysicalQtKeyFromScancode(
        event->nativeScanCode(), event->key(), event->modifiers(), event->nativeVirtualKey());
}

} // namespace StormInput
