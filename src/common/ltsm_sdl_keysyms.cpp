/***************************************************************************
 *   Copyright © 2026 by Andrey Afletdinov <public.irkutsk@gmail.com>      *
 *                                                                         *
 *   Part of the LTSM: Linux Terminal Service Manager:                     *
 *   https://github.com/AndreyBarmaley/linux-terminal-service-manager      *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 3 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.             *
 ***************************************************************************/

#include <array>

#include "SDL.h"
#include "ltsm_sdl_keysyms.h"

namespace LTSM::SDL {
#ifdef __UNIX__

#ifndef XCB_NO_SYMBOL
#define XCB_NO_SYMBOL 0L
#endif

    constexpr std::array<xcb_keysym_t, SDL_NUM_SCANCODES> build_scancode_to_keysym_table() {
        std::array<xcb_keysym_t, SDL_NUM_SCANCODES> table{};
        table.fill(XCB_NO_SYMBOL);

        // letters
        table[SDL_SCANCODE_A] = XK_a;
        table[SDL_SCANCODE_B] = XK_b;
        table[SDL_SCANCODE_C] = XK_c;
        table[SDL_SCANCODE_D] = XK_d;
        table[SDL_SCANCODE_E] = XK_e;
        table[SDL_SCANCODE_F] = XK_f;
        table[SDL_SCANCODE_G] = XK_g;
        table[SDL_SCANCODE_H] = XK_h;
        table[SDL_SCANCODE_I] = XK_i;
        table[SDL_SCANCODE_J] = XK_j;
        table[SDL_SCANCODE_K] = XK_k;
        table[SDL_SCANCODE_L] = XK_l;
        table[SDL_SCANCODE_M] = XK_m;
        table[SDL_SCANCODE_N] = XK_n;
        table[SDL_SCANCODE_O] = XK_o;
        table[SDL_SCANCODE_P] = XK_p;
        table[SDL_SCANCODE_Q] = XK_q;
        table[SDL_SCANCODE_R] = XK_r;
        table[SDL_SCANCODE_S] = XK_s;
        table[SDL_SCANCODE_T] = XK_t;
        table[SDL_SCANCODE_U] = XK_u;
        table[SDL_SCANCODE_V] = XK_v;
        table[SDL_SCANCODE_W] = XK_w;
        table[SDL_SCANCODE_X] = XK_x;
        table[SDL_SCANCODE_Y] = XK_y;
        table[SDL_SCANCODE_Z] = XK_z;

        // numbers
        table[SDL_SCANCODE_1] = XK_1;
        table[SDL_SCANCODE_2] = XK_2;
        table[SDL_SCANCODE_3] = XK_3;
        table[SDL_SCANCODE_4] = XK_4;
        table[SDL_SCANCODE_5] = XK_5;
        table[SDL_SCANCODE_6] = XK_6;
        table[SDL_SCANCODE_7] = XK_7;
        table[SDL_SCANCODE_8] = XK_8;
        table[SDL_SCANCODE_9] = XK_9;
        table[SDL_SCANCODE_0] = XK_0;

        // func keys F1 - F12
        table[SDL_SCANCODE_F1]  = XK_F1;
        table[SDL_SCANCODE_F2]  = XK_F2;
        table[SDL_SCANCODE_F3]  = XK_F3;
        table[SDL_SCANCODE_F4]  = XK_F4;
        table[SDL_SCANCODE_F5]  = XK_F5;
        table[SDL_SCANCODE_F6]  = XK_F6;
        table[SDL_SCANCODE_F7]  = XK_F7;
        table[SDL_SCANCODE_F8]  = XK_F8;
        table[SDL_SCANCODE_F9]  = XK_F9;
        table[SDL_SCANCODE_F10] = XK_F10;
        table[SDL_SCANCODE_F11] = XK_F11;
        table[SDL_SCANCODE_F12] = XK_F12;

        // control keys
        table[SDL_SCANCODE_RETURN]    = XK_Return;
        table[SDL_SCANCODE_ESCAPE]    = XK_Escape;
        table[SDL_SCANCODE_BACKSPACE] = XK_BackSpace;
        table[SDL_SCANCODE_TAB]       = XK_Tab;
        table[SDL_SCANCODE_SPACE]     = XK_space;
        table[SDL_SCANCODE_CAPSLOCK]  = XK_Caps_Lock;
        table[SDL_SCANCODE_NUMLOCKCLEAR] = XK_Num_Lock;
        table[SDL_SCANCODE_SCROLLLOCK]   = XK_Scroll_Lock;
        table[SDL_SCANCODE_PRINTSCREEN]  = XK_Print;
        table[SDL_SCANCODE_PAUSE]        = XK_Pause;

        // navigation/arrows
        table[SDL_SCANCODE_INSERT]   = XK_Insert;
        table[SDL_SCANCODE_HOME]     = XK_Home;
        table[SDL_SCANCODE_PAGEUP]   = XK_Page_Up;
        table[SDL_SCANCODE_DELETE]   = XK_Delete;
        table[SDL_SCANCODE_END]      = XK_End;
        table[SDL_SCANCODE_PAGEDOWN] = XK_Page_Down;
        table[SDL_SCANCODE_RIGHT]    = XK_Right;
        table[SDL_SCANCODE_LEFT]     = XK_Left;
        table[SDL_SCANCODE_DOWN]     = XK_Down;
        table[SDL_SCANCODE_UP]       = XK_Up;

        // punctuation
        table[SDL_SCANCODE_MINUS]        = XK_minus;
        table[SDL_SCANCODE_EQUALS]       = XK_equal;
        table[SDL_SCANCODE_LEFTBRACKET]  = XK_bracketleft;
        table[SDL_SCANCODE_RIGHTBRACKET] = XK_bracketright;
        table[SDL_SCANCODE_BACKSLASH]    = XK_backslash;
        table[SDL_SCANCODE_SEMICOLON]    = XK_semicolon;
        table[SDL_SCANCODE_APOSTROPHE]   = XK_apostrophe;
        table[SDL_SCANCODE_GRAVE]        = XK_grave;
        table[SDL_SCANCODE_COMMA]        = XK_comma;
        table[SDL_SCANCODE_PERIOD]       = XK_period;
        table[SDL_SCANCODE_SLASH]        = XK_slash;

        // Модификаторы
        table[SDL_SCANCODE_LCTRL]  = XK_Control_L;
        table[SDL_SCANCODE_LSHIFT] = XK_Shift_L;
        table[SDL_SCANCODE_LALT]   = XK_Alt_L;
        table[SDL_SCANCODE_LGUI]   = XK_Super_L;
        table[SDL_SCANCODE_RCTRL]  = XK_Control_R;
        table[SDL_SCANCODE_RSHIFT] = XK_Shift_R;
        table[SDL_SCANCODE_RALT]   = XK_Alt_R;
        table[SDL_SCANCODE_RGUI]   = XK_Super_R;

        // Numpad
        table[SDL_SCANCODE_KP_DIVIDE]   = XK_KP_Divide;
        table[SDL_SCANCODE_KP_MULTIPLY] = XK_KP_Multiply;
        table[SDL_SCANCODE_KP_MINUS]    = XK_KP_Subtract;
        table[SDL_SCANCODE_KP_PLUS]     = XK_KP_Add;
        table[SDL_SCANCODE_KP_ENTER]    = XK_KP_Enter;
        table[SDL_SCANCODE_KP_1]        = XK_KP_1;
        table[SDL_SCANCODE_KP_2]        = XK_KP_2;
        table[SDL_SCANCODE_KP_3]        = XK_KP_3;
        table[SDL_SCANCODE_KP_4]        = XK_KP_4;
        table[SDL_SCANCODE_KP_5]        = XK_KP_5;
        table[SDL_SCANCODE_KP_6]        = XK_KP_6;
        table[SDL_SCANCODE_KP_7]        = XK_KP_7;
        table[SDL_SCANCODE_KP_8]        = XK_KP_8;
        table[SDL_SCANCODE_KP_9]        = XK_KP_9;
        table[SDL_SCANCODE_KP_0]        = XK_KP_0;
        table[SDL_SCANCODE_KP_PERIOD]   = XK_KP_Decimal;

        return table;
    }

