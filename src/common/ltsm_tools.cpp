/***************************************************************************
 *   Copyright © 2021 by Andrey Afletdinov <public.irkutsk@gmail.com>      *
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

#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <bit>
#include <ctime>
#include <cstdio>
#include <memory>
#include <random>
#include <ranges>
#include <codecvt>
#include <cstring>
#include <clocale>
#include <cstdlib>
#include <sstream>
#include <iomanip>
#include <fstream>
#include <iterator>
#include <algorithm>
#include <stdexcept>
#include <filesystem>

#ifdef LTSM_WITH_OPENSSL
#include <openssl/ssl.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/bio.h>
#include <openssl/rand.h>
#endif

#include <boost/asio.hpp>

#include "ltsm_tools.h"
#include "ltsm_streambuf.h"
#include "ltsm_application.h"

#ifdef __WIN32__
int getuid(void) {
    return 0;
}

int getgid(void) {
    return 0;
}
#endif

using namespace std::chrono_literals;
using namespace boost;

namespace LTSM {
#ifdef __UNIX__
    //// UserInfo
    UserInfo::UserInfo(const std::string & name) {
        auto buflen = sysconf(_SC_GETPW_R_SIZE_MAX);
        buf = std::make_unique<char[]>(buflen);
        struct passwd* res = nullptr;

        if(int ret = getpwnam_r(name.c_str(), & st, buf.get(), buflen, & res); ret != 0) {
            Application::warning("{}: {} failed, error: {}, code: {}", NS_FuncNameV, "getpwnam_r", strerror(errno), errno);
            throw std::runtime_error(NS_FuncNameS);
        }

        if(! res) {
            Application::warning("{}: user not found: `{}'", NS_FuncNameV, name);
            throw std::runtime_error(NS_FuncNameS);
        }
    }

    UserInfo::UserInfo(uid_t uid) {
        auto buflen = sysconf(_SC_GETPW_R_SIZE_MAX);
        buf = std::make_unique<char[]>(buflen);
        struct passwd* res = nullptr;

        if(int ret = getpwuid_r(uid, & st, buf.get(), buflen, & res); ret != 0) {
            Application::warning("{}: {} failed, error: {}, code: {}", NS_FuncNameV, "getpwuid_r", strerror(errno), errno);
            throw std::runtime_error(NS_FuncNameS);
        }

        if(! res) {
            Application::warning("{}: uid not found: {}", NS_FuncNameV, uid);
            throw std::runtime_error(NS_FuncNameS);
        }
    }

    std::vector<gid_t> UserInfo::groups(void) const {
        int ngroups = 0;
        getgrouplist(st.pw_name, st.pw_gid, nullptr, & ngroups);

        if(0 < ngroups) {
            std::vector<gid_t> res(ngroups, st.pw_gid);
            getgrouplist(st.pw_name, st.pw_gid, res.data(), & ngroups);
            res.resize(ngroups);
            return res;
        }

        return {};
    }

    /// GroupInfo
    GroupInfo::GroupInfo(gid_t gid) {
        auto buflen = sysconf(_SC_GETGR_R_SIZE_MAX);

        if(buflen < 4096) {
            buflen = 4096;
        }

        buf = std::make_unique<char[]>(buflen);
        struct group* res = nullptr;

        if(int ret = getgrgid_r(gid, & st, buf.get(), buflen, & res); ret != 0) {
            Application::warning("{}: {} failed, error: {}, code: {}", NS_FuncNameV, "getgrgid_r", strerror(errno), errno);
            throw std::runtime_error(NS_FuncNameS);
        }

        if(! res) {
            Application::warning("{}: gid not found: {}", NS_FuncNameV, gid);
            throw std::runtime_error(NS_FuncNameS);
        }
    }

    GroupInfo::GroupInfo(const std::string & name) {
        auto buflen = sysconf(_SC_GETGR_R_SIZE_MAX);

        if(buflen < 4096) {
            buflen = 4096;
        }

        buf = std::make_unique<char[]>(buflen);
        struct group* res = nullptr;

        if(int ret = getgrnam_r(name.c_str(), & st, buf.get(), buflen, & res); ret != 0) {
            Application::warning("{}: {} failed, error: {}, code: {}", NS_FuncNameV, "getgrnam_r", strerror(errno), errno);
            throw std::runtime_error(NS_FuncNameS);
        }

        if(! res) {
            Application::warning("{}: group not found: `{}'", NS_FuncNameV, name);
            throw std::runtime_error(NS_FuncNameS);
        }
    }

    std::forward_list<std::string> GroupInfo::members(void) const {
        if(auto ptr = st.gr_mem) {
            std::forward_list<std::string> res;

            while(const char* memb = *ptr) {
                res.emplace_front(memb);
                ptr++;
            }

            return res;
        }

        return {};
    }

    UserInfoPtr Tools::getUidInfo(uid_t uid) {
        try {
            return std::make_unique<UserInfo>(uid);
        } catch(const std::exception &) {
        }

        Application::warning("{}: uid not found: {}", NS_FuncNameV, (int) uid);
        return nullptr;
    }

    UserInfoPtr Tools::getUserInfo(const std::string & user) {
        try {
            return std::make_unique<UserInfo>(user);
        } catch(const std::exception &) {
        }

        Application::warning("{}: user not found: `{}'", NS_FuncNameV, user);
        return nullptr;
    }

    uid_t Tools::getUserUid(const std::string & user) {
        try {
            return UserInfo(user).uid();
        } catch(const std::exception &) {
        }

        Application::warning("{}: user not found: `{}'", NS_FuncNameV, user);
        return 0;
    }

    std::string Tools::getUserLogin(uid_t uid) {
        try {
            return UserInfo(uid).user();
        } catch(const std::exception &) {
        }

        Application::warning("{}: uid not found: {}", NS_FuncNameV, (int) uid);
        return "";
    }

    std::string Tools::getUserHome(const std::string & user) {
        try {
            return UserInfo(user).home();
        } catch(const std::exception &) {
        }

        Application::warning("{}: user not found: `{}'", NS_FuncNameV, user);
        return "";
    }

    GroupInfoPtr Tools::getGidInfo(gid_t gid) {
        try {
            return std::make_unique<GroupInfo>(gid);
        } catch(const std::exception &) {
        }

        Application::warning("{}: gid not found: {}", NS_FuncNameV, (int) gid);
        return nullptr;
    }

    GroupInfoPtr Tools::getGroupInfo(const std::string & group) {
        try {
            return std::make_unique<GroupInfo>(group);
        } catch(const std::exception &) {
        }

        Application::warning("{}: group not found: `{}'", NS_FuncNameV, group);
        return nullptr;
    }

    gid_t Tools::getGroupGid(const std::string & group) {
        try {
            return GroupInfo(group).gid();
        } catch(const std::exception &) {
        }

        Application::warning("{}: group not found: `{}'", NS_FuncNameV, group);
        return 0;
    }

    std::forward_list<std::string> Tools::getSystemUsers(uid_t uidMin, uid_t uidMax) {
        if(uidMin > uidMax) {
            std::swap(uidMin, uidMax);
        }

        struct passwd st = {};

        auto buflen = sysconf(_SC_GETPW_R_SIZE_MAX);

        auto buf = std::make_unique<char[]>(buflen);

        struct passwd* res = nullptr;

        std::forward_list<std::string> logins;

        setpwent();

        while(0 == getpwent_r(& st, buf.get(), buflen, & res)) {
            if(! res) {
                break;
            }

            if(uidMin <= res->pw_uid && res->pw_uid <= uidMax) {
                logins.emplace_front(res->pw_name);
            }
        }

        endpwent();
        return logins;
    }

    std::string Tools::getHostname(void) {
        std::array<char, 256> buf = {};

        if(0 != gethostname(buf.data(), buf.size() - 1)) {
            Application::warning("{}: {} failed, error: {}, code: {}", NS_FuncNameV, "gethostname", strerror(errno), errno);
            return "localhost";
        }

        return buf.data();
    }

    bool Tools::setFileOwner(const std::filesystem::path & path, uid_t uid, gid_t gid, mode_t mode) {
        if(0 != chown(path.c_str(), uid, gid)) {
            Application::error("{}: {} failed, error: {}, code: {}, path: `{}'",
                               NS_FuncNameV, "chown", strerror(errno), errno, path);
            return false;
        }

        if(mode && 0 != chmod(path.c_str(), mode)) {
            Application::error("{}: {} failed, error: {}, code: {}, path: `{}'",
                               NS_FuncNameV, "chmod", strerror(errno), errno, path);
            return false;
        }

        return true;
    }

    bool Tools::fileReadable(const std::filesystem::path & path) {
        return 0 == access(path.c_str(), R_OK);
    }

    asio::awaitable<void> Tools::waitSocketTimeoutAwait(const std::filesystem::path& file, std::chrono::milliseconds deadline_ms) {
        auto ex = co_await asio::this_coro::executor;

        const auto deadline_time = std::chrono::steady_clock::now() + deadline_ms;
        asio::steady_timer tm_pause{ex};

        try {
            std::error_code ec;
            while (! std::filesystem::is_socket(file, ec)) {
                tm_pause.expires_after(100ms);
                co_await tm_pause.async_wait(asio::cancel_at(deadline_time, asio::use_awaitable));
            }
        } catch(const system::system_error& err) {
            if(err.code() == asio::error::operation_aborted) {
                // deadline
                if(deadline_time <= std::chrono::steady_clock::now()) {
                    Application::error("{}: deadline, path: {}", NS_FuncNameV, file.string());
                    throw system::system_error(asio::error::timed_out);
                }
            }
            throw;
        }

        co_return;
    }

#endif // __UNIX__

    std::list<std::string> Tools::readDir(const std::filesystem::path & path, bool recurse) {
        std::list<std::string> res;
        std::error_code err;

        for(auto const & entry : std::filesystem::directory_iterator{path, err}) {
            if(recurse && entry.is_directory()) {
                res.splice(res.end(), readDir(entry.path(), true));
            }

            res.emplace_back(entry.path().string());
        }

        return res;
    }

    std::filesystem::path Tools::resolveSymLink(const std::filesystem::path & path) {
        std::error_code err;
        return std::filesystem::exists(path, err) && std::filesystem::is_symlink(path, err) ?
               resolveSymLink(std::filesystem::read_symlink(path, err)) : path;
    }

    std::wstring Tools::string2wstring(const std::string & str) {
#if __cplusplus >= 202002L
        auto len = std::mbstowcs(nullptr, str.c_str(), 0);

        if(len == static_cast<std::size_t>(-1)) {
            // utf16le or utf16be
            Application::error("{}: {} failed", NS_FuncNameV, "mbstowcs");
            return {};
        }

        std::wstring res(len, L'\0');
        std::mbstowcs(res.data(), str.c_str(), len);
        return res;
#else
        using convert_type = std::codecvt_utf8<wchar_t>;
        std::wstring_convert<convert_type, wchar_t> converter;
        return converter.from_bytes(str);
#endif
    }

    std::string Tools::wstring2string(const std::wstring & wstr) {
#if __cplusplus >= 202002L
        auto len = std::wcstombs(nullptr, wstr.c_str(), 0);

        if(len == static_cast<std::size_t>(-1)) {
            // utf16le or utf16be
            Application::error("{}: {} failed", NS_FuncNameV, "wcstombs");
            return {};
        }

        std::string res(len, '\0');
        std::wcstombs(res.data(), wstr.c_str(), len);
        return res;
#else
        using convert_type = std::codecvt_utf8<wchar_t>;
        std::wstring_convert<convert_type, wchar_t> converter;
        return converter.to_bytes(wstr);
#endif
    }

    char base64EncodeChar(char v) {
        // 0 <=> 25
        if(v <= ('Z' - 'A')) {
            return v + 'A';
        }

        // 26 <=> 51
        if(v <= (26 + ('z' - 'a'))) {
            return v + 'a' - 26;
        }

        // 52 <=> 61
        if(v <= (52 + ('9' - '0'))) {
            return v + '0' - 52;
        }

        if(v == 62) {
            return '+';
        }

        if(v == 63) {
            return '/';
        }

        return 0;
    }

    uint8_t base64DecodeChar(char v) {
        if(v == '+') {
            return 62;
        }

        if(v == '/') {
            return 63;
        }

        if('0' <= v && v <= '9') {
            return v - '0' + 52;
        }

        if('A' <= v && v <= 'Z') {
            return v - 'A';
        }

        if('a' <= v && v <= 'z') {
            return v - 'a' + 26;
        }

        return 0;
    }

    std::string Tools::base64Encode(const std::vector<uint8_t> & arr) {
        size_t len = 4 * arr.size() / 3 + 1;

        std::string res;
        res.reserve(len);

        auto beg = std::cbegin(arr);
        auto end = std::cend(arr);

        while(beg < end) {
            auto next1 = beg + 1;
            auto next2 = beg + 2;

            uint32_t b1 = *beg;
            uint32_t b2 = next1 < end ? *next1 : 0;
            uint32_t b3 = next2 < end ? *next2 : 0;

            uint32_t triple = (b1 << 16) | (b2 << 8) | b3;

            res.push_back(base64EncodeChar(0x3F & (triple >> 18)));
            res.push_back(base64EncodeChar(0x3F & (triple >> 12)));
            res.push_back(next1 < end ? base64EncodeChar(0x3F & (triple >> 6)) : '=');
            res.push_back(next2 < end ? base64EncodeChar(0x3F & triple) : '=');

            beg = next2 + 1;
        }

        return res;
    }

    std::vector<uint8_t> Tools::base64Decode(std::string_view str) {

        if(str.empty() || 0 != (str.length() % 4)) {
            Application::error("{}: {} failed, data length: {}", NS_FuncNameV, "base64", str.length());
            throw std::runtime_error(NS_FuncNameS);
        }

        size_t len = 3 * str.length() / 4;

        if(str[str.length() - 1] == '=') {
            len--;
        }

        if(str[str.length() - 2] == '=') {
            len--;
        }

        std::vector<uint8_t> res;
        res.reserve(len);

        for(size_t ii = 0; ii < str.length(); ii += 4) {
            uint32_t sxtet_a = base64DecodeChar(str[ii]);
            uint32_t sxtet_b = base64DecodeChar(str[ii + 1]);
            uint32_t sxtet_c = base64DecodeChar(str[ii + 2]);
            uint32_t sxtet_d = base64DecodeChar(str[ii + 3]);

            uint32_t triple = (sxtet_a << 18) + (sxtet_b << 12) + (sxtet_c << 6) + sxtet_d;

            if(res.size() < len) {
                res.push_back((triple >> 16) & 0xFF);
            }

            if(res.size() < len) {
                res.push_back((triple >> 8) & 0xFF);
            }

            if(res.size() < len) {
                res.push_back(triple & 0xFF);
            }
        }

        return res;
    }

#ifdef LTSM_WITH_OPENSSL
    std::vector<uint8_t> Tools::randomBytes(size_t bytesCount) {
        std::vector<uint8_t> res;
        res.resize(bytesCount);
        if (bytesCount > 0 && RAND_bytes(res.data(), static_cast<int>(bytesCount)) != 1) {
            Application::error("{}: {} failed", NS_FuncNameV, "RAND_bytes");
            throw std::runtime_error(NS_FuncNameS);
        }
        return res;
    }
#else
    std::mt19937& threadRng() {
        thread_local std::mt19937 rng = [] {
            std::random_device rd;
            std::array<std::random_device::result_type, 8> seedData{};
            std::ranges::generate(seedData, std::ref(rd));
            std::seed_seq seq(seedData.begin(), seedData.end());
            return std::mt19937(seq);
        }();
        return rng;
    }

    std::vector<uint8_t> Tools::randomBytes(size_t bytesCount) {
        std::vector<std::uint8_t> res(bytesCount);
        auto& rng = threadRng();
        std::size_t i = 0;
        while (i < bytesCount) {
            const auto word = rng();
            const auto bytes = std::bit_cast<std::array<std::uint8_t, sizeof(word)>>(word);
            const auto chunk = std::min(bytes.size(), bytesCount - i);
            std::ranges::copy_n(bytes.begin(), chunk, res.begin() + static_cast<std::ptrdiff_t>(i));
            i += chunk;
        }
        return res;
    }
#endif

    std::string Tools::randomHexString(size_t len) {
        return hexString(randomBytes(len), 2, "", false);
    }

    std::string Tools::quotedString(std::string_view str) {
        // quoted input values
        std::ostringstream os;
        os << std::quoted(str);
        return os.str();
    }

    std::string Tools::fileToString(const std::filesystem::path & file) {
        std::error_code err;

        if(! std::filesystem::exists(file, err)) {
            Application::error("{}: {} failed, code: {}, error: {}, path: `{}'",
                    NS_FuncNameV, "exists", err.value(), err.message(), file.string());
            return {};
        }

        if(auto ifs = std::ifstream(file)) {
            std::string content;
            content.reserve(256);

            std::copy(std::istreambuf_iterator<char>(ifs),
                      std::istreambuf_iterator<char>(), std::back_inserter(content));

            // remove endl
            while(content.size() && std::iscntrl(content.back())) {
                content.pop_back();
            }

            return content;
        }

        Application::error("{}: {} failed, path: `{}'", NS_FuncNameV, "read", file);
        return {};
    }

    std::string Tools::getTimeZone(void) {
        const std::filesystem::path localtime{"/etc/localtime"};
        std::string str;
        std::error_code err;

        if(auto env = std::getenv("TZ")) {
            str.assign(env);
        }

#ifdef __UNIX__
        else if(std::filesystem::is_symlink(localtime, err)) {
            auto path = std::filesystem::read_symlink(localtime, err);

            if(! err) {
                auto tz = path.parent_path().filename() / path.filename();
                str.append(tz.string());
            }
        } else {
            time_t ts = 0;
            struct tm tt;

            char buf[16];
            std::fill_n(buf, sizeof(buf), 0);

            ::localtime_r(&ts, &tt);
            ::strftime(buf, sizeof(buf) -1, "%Z", &tt);
            str.assign(buf);
        }

#endif

        return str;
    }

    std::string Tools::lower(std::string_view val) {
        if(! val.empty()) {
            std::string str;
            std::transform(val.begin(), val.end(), std::back_inserter(str), ::tolower);
            return str;
        }

        return "";
    }

    std::string Tools::replace(std::string_view src, std::string_view pred, std::string_view val) {
        std::string res{src.begin(), src.end()};
        size_t pos = std::string::npos;

        while(std::string::npos != (pos = res.find(pred))) {
            res.replace(pos, pred.size(), val);
        }

        return res;
    }

    std::filesystem::path Tools::x11UnixPath(int display) {
        return std::filesystem::path{"/tmp"} / ".X11-unix" / std::string("X").append(std::to_string(display));
    }

    std::string Tools::replace(std::string_view src, std::string_view pred, int val) {
        return replace(src, pred, std::to_string(val));
    }

/*
    template<typename StringList>
    StringList split_T_old(std::string_view str, std::string_view sep) {
        StringList res;
        auto itbeg = str.begin();

        for(;;) {
            auto itend = std::search(itbeg, str.end(), sep.begin(), sep.end());
            res.emplace_back(itbeg, itend);

            if(itend >= str.end()) {
                break;
            }

            itbeg = itend;
            std::advance(itbeg, sep.size());
        }

        return res;
    }
*/
    template<typename StringList>
    StringList split_T(std::string_view str, std::string_view sep) {
        std::list<std::string> list;

        for(const auto & sr: str | std::views::split(sep)) {
            if(const auto size = std::ranges::distance(sr)) {
                const auto data = std::addressof(*sr.begin());
                list.emplace_back(data, size);
            }
        }

        return list;
    }

    std::list<std::string> Tools::split(std::string_view str, char sep) {
        using StringList = std::list<std::string>;
        return split_T<StringList>(str, std::string_view{&sep, 1});
    }

    std::list<std::string> Tools::split(std::string_view str, std::string_view sep) {
        using StringList = std::list<std::string>;
        return split_T<StringList>(str, sep);
    }

    std::string Tools::runcmd(const std::string & cmd) {
        std::array<char, 128> buffer;
        std::ranges::fill(buffer, 0);
        std::unique_ptr<FILE, int(*)(FILE*)> pipe{popen(cmd.c_str(), "r"), pclose};
        std::string result;

        if(! pipe) {
            Application::error("{}: popen failed: `{}'", NS_FuncNameV, cmd);
            return result;
        }

        while(! std::feof(pipe.get())) {
            if(std::fgets(buffer.data(), buffer.size(), pipe.get())) {
                result.append(buffer.data());
            }
        }

        // remove endl
        while(result.size() && std::iscntrl(result.back())) {
            result.pop_back();
        }

        return result;
    }

    std::string Tools::hex(int value, int width) {
        std::ostringstream stream;
        stream << "0x" << std::setw(width) << std::setfill('0') << std::nouppercase << std::hex << value;
        return stream.str();
    }

    std::string Tools::escaped(std::string_view str, bool quote) {
        std::ostringstream os;

        // start quote
        if(quote) {
            os << "\"";
        }

        // variants: \\, \", \/, \t, \n, \r, \f, \b
        for(const auto & ch : str) {
            switch(ch) {
                case '\\':
                    os << "\\\\";
                    break;

                case '"':
                    os << "\\\"";
                    break;

                case '/':
                    os << "\\/";
                    break;

                case '\t':
                    os << "\\t";
                    break;

                case '\n':
                    os << "\\n";
                    break;

                case '\r':
                    os << "\\r";
                    break;

                case '\f':
                    os << "\\f";
                    break;

                case '\b':
                    os << "\\b";
                    break;

                default:
                    os << ch;
                    break;
            }
        }

        // end quote
        if(quote) {
            os << "\"";
        }

        return os.str();
    }

    std::string Tools::unescaped(std::string_view val) {
        std::string str(val.begin(), val.end());

        if(str.size() < 2) {
            return str;
        }

        size_t pos = 0;

        while(std::string::npos != (pos = str.find('\\', pos))) {
            if(pos + 1 == str.size()) {
                break;
            }

            auto & ch1 = str[pos];
            auto & ch2 = str[pos + 1];

            switch(ch2) {
                case '\\':
                    ch2 = 0;
                    break;

                case '"':
                    ch2 = 0;
                    ch1 = '"';
                    break;

                case '/':
                    ch2 = 0;
                    ch1 = '/';
                    break;

                case 't':
                    ch2 = 0;
                    ch1 = '\t';
                    break;

                case 'n':
                    ch2 = 0;
                    ch1 = '\n';
                    break;

                case 'r':
                    ch2 = 0;
                    ch1 = '\r';
                    break;

                case 'f':
                    ch2 = 0;
                    ch1 = '\f';
                    break;

                case 'b':
                    ch2 = 0;
                    ch1 = '\b';
                    break;

                default:
                    break;
            }

            pos += ch2 == 0 ? 2 : 1;
        }

        std::erase(str, 0);
        return str;
    }

    bool Tools::binaryToFile(const void* buf, size_t len, const std::filesystem::path & file, bool append) {
        std::ofstream ofs(file, std::ofstream::out | std::ios::binary | (append ? std::ofstream::app : std::ofstream::trunc));

        if(ofs.is_open()) {
            ofs.write((const char*) buf, len);
            ofs.close();
            return true;
        } else {
            Application::error("{}: {} failed, path: `{}'", NS_FuncNameV, "write", file);
        }

        return false;
    }

    BinaryBuf Tools::fileToBinaryBuf(const std::filesystem::path & file) {
        BinaryBuf buf;
        std::error_code err;

        if(std::filesystem::exists(file, err)) {
            std::ifstream ifs(file, std::ios::binary);

            if(ifs.is_open()) {
                auto fsz = std::filesystem::file_size(file);
                buf.resize(fsz);
                ifs.read((char*) buf.data(), buf.size());
                ifs.close();
            } else {
                Application::error("{}: {} failed, path: `{}'", NS_FuncNameV, "read", file);
            }
        } else {
            Application::error("{}: {} failed, code: {}, error: {}, path: `{}'",
                    NS_FuncNameV, "exists", err.value(), err.message(), file.string());
        }

        return buf;
    }

