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

#ifndef _LIBRFB_SERVER_
#define _LIBRFB_SERVER_

#include <list>
#include <mutex>
#include <forward_list>

#include "ltsm_channels.h"
#include "librfb_extclip.h"
#include "librfb_encodings.h"
#include "ltsm_xcb_wrapper.h"
#include "ltsm_async_stream.h"
#include "ltsm_async_wait.h"

#include <boost/asio/experimental/concurrent_channel.hpp>

namespace LTSM {
    struct XcbFrameBuffer {
        XCB::PixmapInfoReply reply;
        FrameBuffer fb;
    };

    class ClientEncodings {
        std::list<int> encs = { RFB::ENCODING_RAW };

      public:
        ClientEncodings() = default;
        ~ClientEncodings() = default;

        void setPriority(const std::vector<int> &);
        bool isPresent(int) const;
        int findPriorityFrom(std::initializer_list<int>) const;
        std::vector<int> toVector(void) const;
    };

    namespace RFB {
        int serverSelectCompatibleEncoding(const ClientEncodings & clientEncodings);
        using TransferChannel = boost::asio::experimental::concurrent_channel<void(boost::system::error_code, BinaryBuf)>;
        constexpr int TransferChannelSize = 256;

        namespace ServerFlags {
            enum : uint32_t {
                DesktopResizeSupported = 1 << 20,
                DesktopResizeProcessed = 1 << 21,
                DesktopScreenDamaged = 1 << 22,
                SessionAuthenticated = 1 << 23,
                DisplaySwitchProcessed = 1 << 24,
                DisplayNoDamage = 1 << 25,
                XcbAllowMessages = 1 << 26,
                XcbCursorChanged = 1 << 27
            };
        }

        class ClientFlags {
            std::atomic<uint32_t> flags_ = 0;

          protected:
            void resetFlag(uint32_t val) {
                flags_ &= ~val;
            }

            void setFlag(uint32_t val) {
                flags_ |= val;
            }

            void setFlag(uint32_t val, bool st) {
                if(st) {
                    setFlag(val);
                } else {
                    resetFlag(val);
                }
            }

            bool isFlag(uint32_t val) const {
                return (flags_ & val) == val;
            }

          public:
            ClientFlags(uint32_t val) : flags_(val) {}
            ~ClientFlags() = default;

            enum : uint32_t {
                TrueColor = 1 << 0,
                BigEndian = 1 << 1,
                FullUpdate = 1 << 2,
                IncrementalUpdate = 1 << 3,
                ContinueUpdateSupported = 1 << 4,
                ContinueUpdateStarted = 1 << 5,
                ContinueUpdateStopping = 1 << 6,
                UpdateCursorSupported = 1 << 7,
                PixelFormatReceived = 1 << 8,
                DesktopResizeSupported = 1 << 9,
                DesktopResizeNegotiation = 1 << 10,
                LtsmSupported = 1 << 11,
                LtsmKeyboard = 1 << 12
            };

            bool clientLtsmSupported(void) const {
                return isFlag(LtsmSupported);
            }

            bool clientLtsmKeyboard(void) const {
                return isFlag(LtsmKeyboard);
            }

            bool clientLtsmCursor(void) const {
                return isFlag(LtsmSupported|UpdateCursorSupported);
            }

            bool clientTrueColor(void) const {
                return isFlag(TrueColor);
            }

            bool clientBigEndian(void) const {
                return isFlag(BigEndian);
            }

            bool clientIncrementalUpdate(void) const {
                return isFlag(IncrementalUpdate);
            }

            bool clientFullUpdate(void) const {
                return isFlag(FullUpdate);
            }

            bool clientContinueUpdateSupported(void) const {
                return isFlag(ContinueUpdateSupported);
            }

            bool clientContinueUpdateStarted(void) const {
                return isFlag(ContinueUpdateStarted);
            }

            bool clientContinueUpdateStopping(void) const {
                return isFlag(ContinueUpdateStopping);
            }

