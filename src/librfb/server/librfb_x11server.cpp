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

#include <sys/stat.h>

#include <tuple>
#include <chrono>

#include "ltsm_application.h"
#include "librfb_x11server.h"

#include "ltsm_sdl_keysyms.h"
#include "ltsm_xcb_keysyms.h"

#ifdef LTSM_ENCODING_FFMPEG
#include "librfb_ffmpeg.h"
#endif

using namespace boost;
using namespace std::chrono_literals;

namespace LTSM {
    XCB::Region RFB::X11Server::getClientRegion(void) const {
        return XCB::Rectangle(clientRegion_.load());
    }

    void RFB::X11Server::xcbDamageNotifyEvent(const xcb_rectangle_t &, uint8_t) {
        setFlag(ServerFlags::DesktopScreenDamaged);
    }

    void RFB::X11Server::xcbFixesCursorChangedEvent([[maybe_unused]] uint32_t cursor_serial) {
        if(clientUpdateCursorSupported()) {
            setFlag(ServerFlags::XcbCursorChanged);
        } else {
            Application::warning("{}: CursorUpdate not supported", NS_FuncNameV);
        }
    }

    void RFB::X11Server::xcbDisplayConnectedEvent(void) {
        ExtClip::x11AtomsUpdate(*this);

        if(serverDisplayNoDamage()) {
            XCB::RootDisplay::extensionDisable(XCB::Module::DAMAGE);
        }

        if(rfbClipboardEnable()) {
            // init selection copy
            selectionChangedEvent();
        } else {
            XCB::RootDisplay::extensionDisable(XCB::Module::SELECTION_COPY);
            XCB::RootDisplay::extensionDisable(XCB::Module::SELECTION_PASTE);
        }

        if(clientLtsmCursor()) {
            asio::dispatch(xcb_strand(), [this]() {
                // update first cursor
                lastCursorId_ = 0;
                setFlag(ServerFlags::XcbCursorChanged);
            });
        }

        mod_keysyms_ = std::make_unique<ModuleKeySyms>(RootDisplay::xcb_ptr());
    }

    void RFB::X11Server::xcbRandrScreenSetSizeEvent(const XCB::Size & wsz) {
        Application::info("{}: size: {}", NS_FuncNameV, wsz);
        setFlag(ServerFlags::DesktopResizeProcessed);
    }

    void RFB::X11Server::xcbRandrScreenChangedEvent(const XCB::Size & wsz, const xcb_randr_notify_event_t & notify) {
        Application::info("{}: size: {}, sequence: {}", NS_FuncNameV, wsz, notify.sequence);

        asio::co_spawn(rfb_strand(), [this, wsz, notify]() -> asio::awaitable<void> {
            xcbShmInit(0, & wsz);

            resetFlag(ServerFlags::DesktopResizeProcessed);
            serverDisplayResizedEvent(wsz);

            if(clientDesktopResizeSupported()) {
                auto status = randrSequence_.load() == notify.sequence ?
                          RFB::DesktopResizeStatus::ClientSide : RFB::DesktopResizeStatus::ServerRuntime;

                if(status == RFB::DesktopResizeStatus::ServerRuntime) {
                    sendEncodingDesktopResize(status, RFB::DesktopResizeError::NoError, wsz);
                    displayResizeEvent(wsz);
                } else if(clientDesktopResizeNegotiation()) {
                    // clientSide
                    sendEncodingDesktopResize(status, RFB::DesktopResizeError::NoError, wsz);
                    displayResizeEvent(wsz);
                    resetFlag(ClientFlags::DesktopResizeNegotiation);
                }
            }

            // FIXME check it
            auto ex = co_await asio::this_coro::executor;
            asio::steady_timer tm_delay{ex, 100ms};
            co_await tm_delay.async_wait(asio::use_awaitable);

            // full update
            serverScreenUpdateRequest();

            co_return;
	}, asio::detached);
    }

    void RFB::X11Server::asioStop(void) {
        resetFlag(ServerFlags::XcbAllowMessages);

        asio::post(rfb_strand(), [this]() {
            ServerEncoder::asioStop();
            rfb_cancel_.emit(asio::cancellation_type::terminal);
            send_cancel_.emit(asio::cancellation_type::terminal);
        });

        asio::post(xcb_strand(), [this]() {
            clipboard_ready_.cancel();
            xcb_cancel_.emit(asio::cancellation_type::terminal);
            srv_cancel_.emit(asio::cancellation_type::terminal);
        });

        signals_.cancel();
    }

