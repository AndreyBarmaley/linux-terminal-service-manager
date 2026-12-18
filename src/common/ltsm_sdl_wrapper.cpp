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

#include <iostream>

#include "ltsm_tools.h"
#include "ltsm_application.h"
#include "ltsm_sdl_wrapper.h"

namespace LTSM::SDL {
    XCB::Region displayUsableBounds(void) {
        SDL_Rect rect;
        if(0 != SDL_GetDisplayUsableBounds(0, &rect)) {
            Application::error("{}: {} failed, error: {}", NS_FuncNameV, "SDL_GetDisplayUsableBounds", SDL_GetError());
            throw sdl_error(NS_FuncNameS);
        }
        return XCB::Region(rect.x, rect.y, rect.w, rect.h);
    }

    // Surface
    int Surface::width(void) const {
        assertm(!! ptr_, "invalid surface");
        return ptr_->w;
    }

    int Surface::height(void) const {
        assertm(!! ptr_, "invalid surface");
        return ptr_->h;
    }

    // Texture
    XCB::Size Texture::size(void) const {
        assertm(!! ptr_, "invalid texture");
        int width, height;

        if(0 != SDL_QueryTexture(ptr_.get(), nullptr, nullptr, & width, & height)) {
            Application::error("{}: {} failed, error: {}", NS_FuncNameV, "SDL_QueryTexture", SDL_GetError());
            throw sdl_error(NS_FuncNameS);
        }

        return XCB::Size(width, height);
    }

    void Texture::updateRect(const SDL_Rect* rect, const void* pixels, uint32_t pitch) {
        assertm(!! ptr_, "invalid texture");

        if(0 != SDL_UpdateTexture(ptr_.get(), rect, pixels, pitch)) {
            Application::error("{}: {} failed, error: {}", NS_FuncNameV, "SDL_UpdateTexture", SDL_GetError());
            throw sdl_error(NS_FuncNameS);
        }
    }

    Window::Window(const std::string & title, const XCB::Size & rendsz, const XCB::Size & winsz, int flags, bool accel) :
        render_sz_{rendsz}, window_sz_{winsz}, flags_{flags}, accel_{accel} {

        if(winsz.isEmpty()) {
            window_sz_ = render_sz_;
        }

        // SDL part
        window_.reset(SDL_CreateWindow(title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, window_sz_.width, window_sz_.height, flags_));

        if(! window_) {
            Application::error("{}: {} failed, error: {}", NS_FuncNameV, "SDL_CreateWindow", SDL_GetError());
            throw sdl_error(NS_FuncNameS);
        }

        Application::debug(DebugType::Sdl, "{}: create window, size: {}, flags: {:#08x}", NS_FuncNameV, window_sz_, flags);
        resize(render_sz_, window_sz_);
    }

    Window::~Window() {
        display_.reset();
        renderer_.reset();
        window_.reset();
    }

