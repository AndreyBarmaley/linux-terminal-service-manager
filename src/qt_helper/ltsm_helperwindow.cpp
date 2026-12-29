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

#include <stdlib.h>

#include <ctime>
#include <chrono>
#include <filesystem>

#include <QList>
#include <QFile>
#include <QDate>
#include <QTime>
#include <QObject>
#include <QScreen>
#include <QCursor>
#include <QDateTime>
#include <QSslSocket>
#include <QApplication>
#include <QDesktopWidget>
#include <QGuiApplication>
#include <QSslCertificate>

#ifdef LTSM_PKCS11_AUTH
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
#include "ltsm_ldap_wrapper.h"
#endif

#include <boost/asio/io_context.hpp>

#include "ltsm_tools.h"
#include "ltsm_global.h"
#include "ltsm_pkcs11.h"
#include "ltsm_application.h"
#include "ltsm_helperwindow.h"
#include "ltsm_pkcs11_session.h"

#include "ui_ltsm_helperwindow.h"

using namespace std::chrono_literals;

namespace LTSM::LoginHelper {
    /// DBusProxy
    DBusProxy::DBusProxy(int display) :
#ifdef SDBUS_2_0_API
        ProxyInterfaces(sdbus::createSystemBusConnection(), sdbus::ServiceName {LTSM::dbus_manager_service_name}, sdbus::ObjectPath {LTSM::dbus_manager_service_path}),
#else
        ProxyInterfaces(sdbus::createSystemBusConnection(), LTSM::dbus_manager_service_name, LTSM::dbus_manager_service_path),
#endif
        displayNum(display) {
        registerProxy();
    }

    DBusProxy::~DBusProxy() {
        unregisterProxy();
    }

    void DBusProxy::onLoginFailure(const int32_t & display, const std::string & msg) {
        if(display == displayNum) {
            Application::debug(DebugType::Dbus, "{}: display: {}, message: `{}'",
                               NS_FuncNameV, display, msg);

            Q_EMIT loginFailureNotify(QString::fromStdString(msg));
        }
    }

    void DBusProxy::onLoginSuccess(const int32_t & display, const std::string & userName, const uint32_t & userUid) {
        if(display == displayNum) {
            Application::debug(DebugType::Dbus, "{}: display: {}, username: `{}', uid: {}",
                               NS_FuncNameV, display, userName, userUid);

            Q_EMIT loginSuccessNotify(QString::fromStdString(userName));
        }
    }

    void DBusProxy::onHelperSetLoginPassword(const int32_t & display, const std::string & login,
            const std::string & pass, const bool & autologin) {
        if(display == displayNum) {
            Application::debug(DebugType::Dbus, "{}: display: {}, login: `{}', pass length: {}, auto login: {}",
                               NS_FuncNameV, display, login, pass.size(), static_cast<int>(autologin));

            Q_EMIT loginPasswordChangedNotify(QString::fromStdString(login), QString::fromStdString(pass), autologin);
        }
    }

    void DBusProxy::onHelperPkcs11ListennerStarted(const int32_t & display, const int32_t & connectorId) {
        if(display == displayNum) {
            Application::debug(DebugType::Dbus, "{}: display: {}, connectorId: {:#010x}",
                               NS_FuncNameV, display, connectorId);

            Q_EMIT pkcs11ListennerStartedNotify(connectorId);
        }
    }

    void DBusProxy::onHelperSetTimezone(const int32_t & display, const std::string & tz) {
        if(display == displayNum) {
            Application::debug(DebugType::Dbus, "{}: display: {}, tz: `{}'",
                               NS_FuncNameV, display, tz);

            setenv("TZ", tz.c_str(), 1);
        }
    }

    void DBusProxy::onShutdownConnector(const int32_t & display) {
        if(display == displayNum) {
            Application::debug(DebugType::Dbus, "{}: display: {}",
                               NS_FuncNameV, display);

            Q_EMIT connectorShutdownNotify();
        }
    }