    asio::awaitable<void> RFB::X11Server::signalsHandler(void) {
        signals_.add(SIGTERM);
        signals_.add(SIGINT);
        signals_.add(SIGPIPE);

        try {
            for(;;) {
                int signal = co_await signals_.async_wait(asio::use_awaitable);
                if(signal == SIGPIPE) {
                    // ignore
                    continue;
                }
                if(signal == SIGTERM || signal == SIGINT) {
                    stop();
                    co_return;
                }
            }
        } catch(const system::system_error& err) {
            if(auto ec = err.code(); ec != asio::error::operation_aborted) {
                Application::error("{}: system error: {}, code: {}", NS_FuncNameV, ec.message(), ec.value());
            }
        }
    }

    asio::awaitable<void> RFB::X11Server::xcbEventsLoop(void) {
        co_await asio::post(xcb_strand(), asio::use_awaitable);
        try {
            auto ex = co_await asio::this_coro::executor;
            asio::posix::stream_descriptor sd{ex};

            for(;;) {
                if(! serverXcbAllowMessages()) {
                    asio::steady_timer xcb_check{ex, 50ms};
                    co_await xcb_check.async_wait(asio::use_awaitable);
                    continue;
                }

                if(auto err = XCB::RootDisplay::hasError()) {
                    Application::error("{}: xcb error, code: {}", NS_FuncNameV, err);
                    stop();
                    co_return;
                }

                sd.assign(XCB::RootDisplay::getFd());
                co_await sd.async_wait(asio::posix::stream_descriptor::wait_read, asio::use_awaitable);

                while(auto ev = XCB::RootDisplay::pollEvent()) {
                    if(auto extShm = XCB::RootDisplay::getExtension(XCB::Module::SHM)) {
                        uint16_t opcode = 0;

                        if(shm && extShm->isEventError(ev, & opcode)) {
                            Application::warning("{}: {} error: {:#06x}", NS_FuncNameV, "shm", opcode);
                            shm.reset();
                        }
                    } else if(auto extFixes = XCB::RootDisplay::getExtensionConst(XCB::Module::XFIXES)) {
                        uint16_t opcode = 0;

                        if(extFixes->isEventError(ev, & opcode)) {
                            Application::warning("{}: {} error: {:#06x}", NS_FuncNameV, "xfixes", opcode);
                        }
                    }

                }

                if(serverDesktopScreenDamaged()) {
                    const bool skip_fast = (damage_tp_ &&
                        (std::chrono::steady_clock::now() - *damage_tp_) < 40ms);

                    if(! skip_fast) {
                        sendDamageFb();
                        damage_tp_.emplace(std::chrono::steady_clock::now());
                    }
                }

                sd.release();
            }
        } catch(const system::system_error& err) {
            if(auto ec = err.code(); ec != asio::error::operation_aborted) {
                Application::error("{}: system error: {}, code: {}", NS_FuncNameV, ec.message(), ec.value());
                stop();
            }
        } catch(const std::exception& err) {
            Application::error("{}: exception: {}", NS_FuncNameV, err.what());
            stop();
        }

        co_return;
    }

    asio::awaitable<void> RFB::X11Server::rfbSendMessagesAwait(void) {
        co_await asio::post(rfb_strand(), asio::use_awaitable);
        try {
            for(;;) {
                co_await sendQueueAwait();
            }
        } catch(const system::system_error& err) {
            if(auto ec = err.code(); ec != asio::error::operation_aborted) {
                Application::error("{}: system error: {}, code: {}", NS_FuncNameV, ec.message(), ec.value());
                stop();
            }
        } catch(const std::exception& err) {
            Application::error("{}: exception: {}", NS_FuncNameV, err.what());
            stop();
        }
        co_return;
    }

    asio::awaitable<void> RFB::X11Server::rfbRecvMessagesAwait(void) {
        co_await asio::post(rfb_strand(), asio::use_awaitable);
        try {
            Application::debug(DebugType::Rfb, "{}: wait remote messages...", NS_FuncNameV);
            for(;;) {
                co_await recvRfbMessageAwait();
            }
        } catch(const system::system_error& err) {
            if(auto ec = err.code(); ec != asio::error::operation_aborted) {
                Application::error("{}: system error: {}, code: {}", NS_FuncNameV, ec.message(), ec.value());
                stop();
            }
        } catch(const std::exception& err) {
            Application::error("{}: exception: {}", NS_FuncNameV, err.what());
            stop();
        }

        co_return;
    }

