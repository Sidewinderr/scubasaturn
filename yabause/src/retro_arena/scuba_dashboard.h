// SPDX-License-Identifier: GPL-2.0-or-later
// ScubaSaturn: crash-proof 640x480 in-game touch dashboard.
// Renders into a CPU RGBA8888 buffer only when state changes, uploads to a single
// GLES2 texture, and blits onto the companion 640x480 panel using an isolated
// shader program so ygles.c / NanoVG state is never corrupted.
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
    ACT_SCREENSHOT = 9,
    ACT_NEXT_DISC = 10,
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
    { 12, 401, 302, 65, ACT_MENU },
    {326, 401, 302, 65, ACT_SCREENSHOT },
};

static inline uint32_t RGBA(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) | ((uint32_t)a << 24);
}

struct ThemeColors {
    uint32_t bg, card, border, ink, dim, accent, accentInk, warn, badgeBg;
};

static ThemeColors GetTheme(bool light) {
    if (light) {
        return {
            RGBA(238, 234, 224), RGBA(255, 252, 246), RGBA(200, 194, 182),
            RGBA(32, 30, 39),    RGBA(108, 102, 110), RGBA(210, 138, 0),
            RGBA(255, 255, 255), RGBA(205, 62, 62),   RGBA(224, 218, 204),
        };
    }
    return {
        RGBA(20, 20, 26),    RGBA(33, 33, 42),    RGBA(68, 64, 78),
        RGBA(244, 240, 231), RGBA(154, 150, 164), RGBA(245, 184, 40),
        RGBA(23, 23, 28),    RGBA(240, 82, 85),   RGBA(48, 46, 58),
    };
}

static bool DetectLightTheme() {
    const char *env = getenv("SCUBA_THEME");
    if (env) {
        if (strcmp(env, "light") == 0) return true;
        if (strcmp(env, "dark") == 0) return false;
    }
    FILE *f = fopen("/data/banana/settings.conf", "r");
    if (!f) return false;
    char line[256];
    bool light = false;
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, "theme=light") || strstr(line, "theme = light")) light = true;
    }
    fclose(f);
    return light;
}