    /// LoginWindow
    LoginWindow::LoginWindow(QWidget* parent) :
        QMainWindow(parent), ApplicationJsonConfig("ltsm_helper"),
        ui(new Ui::LoginWindow), dateFormat("dddd dd MMMM, hh:mm:ss"), displayNum(0), timerOneSec(0), timer200ms(0),
        timerReloadUsers(0), labelPause(0), loginAutoComplete(false), initArguments(false), tokenAuthMode(false) {
        if(! RootDisplay::displayConnect(-1, XCB::InitModules::Xkb, nullptr)) {
            Application::error("{}: xcb connect failed", NS_FuncNameV);
            throw xcb_error(NS_FuncNameS);
        }

        ui->setupUi(this);
        ui->labelDomain->hide();
        ui->comboBoxDomain->hide();
        ui->labelInfo->setText(QDateTime::currentDateTime().toString(dateFormat));
        ui->labelInfo->setStyleSheet("QLabel { color: blue; }");
        ui->labelTitle->setText(tr("X11 Remote Desktop"));
        ui->comboBoxUsername->setFocus();
        setWindowFlags(Qt::FramelessWindowHint);
        setMouseTracking(true);
        connect(ui->comboBoxDomain, SIGNAL(currentIndexChanged(int)), this, SLOT(domainIndexChanged(int)),
                Qt::QueuedConnection);
        connect(ui->comboBoxUsername, SIGNAL(currentIndexChanged(int)), this, SLOT(usernameIndexChanged(int)),
                Qt::QueuedConnection);

        auto displayScreen = XCB::Connector::displayScreen();
        displayNum = displayScreen.first;

        dbus.reset(new DBusProxy(displayNum));

        connect(dbus.data(), SIGNAL(loginFailureNotify(const QString &)), this, SLOT(loginFailureCallback(const QString &)));
        connect(dbus.data(), SIGNAL(loginSuccessNotify(const QString &)), this, SLOT(loginSuccessCallback(const QString &)));

        connect(dbus.data(), SIGNAL(loginPasswordChangedNotify(const QString &, const QString &, bool)),
                this, SLOT(setLoginPasswordCallback(const QString &, const QString &, bool)));

        connect(dbus.data(), SIGNAL(pkcs11ListennerStartedNotify(int)), this, SLOT(pkcs11ListennerCallback(int)));
        connect(dbus.data(), SIGNAL(connectorShutdownNotify()), this, SLOT(shutdownConnectorCallback()));

        loginTimeSec = configGetInteger("login:timeout:sec");

        if(auto env = getenv("LTSM_SESSION_TEST")) {
            try {
                if(auto sid = std::stoi(env); sid == displayNum) {
                    loginTimeSec = 600;
                }
            } catch(...) {
            }
        }

        timerOneSec = startTimer(std::chrono::seconds(1));
        timer200ms = startTimer(std::chrono::milliseconds(200));
        timerReloadUsers = startTimer(std::chrono::minutes(3));

        if(auto extXkb = static_cast<const XCB::ModuleXkb*>(XCB::RootDisplay::getExtensionConst(XCB::Module::XKB))) {
            auto names = extXkb->getNames();
            int group = extXkb->getLayoutGroup();

            if(0 <= group && group < names.size()) {
                ui->labelXkb->setText(QString::fromStdString(names[group]).toUpper().left(2));
            }
        }

        Application::info("helper started, display: {}, pid: {}", displayNum, getpid());
    }

    LoginWindow::~LoginWindow() {
        delete ui;
    }

    void LoginWindow::switchLoginMode(void) {
        Application::debug(DebugType::App, "{}: set login mode", NS_FuncNameV);

        tokenAuthMode = false;
        ui->labelDomain->setText(tr("domain:"));
        ui->labelUsername->setText(tr("username:"));
        ui->labelPassword->setText(tr("password:"));
        ui->comboBoxUsername->lineEdit()->setReadOnly(false);
        ui->comboBoxDomain->lineEdit()->setReadOnly(false);
        ui->comboBoxUsername->setFocus();
        ui->comboBoxUsername->lineEdit()->clear();
        ui->lineEditPassword->clear();
        ui->labelDomain->hide();
        ui->comboBoxDomain->hide();
        ui->pushButtonLogin->setDisabled(false);
        reloadUsersList();
    }