    asio::awaitable<void> RFB::X11Server::minFpsHandler(void) {
        co_await asio::post(xcb_strand(), asio::use_awaitable);

        auto minFpsDelay = [this]() {
            const auto fpsMin = frameRateOption();
            return std::chrono::microseconds(1000000 / (fpsMin ? fpsMin : 10));
        };

        auto ex = co_await asio::this_coro::executor;
        boost::asio::steady_timer timer_delay{ex};

        try {
            for(;;) {
                timer_delay.expires_after(minFpsDelay());
                co_await timer_delay.async_wait(asio::use_awaitable);

                if(serverXcbAllowMessages()) {
                    sendUpdateFb();
                } else {
                    timer_delay.expires_after(minFpsDelay());
                    co_await timer_delay.async_wait(asio::use_awaitable);
                }
            }
        } catch(const system::system_error& err) {
            if(auto ec = err.code(); ec != asio::error::operation_aborted) {
                Application::error("{}: system error: {}, code: {}", NS_FuncNameV, ec.message(), ec.value());
                stop();
            }
        } catch(const std::exception& err) {
            Application::error("{}: exception: {}", NS_FuncNameV, err.what());
            stop();
        }
    }

    void RFB::X11Server::sendDamageFb(void) {
        if(clientDesktopResizeNegotiation() ||
            serverDesktopResizeProcessed() || serverDisplayNoDamage()) {
            return;
        }

        std::optional<xcb_rectangle_t> xcbrt;

        if(clientLtsmSupported()) {
            // DamageUpdate
            xcbrt.emplace(clientRegion_.load());
        } else if(clientContinueUpdateSupported() &&
            // ContinueUpdate
            clientContinueUpdateStarted()) {
            xcbrt.emplace(continueUpdateRegion_.load());
        } else if(clientIncrementalUpdate()) {
            // IncrementalUpdate
            xcbrt.emplace(clientRegion_.exchange(xcb_rectangle_t{}));
        }

        if(xcbrt) {
            const auto serverRect = RootDisplay::region();
            const auto clientRect = serverRect.intersected(XCB::Rectangle(*xcbrt));
            resetFlag(ServerFlags::DesktopScreenDamaged);
            for(const auto& rt: XCB::RootDisplay::fetchDamageRegions()) {
                sendUpdateScreen(clientRect.intersected(XCB::Rectangle(rt)).align(4));
            }
        }
    }

    void RFB::X11Server::sendUpdateFb(void) {
        if(clientDesktopResizeNegotiation() || serverDesktopResizeProcessed()) {
            return;
        }

        if(serverXcbCursorChanged()) {
            resetFlag(ServerFlags::XcbCursorChanged);
            sendUpdateCursor();
        }

        // ContinueUpdate
        if(clientContinueUpdateSupported() &&
            clientContinueUpdateStopping()) {
            sendContinuousUpdatesReply(false);
        }

        std::optional<xcb_rectangle_t> xcbrt;

        if(clientLtsmSupported()) {
            // VideoUpdate
            if(isEncoderFFmpeg() || serverDisplayNoDamage() || clientFullUpdate()) {
                xcbrt.emplace(clientRegion_.load());
            }
        } else if(clientFullUpdate()) {
            // FullUpdate
            xcbrt.emplace(clientRegion_.exchange(xcb_rectangle_t{}));
        }

        if(xcbrt) {
            const auto serverRect = RootDisplay::region();
            const auto clientRect = serverRect.intersected(XCB::Rectangle(*xcbrt));
            resetFlag(ClientFlags::FullUpdate);
            resetFlag(ServerFlags::DesktopScreenDamaged);
            sendUpdateScreen(clientRect);
        } else {
            sendDamageFb();
        }
    }

    uint16_t RFB::X11Server::xcbDisplayDepth(void) const {
        return XCB::RootDisplay::depth();
    }

    XCB::Size RFB::X11Server::xcbDisplaySize(void) const {
        return XCB::RootDisplay::size();
    }

    bool RFB::X11Server::isDisplaySize(const XCB::Size& sz) const {
        return XCB::RootDisplay::size() == sz;
    }

    void RFB::X11Server::serverScreenUpdateRequest(void) {
        setFlag(ClientFlags::FullUpdate);
    }

    void RFB::X11Server::serverScreenUpdateRequest(const XCB::Region & reg) {
        if(serverDisplayNoDamage()) {
            setFlag(ClientFlags::FullUpdate);
        } else if(serverXcbAllowMessages()) {
            RootDisplay::rootDamageAddRegion(reg);
        }
    }