            bool clientUpdateCursorSupported(void) const {
                return isFlag(UpdateCursorSupported);
            }

            bool clientPixelFormatReceived(void) const {
                return isFlag(PixelFormatReceived);
            }

            bool clientDesktopResizeSupported(void) const {
                return isFlag(DesktopResizeSupported);
            }

            bool clientDesktopResizeNegotiation(void) const {
                return isFlag(DesktopResizeNegotiation);
            }

            bool serverDesktopResizeSupported(void) const {
                return isFlag(ServerFlags::DesktopResizeSupported);
            }

            bool serverDesktopResizeProcessed(void) const {
                return isFlag(ServerFlags::DesktopResizeProcessed);
            }

            bool serverDesktopScreenDamaged(void) const {
                return isFlag(ServerFlags::DesktopScreenDamaged);
            }

            bool serverSessionAuthenticated(void) const {
                return isFlag(ServerFlags::SessionAuthenticated);
            }

            bool serverDisplaySwitchProcessed(void) const {
                return isFlag(ServerFlags::DisplaySwitchProcessed);
            }

            bool serverDisplayNoDamage(void) const {
                return isFlag(ServerFlags::DisplayNoDamage);
            }

            bool serverXcbAllowMessages(void) const {
                return isFlag(ServerFlags::XcbAllowMessages);
            }

            bool serverXcbCursorChanged(void) const {
                return isFlag(ServerFlags::XcbCursorChanged);
            }
        };

        /// ServerEncoder
        class ServerEncoder : public ChannelListener, public EncoderStream, public ClientFlags, public ExtClip {

            boost::asio::strand<boost::asio::any_io_executor> rfb_strand_;
            boost::asio::strand<boost::asio::any_io_executor> xcb_strand_;
            AsyncWait wait_fbupdate_;

            TransferChannel packets_channel_;
            std::atomic<int> packets_channel_jobs_{0};

            ClientEncodings clientEncodings_;
            std::string clientAuthName_;
            std::string clientAuthDomain_;

            std::unique_ptr<AsyncStreamBase> stream_; /// socket layer
            std::unique_ptr<EncodingBase> encoder_;

            PixelFormat client_pf_;
            ColorMap colour_map_;

            uint32_t fb_packet_size_ = 256 * 1024;

          protected:
            friend class EncodingBase;
            friend class EncodingRaw;
            friend class EncodingRRE;
            friend class EncodingHexTile;
            friend class EncodingTRLE;
            friend class EncodingZlib;
            friend class EncodingFFmpeg;

            const EncodingBase* getEncoder(void) const {
                return encoder_.get();
            }

            const ClientEncodings & getClientEncodings(void) const {
                return clientEncodings_;
            }

            // ServerEncoder
            virtual XcbFrameBuffer serverFrameBuffer(const XCB::Region &) const = 0;
            virtual std::forward_list<std::string> serverDisabledEncodings(void) const = 0;

            virtual void serverScreenUpdateRequest(void /* full update */) = 0;
            virtual void serverScreenUpdateRequest(const XCB::Region &) = 0;
            virtual void serverEncoderInitEvent(int enc) = 0;

            //
            std::string serverEncryptionInfo(void) const;

            void setEncodingOptions(std::forward_list<std::string> &&, uint32_t frameRate);

            bool isClientSupportedEncoding(int) const;
            bool isEncoderFFmpeg(void) const;

            boost::asio::awaitable<bool> authVncInitAwait(const std::string &);
            boost::asio::awaitable<bool> authVenCryptInitAwait(const SecurityInfo &);
            boost::asio::awaitable<void> waitUpdateProcessAwait(void);

            void sendColourMap(int first);
            void sendBellEvent(void);
            void sendCutText(std::span<const uint8_t>, bool ext);
            void sendContinuousUpdatesReply(bool enable);
            void sendFrameBufferUpdate(const FrameBuffer &);
            void sendEncodingDesktopResize(const DesktopResizeStatus&, const DesktopResizeError&, const XCB::Size&);
            void sendEncodingRichCursor(const FrameBuffer & fb, const XCB::Point &);
            void sendEncodingLtsmCursor(uint32_t, const XCB::Point &, const XCB::Size &, std::span<const uint8_t> pixels);
            void sendEncodingLtsmSupported(void);
            void sendEncodingLtsmData(std::span<const uint8_t>);