    QString tokenTooltip(const Pkcs11Token & st) {
        auto manufacturerId = QString(QByteArray((char*) st.tokenInfo.manufacturerID,
                                      sizeof(st.tokenInfo.manufacturerID)).trimmed());
        auto label = QString(QByteArray((char*) st.tokenInfo.label, sizeof(st.tokenInfo.label)).trimmed());
        auto hardware = QString("%1.%2").arg(st.tokenInfo.hardwareVersion.major).arg(st.tokenInfo.hardwareVersion.minor);
        auto firmware = QString("%1.%2").arg(st.tokenInfo.firmwareVersion.major).arg(st.tokenInfo.firmwareVersion.minor);
        return QString("manufacturer id: %1\nlabel: %2\nhardware version: %3\nfirmware version: %4").
               arg(manufacturerId).arg(label).arg(hardware).arg(firmware);
    }

    QString sslTooltip(const QSslCertificate & ssl) {
        auto serial = QString(QByteArray::fromHex(ssl.serialNumber()).toHex(':'));
        auto email = ssl.subjectInfo(QSslCertificate::EmailAddress).join("");
        auto org = ssl.subjectInfo(QSslCertificate::Organization).join("");
#if QT_VERSION < QT_VERSION_CHECK(5, 12, 0)
        auto issuer = ssl.issuerInfo(QSslCertificate::CommonName).join(":");
#else
        auto issuer = ssl.issuerDisplayName();
#endif
        return QString("serial number: %1\nemail address: %2\nexpired date: %3\norganization: %4\nissuer: %5").
               arg(serial).arg(email).arg(ssl.expiryDate().toString()).arg(org).arg(issuer);
    }

    void LoginWindow::tokensChanged(void) {
#ifdef LTSM_PKCS11_AUTH
        auto tokens = pkcs11->getTokens();

        Application::debug(DebugType::App, "{}: tokens count: {}", NS_FuncNameV, tokens.size());

        if(tokens.empty()) {
            switchLoginMode();
            return;
        }

        tokenAuthMode = true;
        ui->labelDomain->setVisible(true);
        ui->comboBoxDomain->setVisible(true);
        ui->labelDomain->setText("token id:");
        ui->labelUsername->setText("certificate:");
        ui->labelPassword->setText("pin code:");
        ui->comboBoxDomain->clear();
        ui->comboBoxUsername->clear();
        ui->lineEditPassword->clear();
        int rowIndex = 0;

        for(const auto & st : tokens) {
            auto model = QString(QByteArray((char*) st.tokenInfo.model, sizeof(st.tokenInfo.model)).trimmed());
            auto serialNumber = QString(QByteArray((char*) st.tokenInfo.serialNumber, sizeof(st.tokenInfo.serialNumber)).trimmed());
            ui->comboBoxDomain->addItem(QString("%1 (%2)").arg(model).arg(serialNumber), QByteArray((const char*) & st,
                                        sizeof(st)));
            ui->comboBoxDomain->setItemData(rowIndex, tokenTooltip(st), Qt::ToolTipRole);
            rowIndex++;
        }

        ui->comboBoxDomain->lineEdit()->setReadOnly(true);
        ui->comboBoxDomain->setCurrentIndex(0);
        ui->lineEditPassword->setFocus();
#endif
    }

