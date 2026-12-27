// SPDX-License-Identifier: GPL-2.0-or-later
// ScubaSaturn: crash-proof 640x480 in-game touch dashboard with anti-aliased
// Inter TTF typography and rounded cards. Renders into a CPU RGBA8888 buffer
// only when state changes, uploads to a single GLES2 texture, and blits onto
// the companion 640x480 panel using an isolated shader program.
#pragma once

#include <GLES2/gl2.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <algorithm>
#include <string>
#include <vector>
#include "scuba_font.h"

#define STB_IMAGE_STATIC
#ifndef STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_IMPLEMENTATION
#endif
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include "../nanovg/stb_image.h"

extern "C" void YglInvalidateProgramCache(void);

namespace scuba {

enum DashAction {
    ACT_NONE = 0,
    ACT_PAUSE = 1,
    ACT_FASTFWD = 2,
    ACT_MUTE = 3,
    ACT_SAVE = 4,
    ACT_SLOT_PREV = 5,
    ACT_SLOT_NEXT = 6,
    ACT_LOAD = 7,
    ACT_MENU = 8,
    ACT_CHEATS = 9,
    ACT_SCREENSHOT = 10,
    ACT_NEXT_DISC = 11,
};

struct DashCell {
    int x, y, w, h;
    DashAction action;
    bool contains(int px, int py) const {
        return px >= x && px < x + w && py >= y && py < y + h;
    }
};

static const DashCell kDashCells[] = {
    { 12,  86, 140, 94, ACT_PAUSE },
    { 12, 190, 140, 94, ACT_FASTFWD },
    { 12, 294, 140, 94, ACT_MUTE },
    {488,  86, 140, 94, ACT_SAVE },
    {488, 190,  70, 94, ACT_SLOT_PREV },
    {558, 190,  70, 94, ACT_SLOT_NEXT },
    {488, 294, 140, 94, ACT_LOAD },
    {212, 326, 216, 48, ACT_NEXT_DISC },
    { 12, 401, 198, 65, ACT_MENU },
    {221, 401, 198, 65, ACT_CHEATS },
    {430, 401, 198, 65, ACT_SCREENSHOT },
};

class FpsOverlay {
public:
    static constexpr int W = 136;
    static constexpr int H = 28;
    bool enabled = false;

    void draw_gl(int panel_x, int panel_h, int emu_fps, int target_fps, int vdp1_fps) {
        if (!enabled) return;
        if (pixels_.empty()) { pixels_.assign(W * H, 0); dirty_ = true; }
        if (!init_gl()) return;

        if (emu_fps != last_fps_ || target_fps != last_tgt_ || vdp1_fps != last_vdp1_) {
            last_fps_ = emu_fps; last_tgt_ = target_fps; last_vdp1_ = vdp1_fps;
            dirty_ = true;
        }
        if (dirty_) {
            dirty_ = false;
            int pct = target_fps > 0 ? (emu_fps * 100 / target_fps) : 0;
            uint32_t bg = RGBA(14, 14, 20, 210);
            uint32_t accent = pct < 95 ? RGBA(238, 82, 85, 255) : RGBA(245, 184, 40, 255);
            std::fill(pixels_.begin(), pixels_.end(), bg);
            FillRect(pixels_.data(), W, H, 0, 0, 3, H, accent);
            char txt[48];
            snprintf(txt, sizeof(txt), "%d%%  VDP1:%d", pct, vdp1_fps);
            TtfFont::instance().draw_centered(pixels_.data(), W, H, W / 2 + 2, H / 2, txt, 14, RGBA(244, 240, 231, 255), W - 10);
            glBindTexture(GL_TEXTURE_2D, tex_);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, pixels_.data());
        }

        GLint prev_fbo = 0, prev_vp[4] = {0,0,1280,480};
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_fbo);
        glGetIntegerv(GL_VIEWPORT, prev_vp);