            void sendUpdateScreen(const XCB::Region &);
            boost::asio::awaitable<void> sendQueueAwait(void);

            boost::asio::awaitable<void> recvLtsmProtoAwait(void);
            boost::asio::awaitable<void> recvPixelFormatAwait(void);
            boost::asio::awaitable<void> recvSetEncodingsAwait(void);
            boost::asio::awaitable<void> recvFramebufferUpdateAwait(void);
            boost::asio::awaitable<void> recvKeyCodeAwait(void);
            boost::asio::awaitable<void> recvPointerAwait(void);
            boost::asio::awaitable<void> recvCutTextAwait(void);
            boost::asio::awaitable<void> recvSetContinuousUpdatesAwait(void);
            boost::asio::awaitable<void> recvSetDesktopSizeAwait(void);
            boost::asio::awaitable<void> recvRfbMessageAwait(void);

            boost::asio::awaitable<int> serverHandshakeVersionAwait(void);
            boost::asio::awaitable<bool> serverSecurityInitAwait(int protover, const SecurityInfo &);
            boost::asio::awaitable<void> serverClientInitAwait(std::string_view, const XCB::Size & size, int depth, const PixelFormat &);

            void asyncSendBuf(BinaryBuf&&);

            void asyncSendBuf(std::span<const uint8_t> span) {
                asyncSendBuf(BinaryBuf(span));
            }

            void asyncSendBuf(std::span<const char> span) {
                asyncSendBuf(BinaryBuf(span));
            }

          public:
            ServerEncoder(const boost::asio::any_io_executor&);
            ~ServerEncoder() = default;

            inline boost::asio::strand<boost::asio::any_io_executor> rfb_strand(void) const { return rfb_strand_; }
            inline boost::asio::strand<boost::asio::any_io_executor> xcb_strand(void) const { return xcb_strand_; }

            void assignSocketFd(int);
            void assignSocket(boost::asio::ip::tcp::socket&&);

            // EncoderStream interface
            const PixelFormat & clientFormat(void) const override;
            bool clientIsBigEndian(void) const override;

            void asioStop(void);
            void serverSelectEncodings(void);

            void sendLtsmChannelDataPriv(CID, std::vector<uint8_t>&&) final;

            void clientDisconnectedEvent(int display);
            void displayResizeEvent(const XCB::Size &);

            std::pair<std::string, std::string> authInfo(void) const;

            virtual bool noVncMode(void) const {
                return false;
            }

            virtual uint16_t frameRateOption(void) const {
                return 16;
            }

            // server encoder events
            virtual void serverRecvPixelFormatEvent(const PixelFormat &, bool bigEndian) { /* empty */ }
            virtual void serverRecvSetEncodingsEvent(const std::vector<int> &) { /* empty */ }
            virtual void serverRecvKeyEvent(bool pressed, uint32_t keysym) { /* empty */ }
            virtual void serverRecvKeyClickEvent(uint32_t keysym, uint16_t packed, uint8_t mod) { /* empty */ }
            virtual void serverRecvPointerEvent(uint8_t buttons, uint16_t posx, uint16_t posy) { /* empty */ }
            virtual void serverRecvCutTextEvent(std::vector<uint8_t> &&) { /* empty */ }
            virtual void serverRecvFBUpdateEvent(bool incremental, const XCB::Region &) { /* empty */ }
            virtual void serverRecvSetContinuousUpdatesEvent(bool enable, const XCB::Region &) { /* empty */ }
            virtual void serverRecvDesktopSizeEvent(std::vector<ScreenInfo>&&) { /* empty */ }
        };
    }
}

#endif // _LTSM_LIBRFB_