    void Window::resize(const XCB::Size & rsz, const XCB::Size & wsz) {

        display_.reset();
        renderer_.reset();

        assertm(!! window_.get(), "invalid window");

        render_sz_.width = std::max(rsz.width, static_cast<uint16_t>(640));
        render_sz_.height = std::max(rsz.height, static_cast<uint16_t>(480));

        window_sz_.width = std::max(wsz.width, static_cast<uint16_t>(640));
        window_sz_.height = std::max(wsz.height, static_cast<uint16_t>(480));

        Application::debug(DebugType::Sdl, "{}: render size: {}, window size: {}", NS_FuncNameV, render_sz_, window_sz_);
        SDL_SetWindowSize(window_.get(), window_sz_.width, window_sz_.height);

        renderer_.reset(SDL_CreateRenderer(window_.get(), -1, (accel_ ? SDL_RENDERER_ACCELERATED : SDL_RENDERER_SOFTWARE)));

        if(! renderer_ && accel_) {
            accel_ = false;
            renderer_.reset(SDL_CreateRenderer(window_.get(), -1, SDL_RENDERER_SOFTWARE));
            Application::warning("{}: {} hardware accel failed, switch to software", NS_FuncNameV, "SDL_CreateRenderer");
        }

        if(! renderer_) {
            Application::error("{}: {} failed, error: {}", NS_FuncNameV, "SDL_CreateRenderer", SDL_GetError());
            throw sdl_error(NS_FuncNameS);
        }

        SDL_GetRendererInfo(renderer_.get(), &info_);

        Application::debug(DebugType::Sdl, "{}: create render, size: {}, accel: {}", NS_FuncNameV, render_sz_, accel_);
        display_.reset(SDL_CreateTexture(renderer_.get(), pixelFormat(), SDL_TEXTUREACCESS_TARGET, render_sz_.width, render_sz_.height));

        if(! display_) {
            Application::error("{}: {} failed, error: {}", NS_FuncNameV, "SDL_CreateTexture", SDL_GetError());
            throw sdl_error(NS_FuncNameS);
        }

        SDL_SetRenderDrawBlendMode(renderer_.get(), SDL_BLENDMODE_BLEND);

        if(window_sz_ == render_sz_) {
#if SDL_VERSION_ATLEAST(2, 24, 0)
            SDL_ResetHint(SDL_HINT_RENDER_SCALE_QUALITY);
#else
            SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, nullptr);
#endif
        } else {
            SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
        }