        int vx = panel_x + 10;
        int vy = panel_h - H - 10;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(vx, vy, W, H);
        glEnable(GL_SCISSOR_TEST);
        glScissor(vx, vy, W, H);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_STENCIL_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        glUseProgram(prog_);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex_);
        glUniform1i(u_tex_, 0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);

        static const float kQuad[8] = { -1,-1,  1,-1,  -1,1,  1,1 };
        static const float kUv[8]   = {  0, 1,  1, 1,   0,0,  1,0 };
        glEnableVertexAttribArray(a_pos_);
        glEnableVertexAttribArray(a_uv_);
        glVertexAttribPointer(a_pos_, 2, GL_FLOAT, GL_FALSE, 0, kQuad);
        glVertexAttribPointer(a_uv_,  2, GL_FLOAT, GL_FALSE, 0, kUv);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glDisableVertexAttribArray(a_pos_);
        glDisableVertexAttribArray(a_uv_);

        glDisable(GL_BLEND);
        glDisable(GL_SCISSOR_TEST);
        glViewport(prev_vp[0], prev_vp[1], prev_vp[2], prev_vp[3]);
        glBindFramebuffer(GL_FRAMEBUFFER, prev_fbo);
        YglInvalidateProgramCache();
    }

private:
    std::vector<uint32_t> pixels_;
    std::vector<uint32_t> cover_px_;
    int cover_w_ = 0, cover_h_ = 0;
    bool dirty_ = true;
    int last_fps_ = -1, last_tgt_ = -1, last_vdp1_ = -1;
    GLuint prog_ = 0, tex_ = 0;
    GLint a_pos_ = -1, a_uv_ = -1, u_tex_ = -1;
    bool gl_ok_ = false, gl_tried_ = false;

    bool init_gl() {
        if (gl_ok_) return true;
        if (gl_tried_) return false;
        gl_tried_ = true;
        static const char *vs_src =
            "attribute vec2 aPos; attribute vec2 aUv; varying vec2 vUv;\n"
            "void main() { vUv = aUv; gl_Position = vec4(aPos, 0.0, 1.0); }\n";
        static const char *fs_src =
            "precision mediump float; uniform sampler2D uTex; varying vec2 vUv;\n"
            "void main() { gl_FragColor = texture2D(uTex, vUv); }\n";
        GLuint vs = glCreateShader(GL_VERTEX_SHADER);
        glShaderSource(vs, 1, &vs_src, nullptr); glCompileShader(vs);
        GLuint fs = glCreateShader(GL_FRAGMENT_SHADER);
        glShaderSource(fs, 1, &fs_src, nullptr); glCompileShader(fs);
        prog_ = glCreateProgram();
        glAttachShader(prog_, vs); glAttachShader(prog_, fs); glLinkProgram(prog_);
        glDeleteShader(vs); glDeleteShader(fs);
        GLint ok = 0; glGetProgramiv(prog_, GL_LINK_STATUS, &ok);
        if (!ok) return false;
        a_pos_ = glGetAttribLocation(prog_, "aPos");
        a_uv_  = glGetAttribLocation(prog_, "aUv");
        u_tex_ = glGetUniformLocation(prog_, "uTex");
        glGenTextures(1, &tex_);
        glBindTexture(GL_TEXTURE_2D, tex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels_.data());
        gl_ok_ = true;
        return true;
    }
};

class Dashboard {
public:
    static constexpr int W = 640;
    static constexpr int H = 480;

    std::string title = "Saturn Game";
    std::string save_dir;
    std::string game_id;
    int slot = 0;
    int slot_count = 10;
    int blank_mode = 0; // 0=Always On, 1=10s Idle Off, 2=Always Off
    double last_touch_time = 0.0;
    int disc_idx = 0;
    int disc_total = 1;
    int cheats_active = 0;
    bool paused = false;
    bool fastfwd = false;
    int ff_mode = 0; // 0=off, 1=2x, 2=3x, 3=max
    bool muted = false;
    bool hardcore = false;
    bool light_theme = false;

    int emu_fps = 60;
    int target_fps = 60;
    int vdp1_fps = 0;

    DashAction pressed = ACT_NONE;
    bool finger_down = false;

    DashAction confirm_act = ACT_NONE;
    int confirm_slot = -1;
    double confirm_until = 0.0;
    std::string notice;
    double notice_until = 0.0;

    double start_time = 0.0;
    double last_sys_poll = -10.0;
    std::string clock_str = "--:--";
    int battery_pct = -1;
    bool charging = false;

    static double now_sec() {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        return ts.tv_sec + ts.tv_nsec * 1e-9;
    }