    xcb_keysym_t scancodeToX11Keysym(SDL_Scancode sc) {
        static constexpr auto kTable = build_scancode_to_keysym_table();

        if(sc < 0 || sc >= SDL_NUM_SCANCODES) {
            return XCB_NO_SYMBOL;
        }

        return kTable[sc];
    }
#endif

    uint8_t packMod(uint16_t mod) {
        uint8_t ret = 0;
        if(mod & KMOD_LSHIFT) ret |= 0x01;
        if(mod & KMOD_RSHIFT) ret |= 0x02;
        if(mod & KMOD_LCTRL) ret |= 0x04;
        if(mod & KMOD_RCTRL) ret |= 0x08;
        if(mod & KMOD_LALT) ret |= 0x10;
        if(mod & KMOD_RALT) ret |= 0x20;
        if(mod & KMOD_CAPS) ret |= 0x40;
        if(mod & KMOD_NUM) ret |= 0x80;
        return ret;
    }

    uint16_t unpackMod(uint8_t mod) {
        uint8_t ret = 0;
        if(mod & 0x01) ret |= KMOD_LSHIFT;
        if(mod & 0x02) ret |= KMOD_RSHIFT;
        if(mod & 0x04) ret |= KMOD_LCTRL;
        if(mod & 0x08) ret |= KMOD_RCTRL;
        if(mod & 0x10) ret |= KMOD_LALT;
        if(mod & 0x20) ret |= KMOD_RALT;
        if(mod & 0x40) ret |= KMOD_CAPS;
        if(mod & 0x80) ret |= KMOD_NUM;
        return ret;
    }

    SDL_Scancode scancodeMod(uint16_t mod) {
        switch(mod) {
            case KMOD_LALT: return SDL_SCANCODE_LALT;
            case KMOD_RALT: return SDL_SCANCODE_RALT;
            case KMOD_LCTRL: return SDL_SCANCODE_LCTRL;
            case KMOD_RCTRL: return SDL_SCANCODE_RCTRL;
            case KMOD_LSHIFT: return SDL_SCANCODE_LSHIFT;
            case KMOD_RSHIFT: return SDL_SCANCODE_RSHIFT;
            case KMOD_CAPS: return SDL_SCANCODE_CAPSLOCK;
            case KMOD_NUM: return SDL_SCANCODE_NUMLOCKCLEAR;
            default: break;
        }
        return SDL_SCANCODE_UNKNOWN;
    }

    bool isModScancode(SDL_Scancode scancode) {
        switch(scancode) {
            case SDL_SCANCODE_LALT:
            case SDL_SCANCODE_RALT:
            case SDL_SCANCODE_LCTRL:
            case SDL_SCANCODE_RCTRL:
            case SDL_SCANCODE_LSHIFT:
            case SDL_SCANCODE_RSHIFT:
            case SDL_SCANCODE_CAPSLOCK:
            case SDL_SCANCODE_NUMLOCKCLEAR:
            return true;
            default: break;
        }
        return false;
    }
}