    void LoginWindow::domainIndexChanged(int index) {
        if(index < 0) {
            return;
        }

        if(tokenAuthMode) {
            auto buf = ui->comboBoxDomain->itemData(index, Qt::UserRole).toByteArray();

            if(buf.isEmpty() || buf.size() != sizeof(Pkcs11Token)) {
                Application::error("{}: {} failed, index: {}", NS_FuncNameV, "item", index);
                return;
            }

            ui->comboBoxUsername->clear();
            ui->lineEditPassword->clear();
            auto tokenPtr = reinterpret_cast<const Pkcs11Token*>(buf.data());
            ui->comboBoxDomain->setToolTip(tokenTooltip(* tokenPtr));
            int rowIndex = 0;
            auto certs = pkcs11->getCertificates(tokenPtr->slotId);

            if(certs.empty()) {
                setLabelError("token empty");
                ui->pushButtonLogin->setDisabled(true);
                return;
            }

            for(const auto & cert : certs) {
                auto ssl = QSslCertificate(QByteArray((const char*) cert.objectValue.data(), cert.objectValue.size()), QSsl::Der);

                if(ssl.isNull()) {
                    continue;
                }

#if QT_VERSION < QT_VERSION_CHECK(5, 12, 0)
                auto subject = ssl.subjectInfo(QSslCertificate::CommonName).join(":");
#else
                auto subject = ssl.subjectDisplayName();
#endif
                ui->comboBoxUsername->addItem(subject, QByteArray((const char*) & cert, sizeof(cert)));
                ui->comboBoxUsername->setItemData(rowIndex, sslTooltip(ssl), Qt::ToolTipRole);
                rowIndex++;
            }

            ui->comboBoxUsername->setCurrentIndex(0);
            ui->comboBoxUsername->lineEdit()->setReadOnly(true);
            ui->pushButtonLogin->setDisabled(false);
        }
    }

    void LoginWindow::usernameIndexChanged(int index) {
        if(index < 0) {
            return;
        }

        if(tokenAuthMode) {
            auto buf = ui->comboBoxUsername->itemData(index, Qt::UserRole).toByteArray();

            if(buf.isEmpty() || buf.size() != sizeof(Pkcs11Cert)) {
                Application::error("{}: {} failed, index: {}", NS_FuncNameV, "item", index);
                return;
            }

            auto certPtr = reinterpret_cast<const Pkcs11Cert*>(buf.data());
            auto ssl = QSslCertificate(QByteArray((const char*) certPtr->objectValue.data(), certPtr->objectValue.size()),
                                       QSsl::Der);
            ui->comboBoxUsername->setToolTip(sslTooltip(ssl));
            ui->pushButtonLogin->setDisabled(false);

            if(ssl.expiryDate() < QDateTime::currentDateTime()) {
                setLabelError("certificate expired");
                ui->pushButtonLogin->setDisabled(true);
            }
        } else {
            ui->pushButtonLogin->setDisabled(ui->comboBoxUsername->currentText().isEmpty() ||
                                             ui->lineEditPassword->text().isEmpty());
        }
    }

#ifdef LTSM_PKCS11_AUTH
    struct OpensslErrorInfo {
        unsigned long code = 0;
        std::string message;
    };

    OpensslErrorInfo lastOpensslError() {
        unsigned long code = ERR_get_error();

        if(code == 0) {
            return { 0, "unknown error" };
        }

        char buf[256] = {};
        ERR_error_string_n(code, buf, sizeof(buf));
        ERR_clear_error();
        return { code, buf };
    }