    void init(const std::string &game_title, const std::string &sdir, int discs) {
        title = game_title.empty() ? "Saturn Game" : game_title;
        if (title.size() > 26) title = title.substr(0, 23) + "...";
        save_dir = sdir;
        disc_total = std::max(1, discs);
        disc_idx = 0;
        light_theme = DetectLightTheme();
        start_time = now_sec();
        last_touch_time = start_time;
        dirty_ = true;
        poll_system(start_time);
        const char *cv = getenv("SCUBA_COVER");
        if (cv && *cv) load_cover(cv);
    }

    void load_cover(const char *path) {
        cover_w_ = 0; cover_h_ = 0; cover_px_.clear();
        if (!path || !*path) return;
        int w = 0, h = 0, ch = 0;
        unsigned char *data = stbi_load(path, &w, &h, &ch, 4);
        if (!data || w <= 0 || h <= 0) {
            if (data) stbi_image_free(data);
            return;
        }
        // Fit inside 248 x 128 preserving aspect ratio (nearest/area downsample once)
        const int max_w = 248, max_h = 128;
        float s = std::min((float)max_w / (float)w, (float)max_h / (float)h);
        int dw = std::max(1, (int)(w * s));
        int dh = std::max(1, (int)(h * s));
        cover_w_ = dw; cover_h_ = dh;
        cover_px_.resize((size_t)dw * (size_t)dh);
        for (int y = 0; y < dh; ++y) {
            int sy = std::min(h - 1, (y * h) / dh);
            for (int x = 0; x < dw; ++x) {
                int sx = std::min(w - 1, (x * w) / dw);
                unsigned char *p = data + ((size_t)sy * (size_t)w + (size_t)sx) * 4;
                cover_px_[(size_t)y * (size_t)dw + (size_t)x] = RGBA(p[0], p[1], p[2], p[3]);
            }
        }
        stbi_image_free(data);
        dirty_ = true;
    }

    void mark_dirty() { dirty_ = true; }

    bool slot_exists(int s) const {
        if (save_dir.empty() || game_id.empty()) return false;
        char path[512];
        snprintf(path, sizeof(path), "%s/%s_%d.yss", save_dir.c_str(), game_id.c_str(), s);
        struct stat st;
        return stat(path, &st) == 0;
    }

    void show_notice(const std::string &msg, double dur = 2.4) {
        notice = msg;
        notice_until = now_sec() + dur;
        dirty_ = true;
    }

    void clear_confirm() {
        confirm_act = ACT_NONE;
        confirm_slot = -1;
        confirm_until = 0.0;
        dirty_ = true;
    }

    void poll_system(double now) {
        if (confirm_act != ACT_NONE && now >= confirm_until) clear_confirm();
        if (!notice.empty() && now >= notice_until) { notice.clear(); dirty_ = true; }
        if (now - last_sys_poll < 5.0) return;
        last_sys_poll = now;

        time_t t = time(nullptr);
        struct tm lt{};
        localtime_r(&t, &lt);
        char cb[16];
        strftime(cb, sizeof(cb), "%H:%M", &lt);
        if (clock_str != cb) { clock_str = cb; dirty_ = true; }

        int new_bat = -1;
        bool new_chg = false;
        const char *bats[] = { "battery", "rk817-battery", "rk818-battery", "BAT0" };
        for (const char *b : bats) {
            char cp[128], sp[128];
            snprintf(cp, sizeof(cp), "/sys/class/power_supply/%s/capacity", b);
            FILE *f = fopen(cp, "r");
            if (!f) continue;
            int pct = -1;
            if (fscanf(f, "%d", &pct) == 1 && pct >= 0 && pct <= 100) new_bat = pct;
            fclose(f);
            snprintf(sp, sizeof(sp), "/sys/class/power_supply/%s/status", b);
            f = fopen(sp, "r");
            if (f) {
                char st[64] = {};
                if (fgets(st, sizeof(st), f)) new_chg = (strncmp(st, "Charging", 8) == 0);
                fclose(f);
            }
            if (new_bat >= 0) break;
        }
        if (new_bat != battery_pct || new_chg != charging) {
            battery_pct = new_bat;
            charging = new_chg;
            dirty_ = true;
        }
    }