    asio::awaitable<void> RFB::X11Server::rfbStart(void) {
        // vnc session not activated trigger
        asio::steady_timer timerNotActivated(ioc_, 30s);
        timerNotActivated.async_wait([this](const system::error_code & ec) {
            if(!ec) {
                this->stop();
            }
        });

        // RFB 6.1.1 version
        int protover = co_await serverHandshakeVersionAwait();

        if(protover == 0) {
            rfbExitCode_ = EXIT_FAILURE;
            co_return;
        }

        co_await connectorHandshakeVersionAwait();

        // RFB 6.1.2 security
        const auto secInfo = rfbSecurityInfo();
        if(bool valid = co_await serverSecurityInitAwait(protover, secInfo); !valid) {
            rfbExitCode_ = EXIT_FAILURE;
            co_return;
        }

        serverSecurityInitEvent();

        // after serverSecurityInit: start async send queue
        asio::co_spawn(rfb_strand(), rfbSendMessagesAwait(),
            asio::bind_cancellation_slot(send_cancel_.slot(), asio::detached));

        // RFB 6.3.1 client init
        const auto displaySize = xcbDisplaySize();
        const auto displayDepth = xcbDisplayDepth();

        co_await serverClientInitAwait("X11 Remote Desktop", displaySize, displayDepth, serverFormat());
        timerNotActivated.cancel();

        xcbShmInit();

        serverConnectedEvent();
        Application::info("{}: wait RFB messages, fps: {}", NS_FuncNameV, frameRateOption());

        // xcb on
        setFlag(ServerFlags::XcbAllowMessages);

        asio::co_spawn(ioc_, signalsHandler(), asio::detached);

        asio::co_spawn(rfb_strand(), rfbRecvMessagesAwait(),
            asio::bind_cancellation_slot(rfb_cancel_.slot(), asio::detached));

        asio::co_spawn(xcb_strand(), xcbEventsLoop(),
            asio::bind_cancellation_slot(xcb_cancel_.slot(), asio::detached));

        asio::co_spawn(xcb_strand(), minFpsHandler(),
            asio::bind_cancellation_slot(srv_cancel_.slot(), asio::detached));

        co_return;
    }

    /* Connector::X11Server */
    asio::awaitable<int> RFB::X11Server::rfbCommunicationAwait(void) {
        serverSelectEncodings();
        rfbExitCode_ = EXIT_SUCCESS;
        co_await rfbStart();
        co_return rfbExitCode_;
    }

    void RFB::X11Server::serverRecvPixelFormatEvent(const PixelFormat &, bool bigEndian) {
        if(! clientFormat().compare(serverFormat(), true)) {
            Application::warning("{}: client/server format not optimal", NS_FuncNameV);
        }
    }

    void RFB::X11Server::serverRecvSetEncodingsEvent(const std::vector<int> & recvEncodings) {
        serverSelectEncodings();
        serverEncodingsEvent();

        if(clientDesktopResizeSupported() && serverDesktopResizeSupported()) {
            const auto dsz = xcbDisplaySize();
            sendEncodingDesktopResize(RFB::DesktopResizeStatus::ServerRuntime,
							RFB::DesktopResizeError::NoError, dsz);
	    return;
        }
    }

    void RFB::X11Server::serverRecvKeyEvent(bool pressed, uint32_t keysym) {
        if(! serverXcbAllowMessages()) {
            return;
        }

        if(auto test = static_cast<const XCB::ModuleTest*>(XCB::RootDisplay::getExtensionConst(XCB::Module::TEST))) {
            uint32_t keycode = rfbUserKeycode(keysym);

            if(! keycode) {
                keycode = mod_keysyms_->getKeycode(keysym);
            }

            test->screenInputKeycode(keycode, pressed);
        }
    }