// Compact 5x7 ASCII bitmap font (uppercase + digits + basic symbols).
static const uint8_t *Glyph5x7(char c) {
    static const uint8_t kBlank[5] = {0,0,0,0,0};
    c = (char)toupper((unsigned char)c);
    switch (c) {
        case 'A': { static const uint8_t g[5]={0x7E,0x11,0x11,0x11,0x7E}; return g; }
        case 'B': { static const uint8_t g[5]={0x7F,0x49,0x49,0x49,0x36}; return g; }
        case 'C': { static const uint8_t g[5]={0x3E,0x41,0x41,0x41,0x22}; return g; }
        case 'D': { static const uint8_t g[5]={0x7F,0x41,0x41,0x22,0x1C}; return g; }
        case 'E': { static const uint8_t g[5]={0x7F,0x49,0x49,0x49,0x41}; return g; }
        case 'F': { static const uint8_t g[5]={0x7F,0x09,0x09,0x09,0x01}; return g; }
        case 'G': { static const uint8_t g[5]={0x3E,0x41,0x49,0x49,0x7A}; return g; }
        case 'H': { static const uint8_t g[5]={0x7F,0x08,0x08,0x08,0x7F}; return g; }
        case 'I': { static const uint8_t g[5]={0x00,0x41,0x7F,0x41,0x00}; return g; }
        case 'J': { static const uint8_t g[5]={0x20,0x40,0x41,0x3F,0x01}; return g; }
        case 'K': { static const uint8_t g[5]={0x7F,0x08,0x14,0x22,0x41}; return g; }
        case 'L': { static const uint8_t g[5]={0x7F,0x40,0x40,0x40,0x40}; return g; }
        case 'M': { static const uint8_t g[5]={0x7F,0x02,0x0C,0x02,0x7F}; return g; }
        case 'N': { static const uint8_t g[5]={0x7F,0x04,0x08,0x10,0x7F}; return g; }
        case 'O': { static const uint8_t g[5]={0x3E,0x41,0x41,0x41,0x3E}; return g; }
        case 'P': { static const uint8_t g[5]={0x7F,0x09,0x09,0x09,0x06}; return g; }
        case 'Q': { static const uint8_t g[5]={0x3E,0x41,0x51,0x21,0x5E}; return g; }
        case 'R': { static const uint8_t g[5]={0x7F,0x09,0x19,0x29,0x46}; return g; }
        case 'S': { static const uint8_t g[5]={0x46,0x49,0x49,0x49,0x31}; return g; }
        case 'T': { static const uint8_t g[5]={0x01,0x01,0x7F,0x01,0x01}; return g; }
        case 'U': { static const uint8_t g[5]={0x3F,0x40,0x40,0x40,0x3F}; return g; }
        case 'V': { static const uint8_t g[5]={0x1F,0x20,0x40,0x20,0x1F}; return g; }
        case 'W': { static const uint8_t g[5]={0x3F,0x40,0x38,0x40,0x3F}; return g; }
        case 'X': { static const uint8_t g[5]={0x63,0x14,0x08,0x14,0x63}; return g; }
        case 'Y': { static const uint8_t g[5]={0x07,0x08,0x70,0x08,0x07}; return g; }
        case 'Z': { static const uint8_t g[5]={0x61,0x51,0x49,0x45,0x43}; return g; }
        case '0': { static const uint8_t g[5]={0x3E,0x51,0x49,0x45,0x3E}; return g; }
        case '1': { static const uint8_t g[5]={0x00,0x42,0x7F,0x40,0x00}; return g; }
        case '2': { static const uint8_t g[5]={0x42,0x61,0x51,0x49,0x46}; return g; }
        case '3': { static const uint8_t g[5]={0x21,0x41,0x45,0x4B,0x31}; return g; }
        case '4': { static const uint8_t g[5]={0x18,0x14,0x12,0x7F,0x10}; return g; }
        case '5': { static const uint8_t g[5]={0x27,0x45,0x45,0x45,0x39}; return g; }
        case '6': { static const uint8_t g[5]={0x3C,0x4A,0x49,0x49,0x30}; return g; }
        case '7': { static const uint8_t g[5]={0x01,0x71,0x09,0x05,0x03}; return g; }
        case '8': { static const uint8_t g[5]={0x36,0x49,0x49,0x49,0x36}; return g; }
        case '9': { static const uint8_t g[5]={0x06,0x49,0x49,0x29,0x1E}; return g; }
        case ':': { static const uint8_t g[5]={0x00,0x36,0x36,0x00,0x00}; return g; }
        case '.': { static const uint8_t g[5]={0x00,0x60,0x60,0x00,0x00}; return g; }
        case '-': { static const uint8_t g[5]={0x08,0x08,0x08,0x08,0x08}; return g; }
        case '+': { static const uint8_t g[5]={0x08,0x08,0x3E,0x08,0x08}; return g; }
        case '/': { static const uint8_t g[5]={0x20,0x10,0x08,0x04,0x02}; return g; }
        case '%': { static const uint8_t g[5]={0x23,0x13,0x08,0x64,0x62}; return g; }
        case '<': { static const uint8_t g[5]={0x08,0x14,0x22,0x41,0x00}; return g; }
        case '>': { static const uint8_t g[5]={0x00,0x41,0x22,0x14,0x08}; return g; }
        case '|': { static const uint8_t g[5]={0x00,0x00,0x7F,0x00,0x00}; return g; }
        case '(': { static const uint8_t g[5]={0x00,0x1C,0x22,0x41,0x00}; return g; }
        case ')': { static const uint8_t g[5]={0x00,0x41,0x22,0x1C,0x00}; return g; }
        default:  return kBlank;
    }
}

class Dashboard {
public:
    static constexpr int W = 640;
    static constexpr int H = 480;