    DashAction on_touch(bool down, int px, int py) {
        double now = now_sec();
        last_touch_time = now;
        DashAction hit = ACT_NONE;
        for (const auto &c : kDashCells) {
            if (c.contains(px, py)) { hit = c.action; break; }
        }
        if (down) {
            DashAction old = pressed;
            if (!finger_down) pressed = hit;
            else if (hit != pressed) pressed = ACT_NONE;
            finger_down = true;
            if (pressed != old) dirty_ = true;
            return ACT_NONE;
        }
        DashAction act = (finger_down && hit == pressed) ? hit : ACT_NONE;
        finger_down = false;
        pressed = ACT_NONE;
        dirty_ = true;
        if (act == ACT_NONE) return ACT_NONE;

        if (act == ACT_SLOT_PREV) { int sc = std::max(1, slot_count); slot = (slot + sc - 1) % sc; clear_confirm(); return ACT_NONE; }
        if (act == ACT_SLOT_NEXT) { int sc = std::max(1, slot_count); slot = (slot + 1) % sc; clear_confirm(); return ACT_NONE; }
        if (act == ACT_LOAD && hardcore) { show_notice("Hardcore: Load disabled"); return ACT_NONE; }
        if (act == ACT_FASTFWD && hardcore) { show_notice("Hardcore: FFWD disabled"); return ACT_NONE; }
        if (act == ACT_CHEATS && hardcore) { show_notice("Hardcore: Cheats disabled"); return ACT_NONE; }
        if (act == ACT_NEXT_DISC && disc_total <= 1) { show_notice("Single disc game"); return ACT_NONE; }
        if (act == ACT_LOAD) {
            if (!slot_exists(slot)) {
                char b[48]; snprintf(b, sizeof(b), "Slot %d is empty", slot + 1);
                show_notice(b); clear_confirm(); return ACT_NONE;
            }
            if (confirm_act != ACT_LOAD || confirm_slot != slot || now >= confirm_until) {
                confirm_act = ACT_LOAD; confirm_slot = slot; confirm_until = now + 2.4;
                char b[48]; snprintf(b, sizeof(b), "Tap again: Load %d", slot + 1);
                show_notice(b); return ACT_NONE;
            }
            clear_confirm();
            return ACT_LOAD;
        }
        if (act == ACT_SAVE) {
            if (slot_exists(slot)) {
                if (confirm_act != ACT_SAVE || confirm_slot != slot || now >= confirm_until) {
                    confirm_act = ACT_SAVE; confirm_slot = slot; confirm_until = now + 2.4;
                    char b[48]; snprintf(b, sizeof(b), "Tap again: Save %d", slot + 1);
                    show_notice(b); return ACT_NONE;
                }
            }
            clear_confirm();
            return ACT_SAVE;
        }
        clear_confirm();
        return act;
    }

    void draw_gl(int win_w, int win_h, int panel_x, int panel_w = W, int panel_h = H) {
        if (panel_w <= 0) panel_w = W;
        if (panel_h <= 0) panel_h = H;
        double now = now_sec();
        poll_system(now);

        if (blank_mode == 2 || (blank_mode == 1 && (now - last_touch_time) >= 10.0)) {
            GLint prev_fbo = 0, prev_vp[4] = {0,0,win_w,win_h};
            glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_fbo);
            glGetIntegerv(GL_VIEWPORT, prev_vp);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glViewport(panel_x, 0, panel_w, panel_h);
            glEnable(GL_SCISSOR_TEST);
            glScissor(panel_x, 0, panel_w, panel_h);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            glDisable(GL_SCISSOR_TEST);
            glViewport(prev_vp[0], prev_vp[1], prev_vp[2], prev_vp[3]);
            glBindFramebuffer(GL_FRAMEBUFFER, prev_fbo);
            return;
        }