    void RFB::X11Server::serverRecvKeyClickEvent(uint32_t keysym, uint16_t packed, uint8_t mod) {
        if(! serverXcbAllowMessages()) {
            return;
        }

        auto test = static_cast<const XCB::ModuleTest*>(XCB::RootDisplay::getExtensionConst(XCB::Module::TEST));
        if(! test) {
            return;
        }

        const bool pressed = (packed & 0x8000);
        const auto scancode = static_cast<SDL_Scancode>(packed & 0x7FFF);

        auto keysymToKeycode = [this](uint32_t keysym, SDL_Scancode scancode) {
            uint32_t keycode = rfbUserKeycode(keysym);
            if(! keycode) {
                if(scancode) {
                    keysym = SDL::scancodeToX11Keysym(scancode);
                }
                keycode = mod_keysyms_->getKeycode(keysym);
            }
            return keycode;
        };

        auto syncModifiers = [this, test](uint8_t mod) {
            for(int it = 0; it < 8; ++it) {
                const uint16_t needModPressed = SDL::unpackMod(mod & it);
                const uint16_t currentModPressed = (pressedModKeys_ & it);
                if(needModPressed && !currentModPressed) {
                    test->screenInputKeycode(SDL::scancodeToX11Keysym(SDL::scancodeMod(needModPressed)), true);
                } else if(!needModPressed && currentModPressed) {
                    test->screenInputKeycode(SDL::scancodeToX11Keysym(SDL::scancodeMod(currentModPressed)), false);
                }
            }
        };

        if(scancode == SDL_SCANCODE_UNKNOWN && mod == 0) {
            // FIXME client lost focus
            syncModifiers(0);
            pressedModKeys_ = 0;
            return;
        }

        if(SDL::isModScancode(scancode)) {
            test->screenInputKeycode(keysymToKeycode(keysym, scancode), pressed);
            pressedModKeys_ = SDL::unpackMod(mod);
            return;
        }

        syncModifiers(mod);

        if(pressed) {
            auto keycode = keysymToKeycode(keysym, scancode);
            Application::debug(DebugType::X11Srv, "{}: keysym: {}, keycode: {}, scancode: {:04x}",
                    NS_FuncNameV, keysym, keycode, static_cast<int>(scancode));

            test->screenInputKeycodeClick(keycode);
        }
    }

    void RFB::X11Server::serverRecvPointerEvent(uint8_t mask, uint16_t posx, uint16_t posy) {
        if(serverXcbAllowMessages()) {
            auto test = static_cast<const XCB::ModuleTest*>(XCB::RootDisplay::getExtensionConst(XCB::Module::TEST));

            if(! test) {
                return;
            }

            // pressed mask:
            //  left 0x01, middle 0x02, right 0x04, scrollUp: 0x08,
            //  scrollDn: 0x10, scrollLf: 0x20, scrollRt: 0x40, back: 0x80
            if(pressedButtons_ ^ mask) {
                for(int num = 0; num < 8; ++num) {
                    const auto bit = static_cast<uint16_t>(1) << num;

                    if(bit & mask) {
                        Application::debug(DebugType::X11Srv, "{}: xfb fake input pressed: {}", NS_FuncNameV, num + 1);

                        test->screenInputButton(num + 1, XCB::Point(posx, posy), true);
                        pressedButtons_ |= bit;
                    } else if(bit & pressedButtons_) {
                        Application::debug(DebugType::X11Srv, "{}: xfb fake input released: {}", NS_FuncNameV, num + 1);

                        test->screenInputButton(num + 1, XCB::Point(posx, posy), false);
                        pressedButtons_ &= ~bit;
                    }
                }
            } else {
                const XCB::Point pos(posx, posy);
                Application::debug(DebugType::X11Srv, "{}: xfb fake input move, pos: {}", NS_FuncNameV, pos);
                test->screenInputMove(pos);
            }
        }
    }

    void RFB::X11Server::extClipboardSendBuf(std::vector<uint8_t>&& buf) {
        sendCutText(std::move(buf), true);
    }

    uint16_t RFB::X11Server::extClipboardLocalTypes(void) const {
        return clipLocalTypes_;
    }

    asio::awaitable<clipboard_buf> RFB::X11Server::extClipboardLocalDataAwait(uint16_t type) {
        co_await asio::dispatch(xcb_strand(), asio::use_awaitable);

        if(0 == extClipboardRemoteCaps()) {
            Application::error("{}: unsupported encoding: {}", NS_FuncNameV, encodingName(ENCODING_EXT_CLIPBOARD));
            throw rfb_error(NS_FuncNameS);
        }

        if(auto copy = static_cast<XCB::ModuleCopySelection*>(getExtension(XCB::Module::SELECTION_COPY))) {
            for(const auto & atom : ExtClip::typesToX11Atoms(type, *this)) {
                clientClipboard_.clear();
                clipboard_ready_.expires_after(3000ms);

                // this is an initiator. we launch from the background.
                asio::post(xcb_strand(), [this,copy,atom]() {
                    copy->convertSelection(atom, *this);
                });

                // wait clipboard
                try {
                    co_await clipboard_ready_.async_wait(asio::use_awaitable);
                } catch(const system::system_error& err) {
                    auto ec = err.code();
                    // clipboard_ready_.cancel() -> data ready
                    if(ec == asio::error::operation_aborted) {
                        co_return clientClipboard_;
                    }
                    Application::error("{}: system error: {}, code: {}", NS_FuncNameV, ec.message(), ec.value());
                }
            }
        }

        co_return clipboard_buf{};
    }