    std::vector<uint8_t> rsaEncryptData(const std::vector<uint8_t> & certder, const std::vector<uint8_t> & vals) {
        if(certder.size() > static_cast<size_t>(std::numeric_limits<long>::max())) {
            Application::error("{}: certificate buffer is too large", NS_FuncNameV);
            throw std::runtime_error(NS_FuncNameS);
        }

        ERR_clear_error();

        const unsigned char* p = certder.data();
        std::unique_ptr<X509, decltype(&X509_free)> cert(
            d2i_X509(nullptr, &p, static_cast<long>(certder.size())),
            &X509_free
        );

        if(! cert) {
            const auto err = lastOpensslError();
            Application::error("{}: {} failed, error: {}, code: {}", NS_FuncNameV, "d2i_X509", err.message, err.code);
            throw std::runtime_error(NS_FuncNameS);
        }

        std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> pkey(
            X509_get_pubkey(cert.get()),
            &EVP_PKEY_free
        );

        if(! pkey) {
            const auto err = lastOpensslError();
            Application::error("{}: {} failed, error: {}, code: {}", NS_FuncNameV, "X509_get_pubkey", err.message, err.code);
            throw std::runtime_error(NS_FuncNameS);
        }

        std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> ctx(
            EVP_PKEY_CTX_new(pkey.get(), nullptr),
            &EVP_PKEY_CTX_free
        );

        if(! ctx) {
            const auto err = lastOpensslError();
            Application::error("{}: {} failed, error: {}, code: {}", NS_FuncNameV, "EVP_PKEY_CTX_new", err.message, err.code);
            throw std::runtime_error(NS_FuncNameS);
        }

        if(EVP_PKEY_encrypt_init(ctx.get()) <= 0) {
            const auto err = lastOpensslError();
            Application::error("{}: {} failed, error: {}, code: {}", NS_FuncNameV, "EVP_PKEY_encrypt_init", err.message, err.code);
            throw std::runtime_error(NS_FuncNameS);
        }

        // Соответствует поведению gnutls_pubkey_encrypt_data с flags = 0 для RSA
        if(EVP_PKEY_CTX_set_rsa_padding(ctx.get(), RSA_PKCS1_PADDING) <= 0) {
            const auto err = lastOpensslError();
            Application::error("{}: {} failed, error: {}, code: {}", NS_FuncNameV, "EVP_PKEY_CTX_set_rsa_padding", err.message, err.code);
            throw std::runtime_error(NS_FuncNameS);
        }

        size_t outlen = 0;

        if(EVP_PKEY_encrypt(ctx.get(), nullptr, &outlen, vals.data(), vals.size()) <= 0) {
            const auto err = lastOpensslError();
            Application::error("{}: {} (size) failed, error: {}, code: {}", NS_FuncNameV, "EVP_PKEY_encrypt", err.message, err.code);
            throw std::runtime_error(NS_FuncNameS);
        }

        std::vector<uint8_t> out(outlen);

        if(EVP_PKEY_encrypt(ctx.get(), out.data(), &outlen, vals.data(), vals.size()) <= 0) {
            const auto err = lastOpensslError();
            Application::error("{}: {} failed, error: {}, code: {}", NS_FuncNameV, "EVP_PKEY_encrypt", err.message, err.code);
            throw std::runtime_error(NS_FuncNameS);
        }

        out.resize(outlen);
        return out;
    }
#endif