        if (emu_fps != last_fps_ || vdp1_fps != last_vdp1_ || paused != last_paused_ ||
            fastfwd != last_ff_ || ff_mode != last_ff_mode_ || muted != last_mute_ ||
            slot != last_slot_ || hardcore != last_hc_ || disc_idx != last_disc_ ||
            cheats_active != last_cht_ || light_theme != last_theme_) {
            last_fps_ = emu_fps; last_vdp1_ = vdp1_fps; last_paused_ = paused;
            last_ff_ = fastfwd; last_ff_mode_ = ff_mode; last_mute_ = muted;
            last_slot_ = slot; last_hc_ = hardcore; last_disc_ = disc_idx;
            last_cht_ = cheats_active; last_theme_ = light_theme;
            dirty_ = true;
        }

        if (pixels_.empty()) { pixels_.assign(W * H, 0); dirty_ = true; }
        if (!init_gl()) return;

        if (dirty_) {
            render_cpu(now);
            dirty_ = false;
            glBindTexture(GL_TEXTURE_2D, tex_);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, pixels_.data());
        }

        GLint prev_fbo = 0, prev_vp[4] = {0,0,win_w,win_h};
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_fbo);
        glGetIntegerv(GL_VIEWPORT, prev_vp);

        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(panel_x, 0, panel_w, panel_h);
        glEnable(GL_SCISSOR_TEST);
        glScissor(panel_x, 0, panel_w, panel_h);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_STENCIL_TEST);
        glDisable(GL_BLEND);

        glUseProgram(prog_);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex_);
        glUniform1i(u_tex_, 0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);

        static const float kQuad[8] = { -1,-1,  1,-1,  -1,1,  1,1 };
        static const float kUv[8]   = {  0, 1,  1, 1,   0,0,  1,0 };
        glEnableVertexAttribArray(a_pos_);
        glEnableVertexAttribArray(a_uv_);
        glVertexAttribPointer(a_pos_, 2, GL_FLOAT, GL_FALSE, 0, kQuad);
        glVertexAttribPointer(a_uv_,  2, GL_FLOAT, GL_FALSE, 0, kUv);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glDisableVertexAttribArray(a_pos_);
        glDisableVertexAttribArray(a_uv_);

        glDisable(GL_SCISSOR_TEST);
        glViewport(prev_vp[0], prev_vp[1], prev_vp[2], prev_vp[3]);
        glBindFramebuffer(GL_FRAMEBUFFER, prev_fbo);
        YglInvalidateProgramCache();
    }