    void RFB::X11Server::extClipboardRemoteTypes(uint16_t types) {
        if(! extClipboardRemoteCaps()) {
            Application::error("{}: unsupported encoding: {}", NS_FuncNameV, encodingName(ENCODING_EXT_CLIPBOARD));
            throw rfb_error(NS_FuncNameS);
        }

        clipRemoteTypes_ = types;

        if(auto paste = static_cast<XCB::ModulePasteSelection*>(XCB::RootDisplay::getExtension(XCB::Module::SELECTION_PASTE))) {
            paste->setSelectionOwner(*this);
        }
    }

    void RFB::X11Server::extClipboardRemoteData(uint16_t type, std::vector<uint8_t>&& buf) {
        if(! extClipboardRemoteCaps()) {
            Application::error("{}: unsupported encoding: {}", NS_FuncNameV, encodingName(ENCODING_EXT_CLIPBOARD));
            throw rfb_error(NS_FuncNameS);
        }

        clientClipboard_.swap(buf);
        clipboard_ready_.cancel();
    }

    void RFB::X11Server::selectionReceiveData(xcb_atom_t atom, std::vector<uint8_t>&& buf) {
        // xcb context
        if(extClipboardRemoteCaps()) {
            clientClipboard_.swap(buf);
            clipboard_ready_.cancel();
        } else {
            sendCutText(std::move(buf), false /* ext mode */);
        }
    }

    void RFB::X11Server::selectionReceiveTargets(const xcb_atom_t* beg, const xcb_atom_t* end) {
        // xcb context
        clipLocalTypes_ = 0;

        if(extClipboardRemoteCaps()) {
            // calc types
            std::for_each(beg, end, [&](auto & atom) {
                clipLocalTypes_ |= ExtClip::x11AtomToType(atom);
            });

            asio::dispatch(xcb_strand(), std::bind(&X11Server::sendExtClipboardNotify, this, clipLocalTypes_));
        } else {
            if(auto copy = static_cast<XCB::ModuleCopySelection*>(getExtension(XCB::Module::SELECTION_COPY))) {
                for(const auto & atom : selectionSourceTargets()) {
                    const bool found = std::ranges::any_of(beg, end, [&](auto & trgt) { return atom == trgt; });
                    if(found) {
                        return copy->convertSelection(atom, *this);
                    }
                }
            }
        }
    }

    void RFB::X11Server::selectionChangedEvent(void) {
        if(auto copy = static_cast<XCB::ModuleCopySelection*>(getExtension(XCB::Module::SELECTION_COPY))) {
            copy->convertSelection(getAtom("TARGETS"), *this);
        }
    }

    std::vector<xcb_atom_t> RFB::X11Server::selectionSourceTargets(void) const {
        return ExtClip::typesToX11Atoms(extClipboardRemoteCaps() ?
                                        clipRemoteTypes_ : ExtClipCaps::TypeText, *this);
    }

    asio::awaitable<bool> RFB::X11Server::extClipboardSourceReadyAwait(xcb_atom_t atom) {
        uint16_t requestType = ExtClip::x11AtomToType(atom);

        clientClipboard_.clear();
        clipboard_ready_.expires_after(3000ms);

        // this is an initiator. we launch from the background.
        asio::post(xcb_strand(), std::bind(&X11Server::sendExtClipboardRequest, this, requestType));

        // wait clipboard
        try {
            co_await clipboard_ready_.async_wait(asio::use_awaitable);
        } catch(const system::system_error& err) {
            auto ec = err.code();
            // clipboard_ready_.cancel() -> data ready
            if(ec == asio::error::operation_aborted) {
                co_return true;
            }
            Application::error("{}: system error: {}, code: {}", NS_FuncNameV, ec.message(), ec.value());
        }

        co_return false;
    }

    bool RFB::X11Server::selectionSourceReady(xcb_atom_t atom) const {
        // xcb context

        auto targets = selectionSourceTargets();
        if(std::ranges::none_of(targets, [&](auto & trgt) { return atom == trgt; })) {
            return false;
        }

        if(extClipboardRemoteCaps()) {
            // co_await extClipboardSourceReadyAwait(atom);
        } else {
            // basic mode
            return clientClipboard_.size();
        }

        return false;
    }

    size_t RFB::X11Server::selectionSourceSize(xcb_atom_t atom) const {
        // xcb context
        auto targets = selectionSourceTargets();

        if(std::ranges::none_of(targets, [&](auto & trgt) { return atom == trgt; })) {
            return 0;
        }

        return clientClipboard_.size();
    }