    void LoginWindow::loginClicked(void) {
        Application::error("{}: tokenAuthMode: {}", NS_FuncNameV, (int) tokenAuthMode);

        ui->pushButtonLogin->setDisabled(true);
        ui->comboBoxUsername->setDisabled(true);
        ui->lineEditPassword->setDisabled(true);

        if(! tokenAuthMode) {
            auto login = ui->comboBoxUsername->currentText().toStdString();
            auto pass = ui->lineEditPassword->text().toStdString();

            Application::debug(DebugType::App, "{}: display: {}, user: `{}', pass length: {}",
                               NS_FuncNameV, displayNum, login, pass.size());

            if(! dbus->busSetAuthenticateLoginPass(displayNum, login, pass)) {
                Application::error("{}: {}, display: {}, user: `{}'",
                                   NS_FuncNameV, "session failed", displayNum, login);
                // failed
                close();
            }

            // success
            return;
        }

#ifdef LTSM_PKCS11_AUTH
        auto bufToken = ui->comboBoxDomain->currentData(Qt::UserRole).toByteArray();
        auto tokenPtr = reinterpret_cast<const Pkcs11Token*>(bufToken.data());
        auto bufCert = ui->comboBoxUsername->currentData(Qt::UserRole).toByteArray();
        auto certPtr = reinterpret_cast<const Pkcs11Cert*>(bufCert.data());
        auto ssl = QSslCertificate(QByteArray((const char*) certPtr->objectValue.data(), certPtr->objectValue.size()),
                                   QSsl::Der);
        auto pin = ui->lineEditPassword->text().toStdString();
        // generate 32byte hash
        std::vector<uint8_t> hash1 = Tools::randomBytes(32);

        Application::debug(DebugType::Pkcs11, "{}: hash1 random bytes: {}", NS_FuncNameV, hash1.size());
        setLabelInfo("check token...");

        auto returnInvalidCert = [ui = this->ui]() {
            ui->pushButtonLogin->setDisabled(false);
            ui->comboBoxUsername->setDisabled(false);
            //ui->comboBoxUsername->setToolTip("");
            ui->lineEditPassword->setDisabled(false);
            ui->lineEditPassword->setFocus();
        };

        try {
            auto enc = rsaEncryptData(certPtr->objectValue, hash1);
            Application::debug(DebugType::Pkcs11, "{}: hash1 encrypted size: {}", NS_FuncNameV, enc.size());

            std::vector<uint8_t> hash2 = pkcs11->decryptData(tokenPtr->slotId, pin, certPtr->objectId, enc.data(), enc.size(),
                                         CKM_RSA_PKCS);

            Application::debug(DebugType::Pkcs11, "{}: hash2 decrypted size: {}", NS_FuncNameV, hash2.size());

            if(hash1 != hash2) {
                setLabelError("invalid token hash");
                return returnInvalidCert();
            }
        } catch(const std::exception & err) {
            setLabelError("system error");
            Application::error("{}: exception: {}", NS_FuncNameV, err.what());
            return returnInvalidCert();
        }

        // verify certs chain
        if(configGetBoolean("pkcs11:ca:verify", true)) {
            auto listErrors = QSslCertificate::verify(QList<QSslCertificate>() << ssl);

            if(listErrors.size()) {
                for(auto & err : listErrors) {
                    setLabelError(err.errorString());
                    Application::warning("{}: {} failed, error: {}", NS_FuncNameV, "cert verify", err.errorString().toStdString());
                }

                return returnInvalidCert();
            }
        }

        // check cert expires
        if(configGetBoolean("pkcs11:cert:expires", true)) {
            if(ssl.expiryDate() < QDateTime::currentDateTime()) {
                setLabelError("certificate expired");
                Application::warning("{}: {} failed, error: {}", NS_FuncNameV, "cert verify", "expired date");
                return returnInvalidCert();
            }
        }

        Application::notice("{}: {} success", NS_FuncNameV, "pkcs11 check");

        auto authType = configGetString("pkcs11:auth:type");
        std::string login;

        if(authType == "cert:email") {
            if(auto list = ssl.subjectInfo(QSslCertificate::EmailAddress); list.size()) {
                login = list.front().toStdString();
                Application::debug(DebugType::Pkcs11, "{}: pkcs:auth = `{}', login found: `{}'", NS_FuncNameV, "cert:email", login);
            } else {
                setLabelError("cert:email not found");
                Application::warning("{}: {} failed", NS_FuncNameV, "cert:email");
                return returnInvalidCert();
            }
        } else if(authType == "cert:cn") {
            if(auto list = ssl.subjectInfo(QSslCertificate::CommonName); list.size()) {
                login = list.front().toStdString();
                Application::debug(DebugType::Pkcs11, "{}: pkcs:auth = `{}', login found: `{}'", NS_FuncNameV, "cert:cn", login);
            } else {
                setLabelError("cert:cn not found");
                Application::warning("{}: {} failed", NS_FuncNameV, "cert:cn");
                return returnInvalidCert();
            }
        } else if(authType == "script") {
            if(auto cmd = configGetString("pkcs11:script:path"); std::filesystem::exists(cmd)) {
                auto sha256 = ssl.digest(QCryptographicHash::Sha256);
                auto arg = QString("digest:sha256:").append(sha256.toHex());
                login = Tools::runcmd(cmd.append(" ").append(arg.toStdString()));
                Application::debug(DebugType::Pkcs11, "{}: pkcs:auth = `{}', login found: `{}'", NS_FuncNameV, "script", login);
            } else {
                setLabelError("script not found");
                Application::warning("{}: path not found: `{}'", NS_FuncNameV, cmd);
                return returnInvalidCert();
            }
        }

#ifdef LTSM_WITH_LDAP
        else if(authType == "ldap") {
            QScopedPointer<LTSM::LdapWrapper> ldap;

            try {
                ldap.reset(new LdapWrapper());
            } catch(const std::exception &) {
                setLabelError("LDAP failed");
                Application::warning("{}: {}", NS_FuncNameV, "LDAP failed");
                return returnInvalidCert();
            }

            auto der = ssl.toDer();

            if(auto res = ldap->search(LDAP_SCOPE_SUBTREE, { "userCertificate" }, "userCertificate;binary=*"); res.size()) {
                if(auto it = std::ranges::find_if(res, [&der](auto & st) {
                return st.hasValue(der.data(), der.size());
                }); it != res.end()) {
                    if(res = ldap->search(LDAP_SCOPE_BASE, { "uid" }, nullptr, it->dn()); res.size())
                        login = view2string(res.front().valueString());
                }
            }

            if(login.empty()) {
                setLabelError("LDAP cert not found");
                Application::warning("{}: {}", NS_FuncNameV, "LDAP cert not found");
                return returnInvalidCert();
            }
        }

#endif

        if(login.empty()) {
            setLabelError("login not found");
            Application::warning("{}: {}", NS_FuncNameV, "login not found");
            return returnInvalidCert();
        }

        Application::debug(DebugType::Pkcs11, "{}: display: {}, login found: `{}'",
                           NS_FuncNameV, displayNum, login);

        setLabelInfo("Login found");

        if(! dbus->busSetAuthenticateToken(displayNum, login)) {
            Application::error("{}: {}, display: {}, user: `{}'",
                               NS_FuncNameV, "session failed", displayNum, login);

            // failed
            close();
        }

        // success
#endif
    }