#ifdef LTSM_WITH_OPENSSL
    std::vector<uint8_t> OpenSSL::encryptDES(std::span<const uint8_t> data, std::string_view str) {
        std::array<uint8_t, 8> _key = {0};
        std::array<uint8_t, 8> _iv = {0};
    
        std::copy_n(reinterpret_cast<const uint8_t*>(str.data()), 
                    std::min(str.size(), _key.size()), _key.begin());

        for (auto & val : _key) {
            if (val) {
                val = ((val * 0x0202020202ULL & 0x010884422010ULL) % 1023) & 0xfe;
            }
        }

        std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> ctx{ EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free };
    
        if (!ctx) {
            Application::error("{}: {} failed", NS_FuncNameV, "EVP_CIPHER_CTX");
            throw std::runtime_error(NS_FuncNameS);
        }

        if (1 != EVP_EncryptInit_ex(ctx.get(), EVP_des_cbc(), nullptr, _key.data(), _iv.data())) {
            Application::error("{}: {} failed", NS_FuncNameV, "EVP_EncryptInit");
            throw std::runtime_error(NS_FuncNameS);
        }

        if (1 != EVP_CIPHER_CTX_set_padding(ctx.get(), 0)) {
            Application::error("{}: {} failed", NS_FuncNameV, "EVP_CIPHER_CTX_set_padding");
            throw std::runtime_error(NS_FuncNameS);
        }

        std::vector<uint8_t> res(data.size());
        int out_len = 0;
        int final_len = 0;

        if (!data.empty()) {
            if (1 != EVP_EncryptUpdate(ctx.get(), res.data(), &out_len, data.data(), data.size())) {
                Application::error("{}: {} failed", NS_FuncNameV, "EVP_EncryptUpdate");
                throw std::runtime_error(NS_FuncNameS);
            }
        }

        if (1 != EVP_EncryptFinal_ex(ctx.get(), res.data() + out_len, &final_len)) {
            Application::error("{}: {} failed", NS_FuncNameV, "EVP_EncryptFinal");
            throw std::runtime_error(NS_FuncNameS);
        }

        res.resize(out_len + final_len);
        return res;
    }

    std::span<const char> OpenSSL::BIO_buf::span(void) const {
        char* ptr = nullptr;
        size_t len = BIO_get_mem_data(bio_.get(), &ptr);
        return {ptr, len};
    }

    OpenSSL::BIO_buf OpenSSL::generateDH2048(void) {
        std::unique_ptr<EVP_PKEY_CTX, void(*)(EVP_PKEY_CTX*)> pkey_ctx{
            EVP_PKEY_CTX_new_from_name(nullptr, "DH", nullptr), EVP_PKEY_CTX_free};

        if(! pkey_ctx) {
            Application::error("{}: {} failed", NS_FuncNameV, "EVP_PKEY_CTX_new_from_name");
            throw std::runtime_error(NS_FuncNameS);
        }

        if(1 != EVP_PKEY_paramgen_init(pkey_ctx.get())) {
            Application::error("{}: {} failed", NS_FuncNameV, "EVP_PKEY_paramgen_init");
            throw std::runtime_error(NS_FuncNameS);
        }
    
        if(1 != EVP_PKEY_CTX_set_group_name(pkey_ctx.get(), "ffdhe2048")) {
            Application::error("{}: {} failed", NS_FuncNameV, "EVP_PKEY_CTX_set_group_name");
            throw std::runtime_error(NS_FuncNameS);
        }

        EVP_PKEY* raw_pkey = nullptr;

        if(1 != EVP_PKEY_generate(pkey_ctx.get(), &raw_pkey)) {
            Application::error("{}: {} failed", NS_FuncNameV, "EVP_PKEY_generate");
            throw std::runtime_error(NS_FuncNameS);
        }

        std::unique_ptr<EVP_PKEY, void(*)(EVP_PKEY*)> pkey{
            raw_pkey, EVP_PKEY_free };
        BIO_buf buf;

        if (PEM_write_bio_Parameters(buf.get(), pkey.get()) != 1) {
            Application::error("{}: {} failed", NS_FuncNameV, "PEM_write_bio_Parameters");
            throw std::runtime_error(NS_FuncNameS);
        }

        return buf;
    }

    std::string OpenSSL::streamDescription(SSL* ssl) {
        std::ostringstream desc;
        desc << "(" << SSL_get_version(ssl) << ")";

        if(int group_nid = SSL_get_negotiated_group(ssl); group_nid != NID_undef) {
            if(auto group_name = OBJ_nid2sn(group_nid)) {
                desc << "-(" << group_name << ")";
            }
        }

        const SSL_CIPHER* cipher = SSL_get_current_cipher(ssl);
        if (cipher) {
        // const char* cipher_name = SSL_CIPHER_standard_name(cipher);

            if(auto cipher_name = SSL_get_cipher_name(ssl)) {
                desc << "-(" << cipher_name << ")";
            }
        }

        return desc.str();    
    }
#endif
} // LTSM
