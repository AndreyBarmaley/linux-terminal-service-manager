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

#ifndef _LTSM_XCB_KEYSYMS_
#define _LTSM_XCB_KEYSYMS_

#include <memory>
#include <cstdlib>
#include <boost/unordered/unordered_flat_map.hpp>

#include "xcb/xcb_keysyms.h"

namespace LTSM {
    struct XcbKeySymbolsDeleter {
        void operator()(xcb_key_symbols_t* ptr) const noexcept {
            if(ptr) {
                xcb_key_symbols_free(ptr);
            }
        }
    };

    using XcbKeySymbolsPtr = std::unique_ptr<xcb_key_symbols_t, XcbKeySymbolsDeleter>;

    struct ModuleKeySyms {
        boost::unordered_flat_map<xcb_keysym_t, xcb_keycode_t> maps_;
        XcbKeySymbolsPtr syms_;

        explicit ModuleKeySyms(xcb_connection_t*);
        ~ModuleKeySyms() = default;

        xcb_keycode_t getKeycode(xcb_keysym_t sym);
    };
}

#endif // LTSM_XCB_KEYSYMS_