    std::vector<uint8_t> RFB::X11Server::selectionSourceData(xcb_atom_t atom, size_t offset, uint32_t length) const {
        // xcb context
        auto targets = selectionSourceTargets();

        if(std::ranges::none_of(targets, [&](auto & trgt) { return atom == trgt; })) {
            return {};
        }

        if(offset + length <= clientClipboard_.size()) {
            auto beg = clientClipboard_.begin() + offset;
            return std::vector<uint8_t>(beg, beg + length);
        } else {
            Application::error("{}: invalid length: {}, offset: {}", NS_FuncNameV, length, offset);
        }

        return {};
    }

    void RFB::X11Server::serverRecvCutTextEvent(std::vector<uint8_t> && buf) {
        // xcb context
        if(rfbClipboardEnable()) {
            clientClipboard_.swap(buf);
            clipboard_ready_.cancel();

            if(serverXcbAllowMessages()) {
                if(auto paste = static_cast<XCB::ModulePasteSelection*>(XCB::RootDisplay::getExtension(XCB::Module::SELECTION_PASTE))) {
                    paste->setSelectionOwner(*this);
                }
            }
        }
    }

    void RFB::X11Server::serverRecvFBUpdateEvent(bool incremental, const XCB::Region & reg) {
        setFlag(ClientFlags::FullUpdate, !incremental);
        setFlag(ClientFlags::IncrementalUpdate, incremental);

        clientRegion_.store(xcb_rectangle_t{reg.x, reg.y, reg.width, reg.height});
    }

    void RFB::X11Server::serverRecvDesktopSizeEvent(std::vector<RFB::ScreenInfo>&& screens) {
        XCB::Region desktop(0, 0, 0, 0);

        for(const auto & info : screens) {
            Application::info("{}: screen id: {}, region: {}, flags: {:#010x}",
                              NS_FuncNameV, info.id, info.pos(), info.flags);
            desktop.join(info.pos());
        }

        const auto dsz = XCB::RootDisplay::size();

        if(desktop.x != 0 && desktop.y != 0) {
            Application::error("{}: incorrect desktop size: {}", NS_FuncNameV, desktop);
            sendEncodingDesktopResize(RFB::DesktopResizeStatus::ClientSide, RFB::DesktopResizeError::InvalidScreenLayout, dsz);
        } else if(! serverXcbAllowMessages()) {
            Application::error("{}: xcb disabled", NS_FuncNameV);
            sendEncodingDesktopResize(RFB::DesktopResizeStatus::ClientSide, RFB::DesktopResizeError::OutOfResources, XCB::Size{0, 0});
        } else if(dsz == desktop.toSize()) {
            sendEncodingDesktopResize(RFB::DesktopResizeStatus::ClientSide, RFB::DesktopResizeError::NoError, dsz);
        } else {
            setFlag(ClientFlags::DesktopResizeNegotiation);
            uint16_t sequence = 0;
            if(XCB::RootDisplay::setRandrScreenSize(desktop.toSize(), & sequence)) {
                randrSequence_.store(sequence);
            } else {
                sendEncodingDesktopResize(RFB::DesktopResizeStatus::ClientSide, RFB::DesktopResizeError::OutOfResources, dsz);
                const auto flag = static_cast<uint32_t>(ClientFlags::DesktopResizeNegotiation) |
                    static_cast<uint32_t>(ServerFlags::DesktopResizeProcessed);
                resetFlag(flag);
                randrSequence_.store(0);
            }
        }
    }

    void RFB::X11Server::cursorRequest(uint32_t cursorId) {
        Application::info("{}: cursorId: {:#010x}", NS_FuncNameV, cursorId);
        asio::post(xcb_strand(), [this, cursorId]() {
            cursorsCache_.erase(cursorId);
        });
    }

