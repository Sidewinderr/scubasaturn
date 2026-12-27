// SPDX-License-Identifier: GPL-2.0-or-later
// ScubaSaturn: crash-proof CPU RGBA8888 multi-view in-game menu with anti-aliased
// Inter TTF typography, rounded cards, Cheats manager, full Settings, live
// Controller Test, and System Info. Replaces NanoVG MenuScreen on Panfrost.
#pragma once

#include <GLES2/gl2.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <string>
#include <vector>
#include "scuba_font.h"

extern "C" void YglInvalidateProgramCache(void);

namespace scuba {

enum MenuView {
    MV_MAIN = 0,
    MV_CHEATS = 1,
    MV_VIDEO = 2,
    MV_AUDIO = 3,
    MV_CONTROLS = 4,
    MV_SYSTEM = 5,
};

enum MenuAction {
    MA_NONE = -1,
    MA_RESUME = 0,
    MA_SAVE_STATE = 1,
    MA_LOAD_STATE = 2,
    MA_RESET = 3,
    MA_QUIT = 4,
    MA_SWAP_SCREENS = 5,
    MA_ASPECT = 6,
    MA_RESOLUTION = 7,
    MA_FRAMESKIP = 8,
    MA_FPS_OVERLAY = 9,
    MA_INTERLACE_HALF = 10,
    MA_THEME = 11,
    MA_CD_VOL = 12,
    MA_SFX_VOL = 13,
    MA_DSP = 14,
    MA_MUTE = 15,
    MA_FF_CYCLE = 16,
    MA_LAYOUT = 17,
    MA_CHEAT_TOGGLE = 18,
    MA_CHEAT_ALL_OFF = 19,
    MA_COMPUTE_SHADER = 20,
    MA_SYS_LANG = 21,
    MA_OPEN_TRAY = 22,
    MA_BIOS_MODE = 23,
    MA_DASH_BLANK = 24,
};

struct CheatEntry {
    int group = -1;
    std::string desc;
    bool enabled = false;
};

class InGameMenu {
public:
    static constexpr int W = 640;
    static constexpr int H = 480;

    bool open = false;
    MenuView view = MV_MAIN;
    int selected = 0;

    // Live state mirrors
    bool light_theme = false;
    bool swapped = false;
    bool hardcore = false;
    int aspect = 0;          // 0=4:3, 1=Stretch
    int resolution = 3;      // 3=Original (native), 1=2x
    bool frame_skip = false;
    bool fps_overlay = false;
    bool interlace_half = false;
    bool compute_shader = true;
    int sys_lang = 0; // 0=English, 1=Deutsch, 2=Francais, 3=Espanol, 4=Italiano, 5=Japanese
    bool use_bios = false;
    int dash_blank = 0; // 0=Always On, 1=10s Idle Off, 2=Always Off
    int cd_vol = 100;
    int sfx_vol = 100;
    bool dsp_on = true;
    bool muted = false;
    int ff_mode = 0;
    int layout_preset = 0;
    int slot = 0;

    // Cheats state
    std::vector<CheatEntry> cheats;
    int cheat_toggle_group = -1;
    bool cheat_auto_saved = false;
    std::string cheat_file_name;

    // System info
    std::string rom_name;
    int disc_total = 1;
    std::string cpu_gov = "unknown";
    std::string gpu_gov = "unknown";

    // Controller test state
    std::string last_btn_name = "Press any button...";
    int last_btn_code = -1;
    bool last_btn_down = false;

    void set_open(bool v, MenuView start_view = MV_MAIN) {
        if (open != v || (v && view != start_view)) {
            open = v;
            view = start_view;
            selected = 0;
            dirty_ = true;
            if (v && start_view == MV_SYSTEM) refresh_governors();
        }
    }

    void mark_dirty() { dirty_ = true; }

    void refresh_governors() {
        auto read_one = [](const char *p) -> std::string {
            FILE *f = fopen(p, "r");
            if (!f) return "n/a";
            char buf[64] = {};
            if (fgets(buf, sizeof(buf), f)) {
                size_t n = strlen(buf);
                while (n > 0 && (buf[n-1] == '\n' || buf[n-1] == '\r')) buf[--n] = 0;
            }
            fclose(f);
            return buf[0] ? buf : "n/a";
        };
        cpu_gov = read_one("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor");
        gpu_gov = read_one("/sys/class/devfreq/fde60000.gpu/governor");
    }