    void LoginWindow::passwordChanged(const QString & pass) {
        if(tokenAuthMode) {
            ui->pushButtonLogin->setDisabled(pass.isEmpty());
        } else {
            ui->pushButtonLogin->setDisabled(ui->comboBoxUsername->currentText().isEmpty() ||
                                             ui->lineEditPassword->text().isEmpty());
        }
    }

    void LoginWindow::showEvent(QShowEvent* ev) {
        if(QEvent::Show == ev->type()) {
            auto screen = QGuiApplication::primaryScreen();
            auto pos = (screen->size() - QMainWindow::size()) / 2;
            move(pos.width(), pos.height());

            if(! initArguments) {
                if(auto title = QString::fromStdString(configGetString("title:format")); ! title.isEmpty()) {
                    auto version = dbus->busGetServiceVersion();
                    title.replace("%{version}", QString::number(version));
                    ui->labelTitle->setText(title);
                }

                dateFormat = QString::fromStdString(configGetString("datetime:format"));
                loginAutoComplete = configGetBoolean("login:autocomplete");
                auto encryption = dbus->busEncryptionInfo(displayNum);
                ui->lineEditEncryption->setText(QString::fromStdString(encryption));

                if(loginAutoComplete) {
                    reloadUsersList();
                }

                initArguments = true;
            }
        }
    }

    void LoginWindow::timerEvent(QTimerEvent* ev) {
        if(ev->timerId() == timerOneSec) {
            if(0 < labelPause) {
                labelPause--;
            } else {
                ui->labelInfo->setText(QDateTime::currentDateTime().toString(dateFormat));
                ui->labelInfo->setStyleSheet("QLabel { color: blue; }");
            }

            // change display size
            if(auto primary = QGuiApplication::primaryScreen(); screenSize != primary->geometry().size()) {
                screenSize = primary->geometry().size();
                int nx = (screenSize.width() - QMainWindow::width()) / 2;
                int ny = (screenSize.height() - QMainWindow::height()) / 2;
                move(nx, ny);
            }

            if(ui->lineEditEncryption->text().isEmpty()) {
                auto encryption = dbus->busEncryptionInfo(displayNum);
                ui->lineEditEncryption->setText(QString::fromStdString(encryption));
            }

            if(0 < loginTimeSec) {
                loginTimeSec--;

                if(0 == loginTimeSec) {
                    Application::debug(DebugType::App, "{}: close", NS_FuncNameV);
                    close();
                }
            }
        } else if(ev->timerId() == timer200ms) {
            if(auto err = XCB::RootDisplay::hasError()) {
                Application::error("{}: x11 has error: {}", NS_FuncNameV, err);
                return;
            }

            // xcb pool events (processed xcb::damage/fixes/randr/xkb events)
            if(auto xcbEvent = XCB::RootDisplay::pollEvent()) {
                std::this_thread::yield();
            }
        } else if(ev->timerId() == timerReloadUsers && loginAutoComplete) {
            reloadUsersList();
        }
    }

