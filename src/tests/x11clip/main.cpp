#include <chrono>
#include <thread>
#include <fstream>
#include <cstring>
#include <iostream>
#include <exception>
#include <filesystem>

#include "ltsm_tools.h"
#include "ltsm_xcb_wrapper.h"
#include "ltsm_application.h"

using namespace LTSM;
using namespace std::chrono_literals;

// Timeout
template<typename TimeType = std::chrono::milliseconds>
struct ToolsTimePoint {
    std::chrono::steady_clock::time_point tp;
    TimeType dt;

    explicit ToolsTimePoint(TimeType val) : tp(std::chrono::steady_clock::now()), dt(val) {
    }

    bool check(void) {
        auto now = std::chrono::steady_clock::now();
        if(dt < now - tp) {
            tp = now;
            return true;
        }
        return false;
    }
};

class X11Clip : public Application, public XCB::RootDisplay {
  public:
    X11Clip(int display) : Application("x11clip"), XCB::RootDisplay(display) {
        Application::info("DisplayInfo: width: {}, height: {}, depth: {}, maxreq: {}", width(), height(), depth(), getMaxRequest());
        XCB::RootDisplay::extensionDisable(XCB::Module::DAMAGE);
    }

    virtual int start(void) = 0;
};

class X11ClipCopy : public X11Clip, public XCB::SelectionRecipient {
    XCB::ModuleCopySelection* copy = nullptr;
    xcb_atom_t target = XCB_ATOM_STRING;
    xcb_atom_t targets = XCB_ATOM_NONE;
    std::filesystem::path file;

  protected:
    void selectionReceiveData(xcb_atom_t atom, std::vector<uint8_t>&& buf) override {
        auto name = getAtomName(atom);
        Application::info("{}: atom: `{}', size: {}", NS_FuncNameV, name.data(), buf.size());

        if(! file.empty()) {
            Tools::binaryToFile(buf.data(), buf.size(), file);
        }
    }

    void selectionReceiveTargets(const xcb_atom_t* beg, const xcb_atom_t* end) override {
        std::for_each(beg, end, [&](auto & atom) {
            Application::info("{}: target: `{}'", "selectionReceiveTargets", getAtomName(atom).data());

            if(atom == target) {
                copy->convertSelection(target, *this);
            }
        });
    }

    void selectionChangedEvent(void) override {
        Application::info("{}", NS_FuncNameV);
        copy->convertSelection(targets, *this);
    }

  public:
    X11ClipCopy(int argc, const char** argv) : X11Clip(-1) {
        if(2 < argc) {
            target = getAtom(argv[2], true);

            if(3 < argc) {
                file = argv[3];
            }
        }

        targets = getAtom("TARGETS", true);
        copy = static_cast<XCB::ModuleCopySelection*>(getExtension(XCB::Module::SELECTION_COPY));

        Application::info("mode: {}, target: `{}', data save: `{}'", "copy", getAtomName(target).data(), file);
    }

    int start(void) override {
        ToolsTimePoint getsel(std::chrono::seconds(3));

        copy->convertSelection(targets, *this);

        while(! hasError()) {
            while(auto ev = pollEvent()) {
            }

            if(getsel.check()) {
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        return EXIT_SUCCESS;
    }
};

class X11ClipPaste : public X11Clip, public XCB::SelectionSource {
    XCB::ModulePasteSelection* paste = nullptr;
    xcb_atom_t target = XCB_ATOM_NONE;

    BinaryBuf buf;

  protected:
    std::vector<xcb_atom_t> selectionSourceTargets(void) const override {
        return { target };
    }

    size_t selectionSourceSize(xcb_atom_t atom) const override {
        Application::info("{}, atom: `{}'", NS_FuncNameV, getAtomName(atom).data());

        if(atom == target) {
            return buf.size();
        }

        return 0;
    }

    std::vector<uint8_t> selectionSourceData(xcb_atom_t atom, size_t offset, uint32_t length) const override {
        Application::info("{}, atom: `{}', offset: {}, length: {}", NS_FuncNameV, getAtomName(atom).data(), offset, length);

        if(atom == target) {
            if(offset + length <= buf.size()) {
                return std::vector<uint8_t>(buf.begin() + offset, buf.begin() + offset + length);
            } else {
                Application::error("invalid length: {}, offset: {}", length, offset);
            }
        }

        return {};
    }

  public:
    X11ClipPaste(int argc, const char** argv) : X11Clip(-1) {
        std::string_view test{"0123456789"};

        if(2 < argc) {
            target = getAtom(argv[2], true);

            if(3 < argc) {
                buf = Tools::fileToBinaryBuf(argv[3]);
            }
        }

        if(target == XCB_ATOM_NONE) {
            target = XCB_ATOM_STRING;
        }

        if(buf.empty()) {
            buf.assign(test.begin(), test.end());
        }

        Application::info("mode: {}, target: `{}', data size: {}", "paste", getAtomName(target).data(), buf.size());
        paste = static_cast<XCB::ModulePasteSelection*>(getExtension(XCB::Module::SELECTION_PASTE));
    }

    int start(void) override {
        ToolsTimePoint getsel(std::chrono::seconds(3));

        auto thr = std::thread([this]() {
            while(! this->hasError()) {
                while(auto ev = this->pollEvent()) {
                }

                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });

        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        paste->setSelectionOwner(*this);

        thr.join();
        return EXIT_SUCCESS;
    }
};

int main(int argc, const char** argv) {
    try {
        Application::setDebugLevel(DebugLevel::Info);

        if(1 < argc) {
            std::unique_ptr<X11Clip> app;

            if(0 == strcmp(argv[1], "copy")) {
                app = std::make_unique<X11ClipCopy>(argc, argv);
            } else if(0 == strcmp(argv[1], "paste")) {
                app = std::make_unique<X11ClipPaste>(argc, argv);
            }

            if(app) {
                return app->start();
            }
        }

        std::cout << "usage: " << argv[0] << " <copy|paste> <target atom> <file>" << std::endl;
        return EXIT_SUCCESS;
    } catch(const std::exception & err) {
        Application::error("exception: {}", err.what());
    }

    return EXIT_FAILURE;
}