    int item_count() const {
        switch (view) {
            case MV_MAIN:     return 10;
            case MV_CHEATS:   return 1 + (int)cheats.size(); // row 0 = ALL OFF
            case MV_VIDEO:    return 9;
            case MV_AUDIO:    return 7;
            case MV_CONTROLS: return 2; // row 0 = Layout, row 1 = Back
            case MV_SYSTEM:   return 1; // Back
            default:          return 1;
        }
    }

    // Touch handler in menu panel coords (0..640, 0..480)
    int on_touch(bool down, int px, int py) {
        if (!down) return MA_NONE;
        // Header back area (top-right)
        if (py < 60 && px > W - 120) {
            if (view == MV_MAIN) return MA_RESUME;
            view = MV_MAIN; selected = 0; dirty_ = true;
            return MA_NONE;
        }
        int y0 = (view == MV_CHEATS) ? 94 : 68;
        int rh = (view == MV_MAIN) ? 37 : (view == MV_CHEATS) ? 34 : 42;
        int cnt = item_count();
        int max_vis = (view == MV_CHEATS) ? 9 : 10;
        int start = (view == MV_CHEATS) ? std::max(0, selected - 6) : 0;
        if (py >= y0) {
            int vis = (py - y0) / rh;
            int idx = start + vis;
            if (vis >= 0 && vis < max_vis && idx < cnt) {
                selected = idx;
                dirty_ = true;
                return activate_selected(1);
            }
        }
        return MA_NONE;
    }

    int on_button(int ev_code) {
        dirty_ = true;
        int cnt = item_count();
        if (ev_code == 544) { selected = (selected + cnt - 1) % cnt; return MA_NONE; } // UP
        if (ev_code == 545) { selected = (selected + 1) % cnt; return MA_NONE; }       // DOWN
        if (ev_code == 546 || ev_code == 547) { // LEFT / RIGHT
            return activate_selected(ev_code == 547 ? 1 : -1);
        }
        if (ev_code == 304) { // B = Back
            if (view != MV_MAIN) { view = MV_MAIN; selected = 0; return MA_NONE; }
            return MA_RESUME;
        }
        if (ev_code == 305 || ev_code == 315) { // A or Start = Confirm
            return activate_selected(1);
        }
        return MA_NONE;
    }

    int activate_selected(int dir) {
        dirty_ = true;
        if (view == MV_MAIN) {
            switch (selected) {
                case 0: return MA_RESUME;
                case 1: return MA_SAVE_STATE;
                case 2: return MA_LOAD_STATE;
                case 3: return MA_RESET;
                case 4: view = MV_CHEATS;   selected = 0; return MA_NONE;
                case 5: view = MV_VIDEO;    selected = 0; return MA_NONE;
                case 6: view = MV_AUDIO;    selected = 0; return MA_NONE;
                case 7: view = MV_CONTROLS; selected = 0; return MA_NONE;
                case 8: refresh_governors(); view = MV_SYSTEM; selected = 0; return MA_NONE;
                case 9: return MA_QUIT;
                default: return MA_NONE;
            }
        }
        if (view == MV_CHEATS) {
            if (hardcore) return MA_NONE;
            if (selected == 0) return MA_CHEAT_ALL_OFF;
            int ci = selected - 1;
            if (ci >= 0 && ci < (int)cheats.size()) {
                cheat_toggle_group = cheats[ci].group;
                return MA_CHEAT_TOGGLE;
            }
            return MA_NONE;
        }
        if (view == MV_VIDEO) {
            switch (selected) {
                case 0: swapped = !swapped; return MA_SWAP_SCREENS;
                case 1: aspect = (aspect == 0) ? 1 : 0; return MA_ASPECT;
                case 2: resolution = (resolution == 3) ? 1 : 3; return MA_RESOLUTION;
                case 3: frame_skip = !frame_skip; return MA_FRAMESKIP;
                case 4: fps_overlay = !fps_overlay; return MA_FPS_OVERLAY;
                case 5: interlace_half = !interlace_half; return MA_INTERLACE_HALF;
                case 6: compute_shader = !compute_shader; return MA_COMPUTE_SHADER;
                case 7: dash_blank = (dash_blank + dir + 3) % 3; return MA_DASH_BLANK;
                case 8: light_theme = !light_theme; return MA_THEME;
            }
        }
        if (view == MV_AUDIO) {
            switch (selected) {
                case 0: cd_vol = std::max(0, std::min(150, cd_vol + dir * 25)); return MA_CD_VOL;
                case 1: sfx_vol = std::max(0, std::min(150, sfx_vol + dir * 25)); return MA_SFX_VOL;
                case 2: dsp_on = !dsp_on; return MA_DSP;
                case 3: muted = !muted; return MA_MUTE;
                case 4: return MA_FF_CYCLE;
                case 5: sys_lang = (sys_lang + dir + 6) % 6; return MA_SYS_LANG;
                case 6: return MA_OPEN_TRAY;
            }
        }
        if (view == MV_CONTROLS) {
            if (selected == 0) { layout_preset = (layout_preset + 1) % 2; return MA_LAYOUT; }
            view = MV_MAIN; selected = 0; return MA_NONE;
        }
        if (view == MV_SYSTEM) {
            view = MV_MAIN; selected = 0; return MA_NONE;
        }
        return MA_NONE;
    }