        SDL_RenderClear(renderer_.get());
        SDL_RenderPresent(renderer_.get());
    }

    XCB::Point Window::position(void) const {
        int x = 0, y = 0;
        SDL_GetWindowPosition(window_.get(), &x, &y);
        return XCB::Point(x, y);
    }

    XCB::Region Window::geometry(void) const {
        return XCB::Region{position(), window_sz_};
    }

    const XCB::Size & Window::size(void) const {
        return window_sz_;
    }

    void Window::setPosition(const XCB::Point & pos) {
        SDL_SetWindowPosition(window_.get(), pos.x, pos.y);
    }

    void Window::renderReset(SDL_Texture* target) {

        if(target) {
            int access;

            if(0 != SDL_QueryTexture(target, nullptr, & access, nullptr, nullptr)) {
                Application::error("{}: {} failed, error: {}", NS_FuncNameV, "SDL_QueryTexture", SDL_GetError());
                throw sdl_error(NS_FuncNameS);
            }

            if(access != SDL_TEXTUREACCESS_TARGET) {
                Application::error("{}: not target texture", NS_FuncNameV);
                throw sdl_error(NS_FuncNameS);
            }
        }

        if(0 != SDL_SetRenderTarget(renderer_.get(), target)) {
            Application::error("{}: {} failed, error: {}", NS_FuncNameV, "SDL_SetRenderTarget", SDL_GetError());
            throw sdl_error(NS_FuncNameS);
        }
    }

    void Window::renderClear(const SDL_Color* col, SDL_Texture* target) {
        if(!target) {
            target = display_.get();
        }

        renderReset(target);

        if(0 != SDL_SetRenderDrawColor(renderer_.get(), col->r, col->g, col->b, col->a)) {
            Application::error("{}: {} failed, error: {}", NS_FuncNameV, "SDL_RenderDrawColor", SDL_GetError());
            throw sdl_error(NS_FuncNameS);
        }

        if(0 != SDL_RenderClear(renderer_.get())) {
            Application::error("{}: {} failed, error: {}", NS_FuncNameV, "SDL_RenderClear", SDL_GetError());
            throw sdl_error(NS_FuncNameS);
        }

        if(target == display_.get()) {
            changed_ = true;
        }
    }

    void Window::renderColor(const SDL_Color* col, const SDL_Rect* rt, SDL_Texture* target) {
        if(!target) {
            target = display_.get();
        }

        renderReset(target);

        if(0 != SDL_SetRenderDrawColor(renderer_.get(), col->r, col->g, col->b, col->a)) {
            Application::error("{}: {} failed, error: {}", NS_FuncNameV, "SDL_RenderDrawColor", SDL_GetError());
            throw sdl_error(NS_FuncNameS);
        }

        if(rt->w == 1 && rt->h == 1) {
            if(0 != SDL_RenderDrawPoint(renderer_.get(), rt->x, rt->y)) {
                Application::error("{}: {} failed, error: {}", NS_FuncNameV, "SDL_RenderDrawPoint", SDL_GetError());
                throw sdl_error(NS_FuncNameS);
            }
        } else if(0 != SDL_RenderFillRect(renderer_.get(), rt)) {
            Application::error("{}: {} failed, error: {}", NS_FuncNameV, "SDL_RenderFillRect", SDL_GetError());
            throw sdl_error(NS_FuncNameS);
        }

        if(target == display_.get()) {
            changed_ = true;
        }
    }

    void Window::renderTexture(const SDL_Texture* source, const SDL_Rect* srcrt, SDL_Texture* target, const SDL_Rect* dstrt) {
        assertm(source, "invalid texture");

        if(!target) {
            target = display_.get();
        }

        renderReset(target);

        if(0 != SDL_RenderCopy(renderer_.get(), const_cast<SDL_Texture*>(source), srcrt, dstrt)) {
            Application::error("{}: {} failed, error: {}", NS_FuncNameV, "SDL_RenderCopy", SDL_GetError());
            throw sdl_error(NS_FuncNameS);
        }

        if(target == display_.get()) {
            changed_ = true;
        }
    }

    void Window::renderDisplayUpdateRaw(const SDL_Rect* rect, const void* pixels, uint32_t pitch) {
        assertm(!! display_, "invalid texture");

        if(0 != SDL_UpdateTexture(display_.get(), rect, pixels, pitch)) {
            Application::error("{}: {} failed, error: {}", NS_FuncNameV, "SDL_UpdateTexture", SDL_GetError());
            throw sdl_error(NS_FuncNameS);
        }

        changed_ = true;
    }

    void Window::renderPresent(void) {
        if(changed_) {
            renderReset();

            if(0 != SDL_RenderCopy(renderer_.get(), display_.get(), nullptr, nullptr)) {
                Application::error("{}: {} failed, error: {}", NS_FuncNameV, "SDL_RenderCopy", SDL_GetError());
                throw sdl_error(NS_FuncNameS);
            }
        
            SDL_RenderPresent(renderer_.get());
            changed_ = false;
        }
    }

    Texture Window::createTexture(const XCB::Size & tsz, const SDL_TextureAccess & access, uint32_t format) const {
        if(0 == format) {
            format = pixelFormat();
        }

        if(auto ptr = SDL_CreateTexture(renderer_.get(), format, access, tsz.width, tsz.height)) {
            return Texture(ptr);
        }

        Application::error("{}: {} failed, error: {}", NS_FuncNameV, "SDL_CreateTexture", SDL_GetError());
        throw sdl_error(NS_FuncNameS);
    }

    std::pair<int, int> Window::scaleCoord(int posx, int posy) const {
        std::pair<int, int> res(0, 0);
        int winsz_w, winsz_h, rendsz_w, rendsz_h;
        SDL_GetWindowSize(window_.get(), &winsz_w, &winsz_h);

        if(0 != SDL_QueryTexture(display_.get(), nullptr, nullptr, &rendsz_w, &rendsz_h)) {
            Application::error("{}: {} failed, error: {}", NS_FuncNameV, "SDL_QueryTexture", SDL_GetError());
            throw sdl_error(NS_FuncNameS);
        }

        res.first = posx * rendsz_w / winsz_w;
        res.second = posy * rendsz_h / winsz_h;
        return res;
    }

    void Window::setFullScreen(bool state) {
        SDL_SetWindowFullscreen(window_.get(), state ? SDL_WINDOW_FULLSCREEN : 0);
    }
}