    void LoginWindow::mouseMoveEvent(QMouseEvent* ev) {
        if((ev->buttons() & Qt::LeftButton) && titleBarPressed) {
            auto distance = ev->globalPos() - *titleBarPressed;
            *titleBarPressed = ev->globalPos();
            move(pos() + distance);
        }
    }

    void LoginWindow::mousePressEvent(QMouseEvent* ev) {
        if(ui->labelTitle->geometry().contains(ev->pos())) {
            titleBarPressed.reset(new QPoint(ev->globalPos()));
        }
    }

    void LoginWindow::mouseReleaseEvent(QMouseEvent*) {
        titleBarPressed.reset();
    }

    void LoginWindow::keyPressEvent(QKeyEvent*) {
    }

    void LoginWindow::reloadUsersList(void) {
        ui->comboBoxUsername->clear();
        ui->comboBoxUsername->setEditText(prefferedLogin);

        for(const auto & user : dbus->helperGetUsersList(displayNum)) {
            ui->comboBoxUsername->addItem(QString::fromStdString(user));
        }
    }

    void LoginWindow::pkcs11ListennerCallback(int connectorId) {
#ifdef LTSM_PKCS11_AUTH

        if(! pkcs11) {
            pkcs11.reset(new Pkcs11Client(displayNum, this));
            connect(pkcs11.data(), SIGNAL(pkcs11TokensChanged()), this, SLOT(tokensChanged()), Qt::QueuedConnection);
            pkcs11->start();
        }

#endif
    }

    void LoginWindow::loginFailureCallback(const QString & error) {
        Application::error("{}: login failure", NS_FuncNameV);
        ui->pushButtonLogin->setDisabled(false);
        ui->comboBoxUsername->setDisabled(false);
        ui->lineEditPassword->setDisabled(false);
        ui->lineEditPassword->selectAll();
        ui->lineEditPassword->setFocus();
        setLabelError(error);
    }

    void LoginWindow::shutdownConnectorCallback(void) {
        Application::debug(DebugType::App, "{}: close", NS_FuncNameV);
        close();
    }

    void LoginWindow::loginSuccessCallback(const QString & username) {
        Application::debug(DebugType::App, "{}: close", NS_FuncNameV);
        close();
    }

    void LoginWindow::setLoginPasswordCallback(const QString & login, const QString & pass, bool autoLogin) {
        if(0 < login.size()) {
            prefferedLogin = login;
            ui->comboBoxUsername->setEditText(prefferedLogin);
            ui->lineEditPassword->setFocus();

            if(0 < pass.size()) {
                ui->lineEditPassword->setText(pass);
            }

            if(autoLogin) {
                loginClicked();
            }
        }
    }

    void LoginWindow::setLabelError(const QString & error) {
        ui->labelInfo->setText(error);
        ui->labelInfo->setStyleSheet("QLabel { color: red; }");
        labelPause = 2;
    }

    void LoginWindow::setLabelInfo(const QString & info) {
        ui->labelInfo->setText(info);
        ui->labelInfo->setStyleSheet("QLabel { color: blue; }");
        labelPause = 2;
    }

    void LoginWindow::xcbXkbGroupChangedEvent(int group) {
        if(auto extXkb = static_cast<const XCB::ModuleXkb*>(XCB::RootDisplay::getExtensionConst(XCB::Module::XKB))) {
            auto names = extXkb->getNames();

            if(0 <= group && group < names.size()) {
                ui->labelXkb->setText(QString::fromStdString(names[group]).toUpper().left(2));
            }
        }
    }

    /*
    QDateTime fromStringTime(const std::string & str)
    {
        // dont use QDateTime::fromString
        // date cert in C locale, example: "Sep 12 00:11:22 2022 GMT"
        // QDateTime::fromString expected localized format and return invalid
        struct tm tm;

        if(strptime(str.c_str(), "%b {} %H:%M:%S %Y", & tm))
            return QDateTime(QDate(1900 + tm.tm_year, tm.tm_mon + 1, tm.tm_mday), QTime(tm.tm_hour, tm.tm_min, tm.tm_sec), Qt::UTC);

        return QDateTime();
    }
    */
}