    void draw_gl(int win_w, int win_h, int panel_x, int panel_w = W, int panel_h = H) {
        if (panel_w <= 0) panel_w = W;
        if (panel_h <= 0) panel_h = H;
        if (pixels_.empty()) { pixels_.assign(W * H, 0); dirty_ = true; }
        if (!init_gl()) return;

        if (dirty_) {
            render_cpu();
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
    bool dirty_ = true;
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

    void draw_row(int x, int y, int w, int h, const char *label, const char *val, bool sel, bool dim, const ThemeColors &t) {
        TtfFont &f = TtfFont::instance();
        FillRoundRect(pixels_.data(), W, H, x, y, w, h, 8, sel ? t.accent : t.card);
        uint32_t fg = sel ? t.accentInk : (dim ? t.dim : t.ink);
        uint32_t vfg = sel ? t.accentInk : (dim ? t.dim : t.accent);
        f.draw_left(pixels_.data(), W, H, x + 16, y + h / 2, label, 17, fg, val && *val ? w - 180 : w - 32);
        if (val && *val) {
            f.draw_right(pixels_.data(), W, H, x + w - 16, y + h / 2, val, 16, vfg);
        }
    }

    void render_header(const char *badge, const char *title, const ThemeColors &t) {
        TtfFont &f = TtfFont::instance();
        DrawCard(pixels_.data(), W, H, 16, 12, W - 32, 46, 10, t.border, t.card, 2);
        FillRoundRect(pixels_.data(), W, H, 24, 20, 74, 30, 7, t.accent);
        f.draw_centered(pixels_.data(), W, H, 61, 35, badge, 14, t.accentInk);
        f.draw_left(pixels_.data(), W, H, 110, 35, title, 18, t.ink);
        f.draw_right(pixels_.data(), W, H, W - 28, 35, view == MV_MAIN ? "B: Resume" : "B: Back", 14, t.dim);
    }

    void render_cpu() {
        ThemeColors t = GetTheme(light_theme);
        TtfFont &f = TtfFont::instance();
        std::fill(pixels_.begin(), pixels_.end(), t.bg);

        if (view == MV_MAIN) {
            render_header("MENU", "ScubaSaturn", t);
            char sb[24], lb[24], cb[32];
            snprintf(sb, sizeof(sb), "Slot %d", slot + 1);
            snprintf(lb, sizeof(lb), hardcore ? "Blocked" : "Slot %d", slot + 1);
            int en_cnt = 0; for (auto &c : cheats) if (c.enabled) en_cnt++;
            if (hardcore) snprintf(cb, sizeof(cb), "Hardcore");
            else snprintf(cb, sizeof(cb), "%d / %d on", en_cnt, (int)cheats.size());
            const char *labels[10] = {
                "Resume Game", "Save State", "Load State", "Reset Game",
                "Cheats", "Video & Display", "Audio & Core", "Controls & Test",
                "System Info", "Quit to Library"
            };
            const char *vals[10] = { "", sb, lb, "", cb, ">", ">", ">", ">", "" };
            for (int i = 0; i < 10; ++i) {
                bool dim = (hardcore && (i == 2 || i == 4));
                draw_row(20, 68 + i * 37, W - 40, 33, labels[i], vals[i], i == selected, dim, t);
            }
        } else if (view == MV_CHEATS) {
            render_header("CHEATS", cheat_file_name.empty() ? "No .cht loaded" : cheat_file_name.c_str(), t);
            if (hardcore) {
                DrawCard(pixels_.data(), W, H, 20, 68, W - 40, 56, 10, t.warn, t.card, 2);
                f.draw_centered(pixels_.data(), W, H, W / 2, 96, "Cheats are disabled in RetroAchievements Hardcore mode.", 16, t.warn);
            } else {
                // Warning banner
                FillRoundRect(pixels_.data(), W, H, 20, 64, W - 40, 24, 6, t.cardAlt);
                f.draw_centered(pixels_.data(), W, H, W / 2, 76, "Warning: Cheats may crash games. Auto save-state runs on first enable.", 12, t.dim);
                int cnt = 1 + (int)cheats.size();
                int start = std::max(0, selected - 6);
                for (int vis = 0; vis < 9 && (start + vis) < cnt; ++vis) {
                    int idx = start + vis;
                    int ry = 94 + vis * 34;
                    if (idx == 0) {
                        draw_row(20, ry, W - 40, 30, "Turn All Cheats OFF", "", selected == 0, cheats.empty(), t);
                    } else {
                        const CheatEntry &ce = cheats[idx - 1];
                        draw_row(20, ry, W - 40, 30, ce.desc.c_str(), ce.enabled ? "ON" : "OFF", selected == idx, false, t);
                    }
                }
                if (cheats.empty()) {
                    f.draw_centered(pixels_.data(), W, H, W / 2, 230, "No cheats found for this game.", 18, t.ink);
                    f.draw_centered(pixels_.data(), W, H, W / 2, 260, "Use Library > L2 Cheats to fetch from libretro-database", 14, t.dim);
                    f.draw_centered(pixels_.data(), W, H, W / 2, 284, "or place a .cht file in userdata/.yabasanshiro/cheats/", 13, t.dim);
                }
            }
        } else if (view == MV_VIDEO) {
            render_header("VIDEO", "Video & Display", t);
            static const char *kBlank[3] = { "Always On", "10s Idle Off", "Always Off" };
            const char *labels[9] = {
                "Game Screen", "Aspect / Fit", "Internal Resolution",
                "Frame Skip", "FPS / Speed Overlay", "Half-Height BG",
                "Compute Shader", "Companion Screen", "Theme"
            };
            const char *vals[9] = {
                swapped ? "Bottom" : "Top",
                aspect == 0 ? "4:3" : "Stretch",
                resolution == 3 ? "Original" : "2x (restart)",
                frame_skip ? "On" : "Off",
                fps_overlay ? "On" : "Off",
                interlace_half ? "On" : "Off",
                compute_shader ? "On (restart)" : "Off (restart)",
                kBlank[dash_blank % 3],
                light_theme ? "Light" : "Dark",
            };
            for (int i = 0; i < 9; ++i) {
                draw_row(20, 66 + i * 39, W - 40, 35, labels[i], vals[i], i == selected, false, t);
            }
        } else if (view == MV_AUDIO) {
            render_header("AUDIO", "Audio & Core", t);
            char vcd[16], vsfx[16];
            snprintf(vcd, sizeof(vcd), "%d%%", cd_vol);
            snprintf(vsfx, sizeof(vsfx), "%d%%", sfx_vol);
            const char *ff_str = ff_mode == 1 ? "2x" : ff_mode == 2 ? "3x" : ff_mode == 3 ? "Max" : "Off";
            static const char *kLangs[6] = { "English", "Deutsch", "Francais", "Espanol", "Italiano", "Japanese" };
            const char *labels[7] = {
                "CD Music Volume", "SFX Volume", "Sound DSP (Reverb)", "Mute Audio",
                "Fast Forward", "Saturn System Language", "Open CD Tray"
            };
            const char *vals[7] = { vcd, vsfx, dsp_on ? "On" : "Off", muted ? "On" : "Off", ff_str, kLangs[sys_lang % 6], "Eject" };
            for (int i = 0; i < 7; ++i) {
                draw_row(20, 68 + i * 42, W - 40, 37, labels[i], vals[i], i == selected, false, t);
            }
        } else if (view == MV_CONTROLS) {
            render_header("INPUT", "Controls & Live Test", t);
            draw_row(20, 68, W - 40, 38, "Button Layout", layout_preset == 0 ? "RG DS Default" : "Classic Arc", selected == 0, false, t);
            draw_row(20, 112, W - 40, 38, "Back to Menu", "", selected == 1, false, t);

            DrawCard(pixels_.data(), W, H, 20, 168, W - 40, 120, 10, t.border, t.card, 2);
            f.draw_left(pixels_.data(), W, H, 36, 192, "Live Button Test", 16, t.accent);
            char tb[96];
            if (last_btn_code >= 0) snprintf(tb, sizeof(tb), "%s  (evdev %d)  %s", last_btn_name.c_str(), last_btn_code, last_btn_down ? "DOWN" : "UP");
            else snprintf(tb, sizeof(tb), "%s", last_btn_name.c_str());
            f.draw_centered(pixels_.data(), W, H, W / 2, 238, tb, 22, t.ink);

            DrawCard(pixels_.data(), W, H, 20, 304, W - 40, 126, 10, t.border, t.card, 2);
            f.draw_left(pixels_.data(), W, H, 36, 326, "Mapping & Hotkeys", 15, t.accent);
            f.draw_left(pixels_.data(), W, H, 36, 354, layout_preset == 0 ? "Y=A  B=B  A=C  L1=X  X=Y  R1=Z  L2=L  R2=R" : "X=A  Y=B  B=C  L1=X  A=Y  R1=Z  L2=L  R2=R", 14, t.ink);
            f.draw_left(pixels_.data(), W, H, 36, 382, "F: Menu    Select+Start: Quit    Select+R2: Fast Forward", 14, t.dim);
            f.draw_left(pixels_.data(), W, H, 36, 408, "Select+Up/Down: Brightness", 14, t.dim);
        } else if (view == MV_SYSTEM) {
            render_header("SYSTEM", "System Information", t);
            draw_row(20, 68, W - 40, 38, "Back to Menu", "", true, false, t);

            DrawCard(pixels_.data(), W, H, 20, 122, W - 40, 310, 10, t.border, t.card, 2);
            auto info = [&](int y, const char *k, const char *v) {
                f.draw_left(pixels_.data(), W, H, 36, y, k, 15, t.dim);
                f.draw_right(pixels_.data(), W, H, W - 36, y, v, 15, t.ink);
            };
            char db[32]; snprintf(db, sizeof(db), "%d", disc_total);
            info(150, "Version", "ScubaSaturn 0.1.0");
            info(182, "GPU / Driver", "Mali-G52 r1 (Panfrost GLES 3.1)");
            info(214, "CPU Governor", cpu_gov.c_str());
            info(246, "GPU Governor", gpu_gov.c_str());
            info(278, "ROM", rom_name.empty() ? "-" : rom_name.c_str());
            info(310, "Discs in set", db);
            info(342, "ROMs path", "/data/roms/saturn");
            info(374, "Userdata path", "/data/banana/scubasaturn/userdata");
            info(406, "License", "GPL-2.0-or-later");
        }

        // Footer
        f.draw_left(pixels_.data(), W, H, 24, H - 18, "A: Select / Toggle   L/R: Adjust   Touch supported", 12, t.dim);
        f.draw_right(pixels_.data(), W, H, W - 24, H - 18, "Select+Start: Quit", 12, t.dim);
    }
};

} // namespace scuba
