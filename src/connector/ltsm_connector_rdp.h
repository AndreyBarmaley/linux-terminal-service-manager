/***********************************************************************
 *   Copyright © 2021 by Andrey Afletdinov <public.irkutsk@gmail.com>  *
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

#ifndef _LTSM_CONNECTOR_RDP_
#define _LTSM_CONNECTOR_RDP_

#include <atomic>
#include <exception>

#include "ltsm_connector.h"

#include "freerdp/freerdp.h"
#include "freerdp/listener.h"

namespace LTSM::Connector {
    class ConnectorRdp;
    struct ServerContext;

    struct rdp_error : public std::runtime_error {
        explicit rdp_error(std::string_view what) : std::runtime_error(view2string(what)) {}
    };

    struct FreeRdpEvents {
        freerdp_peer* peer = nullptr;
        ServerContext* context = nullptr;

        FreeRdpEvents(int clientFd, const std::string & remoteaddr, const JsonObject & config, ConnectorRdp* connector);
        ~FreeRdpEvents();

        bool isActivated(void) const;
        void peerDisconnect(void);
        bool poolEvents(void);
    };

    struct FreeDeleter {
        void operator()(void* ptr) const noexcept {
            std::free(ptr);
        }
    };

    using FreeRdpBufferPtr = std::unique_ptr<BYTE[], FreeDeleter>;

    struct BitmapsData {
        std::vector<BITMAP_DATA> maps;
        std::vector<FreeRdpBufferPtr> ptrs;

        BitmapsData(size_t rez) {
            maps.reserve(rez);
            ptrs.reserve(rez);
        }
    };

    class ConnectorRdp : public DBusProxy, public XCB::RootDisplay, protected KeyMap {
        std::unique_ptr<FreeRdpEvents> rdpEvents_;
        PixelFormat serverPf_;
        std::atomic_flag stop_flag_{false};

        int socket_fd_{-1};
        uint16_t frameRate_{16};

        bool xcbAllow_{false};
        bool x11NoDamage_{false};

        boost::asio::cancellation_signal rdp_events_cancel_;
        boost::asio::cancellation_signal xcb_events_cancel_;
        boost::asio::cancellation_signal enc_events_cancel_;
        boost::asio::strand<boost::asio::any_io_executor> xcb_strand_;
        boost::asio::strand<boost::asio::any_io_executor> rdp_strand_;
        boost::asio::steady_timer tm_not_activated_;

      protected:
        void notActivatedCb(const boost::system::error_code &);

        // dbus virtual signals
        void onLoginSuccess(const int32_t & display, const std::string & userName,
                            const uint32_t & userUid) override;
        void onSendBellSignal(const int32_t & display) override;
        void onShutdownConnector(const int32_t & display) override;

        // connector
        void serverScreenUpdateRequest(const XCB::Region &) override;

        // root display
        void xcbRandrScreenChangedEvent(const XCB::Size &, const xcb_randr_notify_event_t &) override;
        void xcbXkbGroupChangedEvent(int) override;

        //void xcbUpdateDisplay(void);
        //void xcbUpdateRegion(const XCB::Region&);
        void xcbKeyboardEvent(uint16_t flags, uint16_t code);
        void xcbMouseEvent(uint16_t flags, uint16_t posx, uint16_t posy);

        BitmapsData rdpEncodePlanar(const XCB::Region &, const XCB::PixmapInfoReply &);
        BitmapsData rdpEncodeInterleaved(const XCB::Region &, const XCB::PixmapInfoReply &);
        void rdpDesktopResizeEvent(const XCB::Size &);
        void rdpSendUpdateRegion(const XCB::Region &);
        void rdpUpdateBitmaps(const BitmapsData&);

        bool rdpChannelsInit(void);
        void rdpChannelsFree(void);
        void setAutoLogin(const std::string &, const std::string &);
        void stopContext(void);
        void stop(void) noexcept;

        boost::asio::awaitable<void> createX11SessionAwait(const XCB::Size&, uint8_t depth);
        boost::asio::awaitable<void> onLoginSuccessAwait(std::string userName, uint32_t userUid, XCB::Size);
        boost::asio::awaitable<void> xcbEventsLoopAwait(void);
        boost::asio::awaitable<void> rdpEventsLoopAwait(void);
        boost::asio::awaitable<void> encEventsLoopAwait(void);

      public:
        ConnectorRdp(const std::filesystem::path & confile, int fd, bool debug);
        ~ConnectorRdp() = default;

        int start(void) final;

        uint16_t frameRateOption(void) const;

        bool serverCapabilitiesEvent(rdpSettings*);
        bool clientCapabilitiesEvent(const rdpSettings*);
        bool serverActivateEvent(const rdpSettings*);
        bool serverAdjustMonitorsEvent(const rdpSettings*) const;
        bool serverPostConnectEvent(const rdpSettings*);
        bool serverKeyboardEvent(uint16_t flags, uint16_t code);
        bool serverMouseEvent(uint16_t flags, uint16_t posx, uint16_t posy);
        bool serverRefreshEvent(uint8_t counts, const RECTANGLE_16*);
        bool serverSuppressEvent(bool allow);
        void serverDisconnectEvent(void);
        bool serverCloseEvent(void) const;
    };
}

#endif // _LTSM_CONNECTOR_RDP_
