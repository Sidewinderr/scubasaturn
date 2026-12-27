// SPDX-License-Identifier: GPL-2.0-or-later
// ScubaSaturn: crash-proof CPU RGBA8888 in-game menu (replaces NanoVG MenuScreen
// on Panfrost Mesa 25.0.7 where NanoVG segfaults / renders black).
// Supports both physical buttons (D-pad / A / B / F) and direct touch.
#pragma once

#include <GLES2/gl2.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <string>
#include <vector>
#include "scuba_dashboard.h"

namespace scuba {

enum MenuItemId {
    MI_RESUME = 0,
    MI_SAVE_STATE,
    MI_LOAD_STATE,
    MI_RESET,
    MI_SWAP_SCREENS,
    MI_THEME,
    MI_CD_VOL,
    MI_SFX_VOL,
    MI_DSP,
    MI_INTERLACE_HALF,
    MI_QUIT,
    MI_COUNT
};

class InGameMenu {
public:
    static constexpr int W = 640;
    static constexpr int H = 480;

    bool open = false;
    int selected = 0;
    bool light_theme = false;
    bool swapped = false;
    bool hardcore = false;
    int cd_vol = 100;
    int sfx_vol = 100;
    bool dsp_on = true;
    bool interlace_half = false;
    int slot = 0;

    void set_open(bool v) {
        if (open != v) {
            open = v;
            selected = 0;
            dirty_ = true;
        }
    }

    // Returns MenuItemId action when activated, or -1 if none.
    int on_button(int ev_code) {
        dirty_ = true;
        if (ev_code == 544) { selected = (selected + MI_COUNT - 1) % MI_COUNT; return -1; } // UP
        if (ev_code == 545) { selected = (selected + 1) % MI_COUNT; return -1; }            // DOWN
        if (ev_code == 546 || ev_code == 547) { // LEFT / RIGHT adjust values
            int dir = (ev_code == 547) ? 1 : -1;
            if (selected == MI_CD_VOL)  { cd_vol = std::max(0, std::min(150, cd_vol + dir * 25)); return MI_CD_VOL; }
            if (selected == MI_SFX_VOL) { sfx_vol = std::max(0, std::min(150, sfx_vol + dir * 25)); return MI_SFX_VOL; }
            if (selected == MI_DSP)     { dsp_on = !dsp_on; return MI_DSP; }
            if (selected == MI_INTERLACE_HALF) { interlace_half = !interlace_half; return MI_INTERLACE_HALF; }
            if (selected == MI_THEME)   { light_theme = !light_theme; return MI_THEME; }
            if (selected == MI_SWAP_SCREENS) { swapped = !swapped; return MI_SWAP_SCREENS; }
            return -1;
        }
        if (ev_code == 304) { return MI_RESUME; } // B = back
        if (ev_code == 305 || ev_code == 315) {   // A or Start = confirm/toggle
            if (selected == MI_CD_VOL)  { cd_vol = (cd_vol + 25) % 175; return MI_CD_VOL; }
            if (selected == MI_SFX_VOL) { sfx_vol = (sfx_vol + 25) % 175; return MI_SFX_VOL; }
            if (selected == MI_DSP)     { dsp_on = !dsp_on; return MI_DSP; }
            if (selected == MI_INTERLACE_HALF) { interlace_half = !interlace_half; return MI_INTERLACE_HALF; }
            if (selected == MI_THEME)   { light_theme = !light_theme; return MI_THEME; }
            if (selected == MI_SWAP_SCREENS) { swapped = !swapped; return MI_SWAP_SCREENS; }
            return selected;
        }
        return -1;
    }

    void draw_gl(int win_w, int win_h, int panel_x) {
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
        for (int j = y0; j < y1; ++j)
            std::fill_n(pixels_.data() + j * W + x0, x1 - x0, c);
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

    void text_right(int rx, int cy, const char *s, int scale, uint32_t col) {
        int n = (int)strlen(s);
        int tw = (n * 6 - 1) * scale;
        text_left(rx - tw, cy, s, scale, col);
    }

    void render_cpu() {
        ThemeColors t = GetTheme(light_theme);
        std::fill(pixels_.begin(), pixels_.end(), t.bg);

        // Header
        fill_rect(16, 12, W - 32, 46, t.card);
        fill_rect(22, 19, 64, 32, t.accent);
        text_left(30, 35, "MENU", 2, t.accentInk);
        text_right(W - 28, 35, "A:OK  B:BACK  L/R:ADJ", 1, t.dim);

        char val_cd[16], val_sfx[16], val_slot_s[24], val_slot_l[24];
        snprintf(val_cd, sizeof(val_cd), "%d%%", cd_vol);
        snprintf(val_sfx, sizeof(val_sfx), "%d%%", sfx_vol);
        snprintf(val_slot_s, sizeof(val_slot_s), "SLOT %d", slot + 1);
        snprintf(val_slot_l, sizeof(val_slot_l), hardcore ? "BLOCKED" : val_slot_s);

        const char *labels[MI_COUNT] = {
            "RESUME GAME",
            "SAVE STATE",
            "LOAD STATE",
            "RESET GAME",
            "GAME SCREEN",
            "THEME",
            "CD MUSIC VOLUME",
            "SFX VOLUME",
            "SOUND DSP (REVERB)",
            "HALF-HEIGHT BG",
            "QUIT TO LIBRARY",
        };
        const char *values[MI_COUNT] = {
            "",
            val_slot_s,
            val_slot_l,
            "",
            swapped ? "BOTTOM" : "TOP",
            light_theme ? "LIGHT" : "DARK",
            val_cd,
            val_sfx,
            dsp_on ? "ON" : "OFF",
            interlace_half ? "ON" : "OFF",
            "",
        };

        int y0 = 68, rh = 34;
        for (int i = 0; i < MI_COUNT; ++i) {
            bool sel = (i == selected);
            int ry = y0 + i * rh;
            fill_rect(20, ry, W - 40, rh - 4, sel ? t.accent : t.card);
            uint32_t fg = sel ? t.accentInk : t.ink;
            uint32_t vfg = sel ? t.accentInk : t.accent;
            if (i == MI_LOAD_STATE && hardcore && !sel) fg = t.dim;
            text_left(38, ry + (rh - 4) / 2, labels[i], 2, fg);
            if (values[i][0]) text_right(W - 38, ry + (rh - 4) / 2, values[i], 2, vfg);
        }

        // Footer hint
        text_left(24, H - 18, "QUIT COMBO: SELECT + START", 1, t.dim);
        text_right(W - 24, H - 18, "BRIGHTNESS: SELECT + UP/DOWN", 1, t.dim);
    }
};

} // namespace scuba