    void RFB::X11Server::sendUpdateCursor(void) {
        if(auto fixes = static_cast<const XCB::ModuleWindowFixes*>(XCB::RootDisplay::getExtensionConst(XCB::Module::WINFIXES))) {
            XCB::CursorImage replyCursor = fixes->getCursorImage();
            const auto & reply = replyCursor.reply();

            if(auto ptr = reinterpret_cast<uint8_t*>(replyCursor.data())) {
                const size_t argbSize = reply->width * reply->height;
                const size_t dataSize = replyCursor.size();

                Application::debug(DebugType::X11Srv, "{}: data lenth: {}, argb: {}", NS_FuncNameV, dataSize, argbSize);
                assertm(dataSize == argbSize, "cursor size mismatch");

                const auto cursorData = std::span{ptr, dataSize * sizeof(uint32_t)};
                const auto cursorHash = Tools::crc32b(cursorData);

                if(cursorHash == lastCursorId_) {
                    return;
                }

                const auto cursorHot = XCB::Point(reply->xhot, reply->yhot);
                const auto cursorSize = XCB::Size(reply->width, reply->height);

                // priority LTSM cursors
                if(clientLtsmCursor()) {
                    if(auto it = cursorsCache_.find(cursorHash); it != cursorsCache_.end()) {
                        const auto& rt = it->second;
                        sendEncodingLtsmCursor(cursorHash, rt.topLeft(), rt.toSize(), {});
                    } else {
                        sendEncodingLtsmCursor(cursorHash, cursorHot, cursorSize, cursorData);
                        cursorsCache_.emplace(cursorHash, XCB::Region(cursorHot, cursorSize));
                    }
                    lastCursorId_ = cursorHash;
                } else {
#if (__BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__)
                    auto cursorFB = FrameBuffer(ptr, XCB::Region(cursorSize), BGRA32);
#else
                    auto cursorFB = FrameBuffer(ptr, XCB::Region(cursorSize), ARGB32);
#endif
                    sendEncodingRichCursor(cursorFB, cursorHot);
                    lastCursorId_ = cursorHash;
                }
            }
        }
    }

    void RFB::X11Server::xcbShmInit(uid_t uid, const XCB::Size* psz) {
        if(auto ext = static_cast<const XCB::ModuleShm*>(XCB::RootDisplay::getExtension(XCB::Module::SHM))) {
            auto dsz = XCB::RootDisplay::size();

            if(psz && dsz < *psz) {
                Application::warning("{}: display size: {}, select size: {}", NS_FuncNameV, dsz, *psz);
                dsz = *psz;
            }

            auto bpp = static_cast<uint32_t>(XCB::RootDisplay::bitsPerPixel()) >> 3;
            size_t shmsz = dsz.width * dsz.height * bpp;

            if(! shm || shm->owner != uid || shm->size < shmsz) {
                Application::info("{}: size: {}", NS_FuncNameV, shmsz);
                shm = ext->createShm(shmsz, S_IRUSR | S_IWUSR | S_IRGRP | S_IWGRP, false, uid);
            }
        }
    }

    XcbFrameBuffer RFB::X11Server::serverFrameBuffer(const XCB::Region & reg) const {
        Application::debug(DebugType::X11Srv, "{}: region: {}", NS_FuncNameV, reg);
        auto pixmapReply = XCB::RootDisplay::copyRootImageRegion(reg, shm);

        if(! pixmapReply) {
            Application::error("{}: {}", NS_FuncNameV, "xcb copy region empty");
            throw rfb_error(NS_FuncNameS);
        }

        Application::trace(DebugType::X11Srv, "{}: request size: {}, reply: length: {}, bits per pixel: {}, red: {:#010x}, green: {:#010x}, blue: {:#010x}",
                           NS_FuncNameV, reg.toSize(), pixmapReply->size(), pixmapReply->bitsPerPixel(), pixmapReply->rmask,
                           pixmapReply->gmask, pixmapReply->bmask);

        // fix align
        if(pixmapReply->size() != reg.width * reg.height * pixmapReply->bytePerPixel()) {
            Application::error("{}: region not aligned, reply size: {}, reg size: {}, byte per pixel: {}",
                               NS_FuncNameV, pixmapReply->size(), reg.toSize(), pixmapReply->bytePerPixel());
            throw rfb_error(NS_FuncNameS);
        }

        FrameBuffer fb(pixmapReply->data(), reg, serverFormat());
        serverFrameBufferModifyEvent(fb);

        return XcbFrameBuffer{std::move(pixmapReply), std::move(fb)};
    }

    void RFB::X11Server::serverRecvSetContinuousUpdatesEvent(bool enable, const XCB::Region & reg) {
        continueUpdateRegion_.store(xcb_rectangle_t{reg.x, reg.y, reg.width, reg.height});
    }

    void RFB::X11Server::serverEncoderInitEvent(int enc) {
        switch(enc) {
            case RFB::ENCODING_LTSM_H264:
            case RFB::ENCODING_LTSM_MPEG4:
                setFlag(RFB::ServerFlags::DisplayNoDamage);
                XCB::RootDisplay::extensionDisable(XCB::Module::DAMAGE);
            break;
            default: break;
        }
    }
}