private:
    std::vector<uint32_t> pixels_;
    std::vector<uint32_t> cover_px_;
    int cover_w_ = 0, cover_h_ = 0;
    bool dirty_ = true;
    int last_fps_ = -1, last_vdp1_ = -1, last_slot_ = -1, last_disc_ = -1, last_ff_mode_ = -1, last_cht_ = -1;
    bool last_paused_ = false, last_ff_ = false, last_mute_ = false, last_hc_ = false, last_theme_ = false;

    GLuint prog_ = 0, tex_ = 0;
    GLint a_pos_ = -1, a_uv_ = -1, u_tex_ = -1;
    bool gl_ok_ = false, gl_tried_ = false;

    bool init_gl() {
        if (gl_ok_) return true;
        if (gl_tried_) return false;
        gl_tried_ = true;

        static const char *vs_src =
            "attribute vec2 aPos; attribute vec2 aUv; varying vec2 vUv;\n"
            "void main() { vUv = aUv; gl_Position = vec4(aPos, 0.0, 1.0); }\n";
        static const char *fs_src =
            "precision mediump float; uniform sampler2D uTex; varying vec2 vUv;\n"
            "void main() { gl_FragColor = texture2D(uTex, vUv); }\n";

        GLuint vs = glCreateShader(GL_VERTEX_SHADER);
        glShaderSource(vs, 1, &vs_src, nullptr); glCompileShader(vs);
        GLuint fs = glCreateShader(GL_FRAGMENT_SHADER);
        glShaderSource(fs, 1, &fs_src, nullptr); glCompileShader(fs);
        prog_ = glCreateProgram();
        glAttachShader(prog_, vs); glAttachShader(prog_, fs); glLinkProgram(prog_);
        glDeleteShader(vs); glDeleteShader(fs);

        GLint linked = 0; glGetProgramiv(prog_, GL_LINK_STATUS, &linked);
        if (!linked) return false;

        a_pos_ = glGetAttribLocation(prog_, "aPos");
        a_uv_  = glGetAttribLocation(prog_, "aUv");
        u_tex_ = glGetUniformLocation(prog_, "uTex");

        glGenTextures(1, &tex_);
        glBindTexture(GL_TEXTURE_2D, tex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels_.data());
        gl_ok_ = true;
        return true;
    }

    void button(int x, int y, int w, int h, const char *label, const char *sub, bool active, bool disabled, const ThemeColors &t) {
        uint32_t bc = (active && !disabled) ? t.accent : t.border;
        uint32_t fc = (active && !disabled) ? t.accent : t.card;
        DrawCard(pixels_.data(), W, H, x, y, w, h, 10, bc, fc, 2);
        uint32_t ink = disabled ? t.dim : (active ? t.accentInk : t.ink);
        uint32_t sink = disabled ? t.dim : (active ? t.accentInk : t.dim);
        if (sub && *sub) {
            TtfFont::instance().draw_centered(pixels_.data(), W, H, x + w / 2, y + h / 2 - 9, label, 18, ink, w - 16);
            TtfFont::instance().draw_centered(pixels_.data(), W, H, x + w / 2, y + h / 2 + 14, sub, 13, sink, w - 16);
        } else {
            TtfFont::instance().draw_centered(pixels_.data(), W, H, x + w / 2, y + h / 2, label, 18, ink, w - 16);
        }
    }

    void render_cpu(double now) {
        ThemeColors t = GetTheme(light_theme);
        TtfFont &f = TtfFont::instance();
        std::fill(pixels_.begin(), pixels_.end(), t.bg);

        // Header bar
        DrawCard(pixels_.data(), W, H, 12, 12, 616, 62, 12, t.border, t.card, 2);
        FillRoundRect(pixels_.data(), W, H, 22, 24, 54, 38, 8, t.accent);
        f.draw_centered(pixels_.data(), W, H, 49, 43, "SAT", 18, t.accentInk);
        f.draw_left(pixels_.data(), W, H, 88, 43, title.c_str(), 19, t.ink, 282);

        int speed_pct = target_fps > 0 ? (emu_fps * 100 / target_fps) : 0;
        char perf[24], vdp[24];
        snprintf(perf, sizeof(perf), "%d%%", speed_pct);
        snprintf(vdp, sizeof(vdp), "VDP1 %d", vdp1_fps);
        f.draw_centered(pixels_.data(), W, H, 424, 33, perf, 19, speed_pct < 95 ? t.warn : t.accent);
        f.draw_centered(pixels_.data(), W, H, 424, 55, vdp, 12, t.dim);
        f.draw_centered(pixels_.data(), W, H, 506, 43, clock_str.c_str(), 18, t.ink);

        DrawCard(pixels_.data(), W, H, 554, 27, 60, 32, 8, t.border, t.cardAlt, 1);
        char bat[16];
        if (battery_pct >= 0) snprintf(bat, sizeof(bat), "%d%%%s", battery_pct, charging ? "+" : "");
        else snprintf(bat, sizeof(bat), "--");
        f.draw_centered(pixels_.data(), W, H, 584, 43, bat, 14, (battery_pct >= 0 && battery_pct <= 15 && !charging) ? t.warn : t.ink);

        // Left action column
        const char *ff_lbl = (ff_mode == 1) ? "FF 2X" : (ff_mode == 2) ? "FF 3X" : (ff_mode == 3) ? "FF MAX" : "FAST FWD";
        const char *ff_sub = (ff_mode > 0) ? "Select+R2" : "Normal";
        button(12,  86, 140, 94, paused ? "RESUME" : "PAUSE", paused ? "Paused" : "Running", paused || pressed == ACT_PAUSE, false, t);
        button(12, 190, 140, 94, ff_lbl, ff_sub, fastfwd || pressed == ACT_FASTFWD, hardcore, t);
        button(12, 294, 140, 94, muted ? "UNMUTE" : "MUTE", muted ? "Silent" : "Audio On", muted || pressed == ACT_MUTE, false, t);

        // Center info card
        DrawCard(pixels_.data(), W, H, 164, 86, 312, 302, 12, t.border, t.card, 2);
        int mins = (int)((now - start_time) / 60.0);
        if (!notice.empty()) {
            FillRoundRect(pixels_.data(), W, H, 180, 102, 280, 36, 8, t.accent);
            f.draw_centered(pixels_.data(), W, H, 320, 120, notice.c_str(), 16, t.accentInk, 268);
        } else {
            char pb[48];
            if (hardcore) snprintf(pb, sizeof(pb), "%d min  |  Hardcore", mins);
            else if (cheats_active > 0) snprintf(pb, sizeof(pb), "%d min  |  %d Cheat%s", mins, cheats_active, cheats_active == 1 ? "" : "s");
            else snprintf(pb, sizeof(pb), "Play time: %d min", mins);
            f.draw_centered(pixels_.data(), W, H, 320, 120, pb, 16, cheats_active > 0 ? t.warn : t.accent);
        }

        if (cover_w_ > 0 && cover_h_ > 0 && !cover_px_.empty()) {
            int ox = 320 - cover_w_ / 2;
            int oy = 216 - cover_h_ / 2;
            DrawCard(pixels_.data(), W, H, ox - 3, oy - 3, cover_w_ + 6, cover_h_ + 6, 8, t.border, t.badgeBg, 2);
            for (int y = 0; y < cover_h_; ++y) {
                int dy = oy + y;
                if (dy < 0 || dy >= H) continue;
                memcpy(pixels_.data() + (size_t)dy * W + ox, cover_px_.data() + (size_t)y * cover_w_, (size_t)cover_w_ * sizeof(uint32_t));
            }
        } else {
            FillRoundRect(pixels_.data(), W, H, 196, 156, 248, 120, 10, t.badgeBg);
            f.draw_centered(pixels_.data(), W, H, 320, 206, "ScubaSaturn", 26, t.ink);
            f.draw_centered(pixels_.data(), W, H, 320, 242, "Panfrost GLES 3.1  |  Zero-Copy", 13, t.dim);
        }

        char db[32];
        snprintf(db, sizeof(db), "Disc %d / %d", disc_idx + 1, disc_total);
        f.draw_centered(pixels_.data(), W, H, 320, 304, db, 17, t.ink);
        button(212, 326, 216, 48, "NEXT DISC", nullptr, pressed == ACT_NEXT_DISC, disc_total <= 1, t);

        // Right save/load column
        bool save_cfm = (confirm_act == ACT_SAVE && confirm_slot == slot && now < confirm_until);
        button(488, 86, 140, 94, save_cfm ? "CONFIRM?" : "SAVE", save_cfm ? "Tap again" : "State", save_cfm || pressed == ACT_SAVE, false, t);

        DrawCard(pixels_.data(), W, H, 488, 190, 140, 94, 10, (pressed == ACT_SLOT_PREV || pressed == ACT_SLOT_NEXT) ? t.accent : t.border, t.card, 2);
        char sb[24]; snprintf(sb, sizeof(sb), "SLOT %d", slot + 1);
        bool occ = slot_exists(slot);
        f.draw_centered(pixels_.data(), W, H, 558, 224, sb, 18, t.ink);
        f.draw_centered(pixels_.data(), W, H, 558, 252, occ ? "Saved" : "Empty", 13, occ ? t.ok : t.dim);
        f.draw_centered(pixels_.data(), W, H, 506, 237, "<", 22, t.accent);
        f.draw_centered(pixels_.data(), W, H, 610, 237, ">", 22, t.accent);

        bool load_cfm = (confirm_act == ACT_LOAD && confirm_slot == slot && now < confirm_until);
        button(488, 294, 140, 94, load_cfm ? "CONFIRM?" : "LOAD", load_cfm ? "Tap again" : "State", load_cfm || pressed == ACT_LOAD, hardcore, t);

        // Bottom bar: MENU | CHEATS | SCREENSHOT
        button( 12, 401, 198, 65, "MENU", nullptr, pressed == ACT_MENU, false, t);
        char chsub[24] = {};
        if (cheats_active > 0) snprintf(chsub, sizeof(chsub), "%d active", cheats_active);
        button(221, 401, 198, 65, "CHEATS", chsub[0] ? chsub : nullptr, pressed == ACT_CHEATS || cheats_active > 0, hardcore, t);
        button(430, 401, 198, 65, "SCREENSHOT", nullptr, pressed == ACT_SCREENSHOT, false, t);
    }
};

} // namespace scuba
