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

#ifndef _LTSM_SDL_KEYSYMS_
#define _LTSM_SDL_KEYSYMS_

#include <cstdint>

#ifdef __UNIX__
#include "X11/keysym.h"
#endif

#include "SDL_scancode.h"

namespace LTSM::SDL {
    uint8_t packMod(uint16_t mod);
    uint16_t unpackMod(uint8_t packed);

    bool isModScancode(SDL_Scancode);
    SDL_Scancode scancodeMod(uint16_t);

#ifdef __UNIX__
 #ifndef xcb_keysym_t
  #define xcb_keysym_t uint32_t
 #endif

    xcb_keysym_t scancodeToX11Keysym(SDL_Scancode);
#endif
}

#endif // LTSM_SDL_KEYSYMS_
