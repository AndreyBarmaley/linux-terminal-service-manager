/***********************************************************************
 *   Copyright © 2022 by Andrey Afletdinov <public.irkutsk@gmail.com>  *
 *                                                                     *
 *   Part of the LTSM: Linux Terminal Service Manager:                 *
 *   https://github.com/AndreyBarmaley/linux-terminal-service-manager  *
 *                                                                     *
 *   This program is free software;                                    *
 *   you can redistribute it and/or modify it under the terms of the   *
 *   GNU Affero General Public License as published by the             *
 *   Free Software Foundation; either version 3 of the License, or     *
 *   (at your option) any later version.                               *
 *                                                                     *
 *   This program is distributed in the hope that it will be useful,   *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of    *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.              *
 *   See the GNU Affero General Public License for more details.       *
 *                                                                     *
 *   You should have received a copy of the                            *
 *   GNU Affero General Public License along with this program;        *
 *   if not, write to the Free Software Foundation, Inc.,              *
 *   59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.         *
 **********************************************************************/

#ifndef _LIBRFB_X11SRV_
#define _LIBRFB_X11SRV_

#include <memory>
#include <atomic>

#include <boost/unordered/unordered_flat_map.hpp>

#include "librfb_server.h"
#include "ltsm_xcb_keysyms.h"

namespace LTSM {
    namespace RFB {
        class X11Server : public ServerEncoder, public XCB::SelectionSource, public XCB::SelectionRecipient, protected XCB::RootDisplay {
            boost::asio::io_context & ioc_;

            std::vector<uint8_t> clientClipboard_;

            boost::asio::signal_set signals_;
            boost::asio::cancellation_signal xcb_cancel_;
            boost::asio::cancellation_signal rfb_cancel_;
            boost::asio::cancellation_signal send_cancel_;
            boost::asio::cancellation_signal srv_cancel_;
            boost::asio::steady_timer clipboard_ready_;

            std::unique_ptr<ModuleKeySyms> mod_keysyms_;

            std::atomic<xcb_rectangle_t> clientRegion_;
            std::atomic<xcb_rectangle_t> continueUpdateRegion_;

            std::atomic<uint16_t> randrSequence_{0};
            std::atomic<uint32_t> clientUpdateCursorSerial_{0};
            boost::unordered_flat_map<uint32_t, XCB::Region> cursorsCache_;

            XCB::ShmIdShared shm;
            std::optional<TimePoint> damage_tp_;

            int rfbExitCode_ = 0;
	    const uint32_t fpsMax_ = 22;
            uint16_t clipLocalTypes_ = 0;
            uint16_t clipRemoteTypes_ = 0;
            uint16_t pressedButtons_ = 0;
            uint16_t pressedModKeys_ = 0;

          protected:
            boost::asio::awaitable<void> rfbStart(void);
            void rfbStop(void);

            // root display
            void xcbDamageNotifyEvent(const xcb_rectangle_t &, uint8_t level) override;
            void xcbFixesCursorChangedEvent(uint32_t cursor_serial) override;
            void xcbRandrScreenChangedEvent(const XCB::Size &, const xcb_randr_notify_event_t &) override;
            void xcbRandrScreenSetSizeEvent(const XCB::Size &) override;
            void xcbDisplayConnectedEvent(void) override;

            // selection source
            std::vector<xcb_atom_t> selectionSourceTargets(void) const override;
            bool selectionSourceReady(xcb_atom_t) const override;
            size_t selectionSourceSize(xcb_atom_t) const override;
            std::vector<uint8_t> selectionSourceData(xcb_atom_t, size_t offset, uint32_t length) const override;

            // selection recipient
            void selectionReceiveData(xcb_atom_t, std::vector<uint8_t>&&) override;
            void selectionReceiveTargets(const xcb_atom_t* beg, const xcb_atom_t* end) override;
            void selectionChangedEvent(void) override;

            // encoder stream
            bool isDisplaySize(const XCB::Size&) const override;

            // server encoder
            void serverScreenUpdateRequest(void) override;
            void serverScreenUpdateRequest(const XCB::Region &) override;
            void serverEncoderInitEvent(int enc) override;
            XcbFrameBuffer serverFrameBuffer(const XCB::Region &) const override;
            
            // ext clipboard
            uint16_t extClipboardLocalTypes(void) const override;
            boost::asio::awaitable<clipboard_buf> extClipboardLocalDataAwait(uint16_t type) override;
            void extClipboardRemoteData(uint16_t type, std::vector<uint8_t>&&) override;
            void extClipboardRemoteTypes(uint16_t types) override;
            boost::asio::awaitable<bool> extClipboardSourceReadyAwait(xcb_atom_t atom);
            void extClipboardSendBuf(std::vector<uint8_t>&&) override;

            XCB::Region getClientRegion(void) const;

            void xcbShmInit(uid_t = 0, const XCB::Size* sz = nullptr);

            XCB::Size xcbDisplaySize(void) const;
            uint16_t  xcbDisplayDepth(void) const;

            boost::asio::awaitable<void> xcbEventsLoop(void);
            boost::asio::awaitable<void> rfbRecvMessagesAwait(void);
            boost::asio::awaitable<void> rfbSendMessagesAwait(void);
            boost::asio::awaitable<void> signalsHandler(void);
            boost::asio::awaitable<void> minFpsHandler(void);
            void sendDamageFb(void);
            void sendUpdateFb(void);
            void sendUpdateCursor(uint32_t);

            // server interface
            virtual void stop(void) noexcept = 0;

            virtual bool rfbClipboardEnable(void) const = 0;
            virtual SecurityInfo rfbSecurityInfo(void) const = 0;
            virtual int rfbUserKeycode(uint32_t) const = 0;

            // x11 server events
            virtual boost::asio::awaitable<void> connectorHandshakeVersionAwait(void) { co_return; }
            virtual void serverSecurityInitEvent(void) {/* empty */}
            virtual void serverConnectedEvent(void) {/* empty */}
            virtual void serverDisplayResizedEvent(const XCB::Size &) {/* empty */}
            virtual void serverEncodingsEvent(void) {/* empty */}
            virtual void serverFrameBufferModifyEvent(FrameBuffer &) const {/* empty */}

            void cursorRequest(uint32_t);

          public:
            X11Server(boost::asio::io_context & ctx)
                : RFB::ServerEncoder(ctx.get_executor()), ioc_{ctx}, signals_{ctx.get_executor()},
                    clipboard_ready_{ctx.get_executor()} {}
            ~X11Server() = default;

            boost::asio::awaitable<int> rfbCommunicationAwait(void);

            // server encoder events
            void serverRecvPixelFormatEvent(const PixelFormat &, bool bigEndian) override;
            void serverRecvSetEncodingsEvent(const std::vector<int> &) override;
            void serverRecvKeyEvent(bool pressed, uint32_t keysym) override;
            void serverRecvKeyClickEvent(uint32_t keysym, uint16_t scancode, uint8_t mod) override;
            void serverRecvPointerEvent(uint8_t buttons, uint16_t posx, uint16_t posy) override;
            void serverRecvCutTextEvent(std::vector<uint8_t> &&) override;
            void serverRecvFBUpdateEvent(bool incremental, const XCB::Region &) override;
            void serverRecvDesktopSizeEvent(std::vector<RFB::ScreenInfo>&&) override;
            void serverRecvSetContinuousUpdatesEvent(bool enable, const XCB::Region & reg) override;
        };
    }
}

#endif // _LIBRFB_X11SRV_