    std::string title = "SATURN GAME";
    std::string save_dir;
    std::string game_id;
    int slot = 0;            // 0..9 -> SLOT 1..10
    int disc_idx = 0;
    int disc_total = 1;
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
        title = game_title.empty() ? "SATURN GAME" : game_title;
        if (title.size() > 20) title = title.substr(0, 17) + "...";
        save_dir = sdir;
        disc_total = std::max(1, discs);
        disc_idx = 0;
        light_theme = DetectLightTheme();
        start_time = now_sec();
        dirty_ = true;
        poll_system(start_time);
    }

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

        if (act == ACT_SLOT_PREV) { slot = (slot + 9) % 10; clear_confirm(); return ACT_NONE; }
        if (act == ACT_SLOT_NEXT) { slot = (slot + 1) % 10; clear_confirm(); return ACT_NONE; }
        if (act == ACT_LOAD && hardcore) { show_notice("HARDCORE: NO LOAD"); return ACT_NONE; }
        if (act == ACT_FASTFWD && hardcore) { show_notice("HARDCORE: NO FFWD"); return ACT_NONE; }
        if (act == ACT_NEXT_DISC && disc_total <= 1) { show_notice("SINGLE DISC GAME"); return ACT_NONE; }
        if (act == ACT_LOAD) {
            if (!slot_exists(slot)) {
                char b[48]; snprintf(b, sizeof(b), "SLOT %d EMPTY", slot + 1);
                show_notice(b); clear_confirm(); return ACT_NONE;
            }
            if (confirm_act != ACT_LOAD || confirm_slot != slot || now >= confirm_until) {
                confirm_act = ACT_LOAD; confirm_slot = slot; confirm_until = now + 2.4;
                char b[48]; snprintf(b, sizeof(b), "TAP AGAIN: LOAD %d", slot + 1);
                show_notice(b); return ACT_NONE;
            }
            clear_confirm();
            return ACT_LOAD;
        }
        if (act == ACT_SAVE) {
            if (slot_exists(slot)) {
                if (confirm_act != ACT_SAVE || confirm_slot != slot || now >= confirm_until) {
                    confirm_act = ACT_SAVE; confirm_slot = slot; confirm_until = now + 2.4;
                    char b[48]; snprintf(b, sizeof(b), "TAP AGAIN: SAVE %d", slot + 1);
                    show_notice(b); return ACT_NONE;
                }
            }
            clear_confirm();
            return ACT_SAVE;
        }
        clear_confirm();
        return act;
    }

    void draw_gl(int win_w, int win_h, int panel_x) {
        double now = now_sec();
        poll_system(now);

        if (emu_fps != last_fps_ || vdp1_fps != last_vdp1_ || paused != last_paused_ ||
            fastfwd != last_ff_ || ff_mode != last_ff_mode_ || muted != last_mute_ || slot != last_slot_ ||
            hardcore != last_hc_ || disc_idx != last_disc_) {
            last_fps_ = emu_fps; last_vdp1_ = vdp1_fps; last_paused_ = paused;
            last_ff_ = fastfwd; last_ff_mode_ = ff_mode; last_mute_ = muted; last_slot_ = slot;
            last_hc_ = hardcore; last_disc_ = disc_idx;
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

        // Save minimal GL state
        GLint prev_fbo = 0, prev_vp[4] = {0,0,win_w,win_h};
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_fbo);
        glGetIntegerv(GL_VIEWPORT, prev_vp);

        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(panel_x, 0, W, H);
        glEnable(GL_SCISSOR_TEST);
        glScissor(panel_x, 0, W, H);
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
    int last_fps_ = -1, last_vdp1_ = -1, last_slot_ = -1, last_disc_ = -1, last_ff_mode_ = -1;
    bool last_paused_ = false, last_ff_ = false, last_mute_ = false, last_hc_ = false;

    GLuint prog_ = 0, tex_ = 0;
    GLint a_pos_ = -1, a_uv_ = -1, u_tex_ = -1;
    bool gl_ok_ = false, gl_tried_ = false;

    bool init_gl() {
        if (gl_ok_) return true;
        if (gl_tried_) return false;
        gl_tried_ = true;

        static const char *vs_src =
            "attribute vec2 aPos;\n"
            "attribute vec2 aUv;\n"
            "varying vec2 vUv;\n"
            "void main() { vUv = aUv; gl_Position = vec4(aPos, 0.0, 1.0); }\n";
        static const char *fs_src =
            "precision mediump float;\n"
            "uniform sampler2D uTex;\n"
            "varying vec2 vUv;\n"
            "void main() { gl_FragColor = texture2D(uTex, vUv); }\n";

        GLuint vs = glCreateShader(GL_VERTEX_SHADER);
        glShaderSource(vs, 1, &vs_src, nullptr);
        glCompileShader(vs);
        GLuint fs = glCreateShader(GL_FRAGMENT_SHADER);
        glShaderSource(fs, 1, &fs_src, nullptr);
        glCompileShader(fs);
        prog_ = glCreateProgram();
        glAttachShader(prog_, vs);
        glAttachShader(prog_, fs);
        glLinkProgram(prog_);
        glDeleteShader(vs);
        glDeleteShader(fs);

        GLint linked = 0;
        glGetProgramiv(prog_, GL_LINK_STATUS, &linked);
        if (!linked) return false;

        a_pos_ = glGetAttribLocation(prog_, "aPos");
        a_uv_  = glGetAttribLocation(prog_, "aUv");
        u_tex_ = glGetUniformLocation(prog_, "uTex");

        glGenTextures(1, &tex_);
        glBindTexture(GL_TEXTURE_2D, tex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels_.data());
        gl_ok_ = true;
        return true;
    }

    void fill_rect(int x, int y, int w, int h, uint32_t c) {
        int x0 = std::max(0, x), y0 = std::max(0, y);
        int x1 = std::min(W, x + w), y1 = std::min(H, y + h);
        for (int j = y0; j < y1; ++j) {
            std::fill_n(pixels_.data() + j * W + x0, x1 - x0, c);
        }
    }

    void card(int x, int y, int w, int h, const ThemeColors &t, bool active) {
        uint32_t bc = active ? t.accent : t.border;
        uint32_t fc = active ? t.accent : t.card;
        fill_rect(x, y, w, h, bc);
        fill_rect(x + 2, y + 2, w - 4, h - 4, fc);
    }

    void text_centered(int cx, int cy, const char *s, int scale, uint32_t col) {
        int n = (int)strlen(s);
        if (n <= 0) return;
        int tw = (n * 6 - 1) * scale;
        int th = 7 * scale;
        int x = cx - tw / 2;
        int y = cy - th / 2;
        for (int i = 0; i < n; ++i) {
            const uint8_t *g = Glyph5x7(s[i]);
            for (int gx = 0; gx < 5; ++gx)
                for (int gy = 0; gy < 7; ++gy)
                    if (g[gx] & (1 << gy)) fill_rect(x + gx * scale, y + gy * scale, scale, scale, col);
            x += 6 * scale;
        }
    }

    void text_left(int x, int cy, const char *s, int scale, uint32_t col) {
        int y = cy - (7 * scale) / 2;
        for (int i = 0; s[i]; ++i) {
            const uint8_t *g = Glyph5x7(s[i]);
            for (int gx = 0; gx < 5; ++gx)
                for (int gy = 0; gy < 7; ++gy)
                    if (g[gx] & (1 << gy)) fill_rect(x + gx * scale, y + gy * scale, scale, scale, col);
            x += 6 * scale;
        }
    }

    void button(int x, int y, int w, int h, const char *label, bool active, bool disabled, const ThemeColors &t) {
        card(x, y, w, h, t, active && !disabled);
        uint32_t ink = disabled ? t.dim : (active ? t.accentInk : t.ink);
        text_centered(x + w / 2, y + h / 2, label, 2, ink);
    }

    void render_cpu(double now) {
        ThemeColors t = GetTheme(light_theme);
        std::fill(pixels_.begin(), pixels_.end(), t.bg);

        // Header
        card(12, 12, 616, 62, t, false);
        fill_rect(22, 24, 58, 38, t.accent);
        text_centered(51, 43, "SAT", 2, t.accentInk);
        text_left(92, 43, title.c_str(), 2, t.ink);

        int speed_pct = target_fps > 0 ? (emu_fps * 100 / target_fps) : 0;
        char perf[24], vdp[24];
        snprintf(perf, sizeof(perf), "%d%%", speed_pct);
        snprintf(vdp, sizeof(vdp), "VDP1 %d", vdp1_fps);
        text_centered(424, 33, perf, 2, speed_pct < 95 ? t.warn : t.accent);
        text_centered(424, 55, vdp, 1, t.dim);
        text_centered(506, 43, clock_str.c_str(), 2, t.ink);

        card(554, 28, 60, 30, t, false);
        char bat[16];
        if (battery_pct >= 0) snprintf(bat, sizeof(bat), "%d%%%s", battery_pct, charging ? "+" : "");
        else snprintf(bat, sizeof(bat), "--");
        text_centered(584, 43, bat, 1, (battery_pct >= 0 && battery_pct <= 15 && !charging) ? t.warn : t.ink);

        // Left buttons
        const char *ff_lbl = (ff_mode == 1) ? "FF 2X" : (ff_mode == 2) ? "FF 3X" : (ff_mode == 3) ? "FF MAX" : "FAST FWD";
        button(12,  86, 140, 94, paused ? "RESUME" : "PAUSE", paused || pressed == ACT_PAUSE, false, t);
        button(12, 190, 140, 94, ff_lbl, fastfwd || pressed == ACT_FASTFWD, hardcore, t);
        button(12, 294, 140, 94, muted ? "UNMUTE" : "MUTE", muted || pressed == ACT_MUTE, false, t);

        // Center card
        card(164, 86, 312, 302, t, false);
        int mins = (int)((now - start_time) / 60.0);
        if (!notice.empty()) {
            fill_rect(180, 102, 280, 36, t.accent);
            text_centered(320, 120, notice.c_str(), 2, t.accentInk);
        } else {
            char pb[48];
            if (hardcore) snprintf(pb, sizeof(pb), "%d MIN | HARDCORE", mins);
            else snprintf(pb, sizeof(pb), "PLAY TIME: %d MIN", mins);
            text_centered(320, 120, pb, 2, t.accent);
        }
        fill_rect(198, 158, 244, 118, t.badgeBg);
        text_centered(320, 206, "SCUBASATURN", 3, t.ink);
        text_centered(320, 244, "PANFROST ZERO-COPY", 1, t.dim);

        char db[32];
        snprintf(db, sizeof(db), "DISC %d / %d", disc_idx + 1, disc_total);
        text_centered(320, 304, db, 2, t.ink);
        button(212, 326, 216, 48, "NEXT DISC", pressed == ACT_NEXT_DISC, disc_total <= 1, t);

        // Right buttons
        bool save_cfm = (confirm_act == ACT_SAVE && confirm_slot == slot && now < confirm_until);
        button(488, 86, 140, 94, save_cfm ? "TAP AGAIN" : "SAVE", save_cfm || pressed == ACT_SAVE, false, t);

        card(488, 190, 140, 94, t, pressed == ACT_SLOT_PREV || pressed == ACT_SLOT_NEXT);
        char sb[24]; snprintf(sb, sizeof(sb), "SLOT %d", slot + 1);
        bool occ = slot_exists(slot);
        text_centered(558, 224, sb, 2, t.ink);
        text_centered(558, 254, occ ? "SAVED" : "EMPTY", 1, occ ? t.accent : t.dim);
        text_centered(506, 237, "<", 2, t.accent);
        text_centered(610, 237, ">", 2, t.accent);

        bool load_cfm = (confirm_act == ACT_LOAD && confirm_slot == slot && now < confirm_until);
        button(488, 294, 140, 94, load_cfm ? "TAP AGAIN" : "LOAD", load_cfm || pressed == ACT_LOAD, hardcore, t);

        // Bottom row
        button(12,  401, 302, 65, "MENU", pressed == ACT_MENU, false, t);
        button(326, 401, 302, 65, "SCREENSHOT", pressed == ACT_SCREENSHOT, false, t);
    }
};

} // namespace scuba
