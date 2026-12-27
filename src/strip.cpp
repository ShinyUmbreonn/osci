#include "strip.h"
#include "crt.h"
#include "gl.h"
#include <algorithm>
#include <cairo.h>
#include <cmath>

static constexpr float SeekAt = 154, VolumeW = 56;

static const char* kFs = R"(#version 410 core
in vec2 uv; out vec4 o; uniform sampler2D t;
void main(){ o = vec4(texture(t, vec2(uv.x,1.-uv.y)).rgb,1); }
)";

static std::string clockText(double t) {
    const int s = int(t);
    char c[32];
    if (s >= 3600) snprintf(c, sizeof c, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    else snprintf(c, sizeof c, "%d:%02d", s / 60, s % 60);
    return c;
}

Strip::Part Strip::at(float x, float y) const {
    if (!h_ || y < 0 || y >= float(h_) || x < 0 || x >= float(w_)) return None;
    x /= unit();
    if (x < 10) return None;
    if (x < 38) return Back;
    if (x < 70) return Toggle;
    if (x < 98) return Next;
    if (x >= SeekAt - 6 && x <= seekEnd() + 6) return Seek;
    if (x >= volumeAt() - 6) return Volume;
    if (x >= volumeAt() - 30) return Mute;
    return None;
}

void Strip::press(float x, float y) {
    held_ = at(x, y);
    if (held_ == Back) back();
    else if (held_ == Toggle) toggle();
    else if (held_ == Next) next();
    else if (held_ == Mute) {
        if (*volume > 0) loud_ = *volume, *volume = 0;
        else *volume = loud_;
    } else drag(x);
}
void Strip::drag(float x) {
    x /= unit();
    if (held_ == Seek) seek(std::clamp((x - SeekAt) / std::max(1.f, seekEnd() - SeekAt), 0.f, 1.f));
    else if (held_ == Volume) *volume = std::clamp((x - volumeAt()) / VolumeW, 0.f, 1.f);
}
void Strip::wheel(float d) { *volume = std::clamp(*volume + d * .05f, 0.f, 1.f); }

void Strip::draw(const Panel& panel, int fbo, int w, int h, const State& s) {
    if (!prog_) {
        prog_ = buildProgram(kFullscreenVs, kFs);
        glGenVertexArrays(1, &vao_);
        glGenTextures(1, &tex_);
    }
    w_ = w; h_ = h;
    const double part = s.length > 0 ? std::clamp(s.at / s.length, 0., 1.) : 0;
    const std::string now = clockText(s.at), all = clockText(s.length);
    // Paint again only when something visible changed.
    std::string key = now + all + ' ' + std::to_string(w) + ' ' + std::to_string(h) + ' ' + std::to_string(int(part * w)) + ' ' +
                      std::to_string(*volume) + (s.playing ? 'p' : '-') + char('0' + hot_) + char('0' + held_) + panel.look();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_);
    if (key != seen_) {
        seen_ = key;
        cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
        cairo_t* c = cairo_create(surface);
        cairo_scale(c, unit(), unit());
        auto use = [&](Panel::Tone t) { const double* k = panel.tone(t); cairo_set_source_rgb(c, k[0], k[1], k[2]); };
        auto ink = [&](Part p) { use(hot_ == p || held_ == p ? Panel::Accent : Panel::Ink); };
        auto triangle = [&](double x, double y, double dx, double dy) {  // pointing along dx
            cairo_move_to(c, x, y - dy);
            cairo_line_to(c, x + dx, y);
            cairo_line_to(c, x, y + dy);
            cairo_close_path(c);
            cairo_fill(c);
        };
        auto bar = [&](double x0, double x1, double v, bool hot) {
            cairo_set_line_cap(c, CAIRO_LINE_CAP_ROUND);
            cairo_set_line_width(c, 4);
            use(Panel::Key);
            cairo_move_to(c, x0, 19); cairo_line_to(c, x1, 19); cairo_stroke(c);
            const double x = x0 + (x1 - x0) * v;
            use(Panel::Accent);
            if (v > 0) cairo_move_to(c, x0, 19), cairo_line_to(c, x, 19), cairo_stroke(c);
            cairo_arc(c, x, 19, hot ? 6 : 4.5, 0, 2 * M_PI);
            cairo_fill(c);
        };
        use(Panel::Back);
        cairo_paint(c);

        ink(Back);
        cairo_rectangle(c, 18, 13, 2.2, 12); cairo_fill(c);
        triangle(31, 19, -10, 6);
        ink(Next);
        cairo_rectangle(c, 88, 13, 2.2, 12); cairo_fill(c);
        triangle(77, 19, 10, 6);
        use(hot_ == Toggle ? Panel::KeyHot : Panel::Key);
        cairo_arc(c, 54, 19, 13, 0, 2 * M_PI); cairo_fill(c);
        ink(Toggle);
        if (s.playing) cairo_rectangle(c, 49.2, 13.5, 3.2, 11), cairo_rectangle(c, 55.6, 13.5, 3.2, 11), cairo_fill(c);
        else triangle(50.5, 19, 10, 6.2);

        use(Panel::Ink);
        panel.text(c, now, SeekAt - 12, 22.6, 10.5, 1, false, 40);
        use(Panel::Dim);
        panel.text(c, all, seekEnd() + 12, 22.6, 10.5, 0, false, 36);
        bar(SeekAt, seekEnd(), part, hot_ == Seek || held_ == Seek);

        const double x = volumeAt() - 26;  // the loudspeaker
        ink(Mute);
        cairo_move_to(c, x, 16.5); cairo_line_to(c, x + 3, 16.5); cairo_line_to(c, x + 7.5, 12.5);
        cairo_line_to(c, x + 7.5, 25.5); cairo_line_to(c, x + 3, 21.5); cairo_line_to(c, x, 21.5);
        cairo_close_path(c); cairo_fill(c);
        cairo_set_line_width(c, 1.4);
        if (*volume <= 0) {
            cairo_move_to(c, x + 10.5, 16.5); cairo_line_to(c, x + 15.5, 21.5);
            cairo_move_to(c, x + 15.5, 16.5); cairo_line_to(c, x + 10.5, 21.5);
        } else {
            cairo_arc(c, x + 8, 19, 3.5, -.9, .9);
            if (*volume > .5f) cairo_new_sub_path(c), cairo_arc(c, x + 8, 19, 6.8, -.9, .9);
        }
        cairo_stroke(c);
        bar(volumeAt(), volumeAt() + VolumeW, *volume, hot_ == Volume || held_ == Volume);

        cairo_surface_flush(surface);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, cairo_image_surface_get_stride(surface) / 4);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_BGRA, GL_UNSIGNED_BYTE, cairo_image_surface_get_data(surface));
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        cairo_destroy(c);
        cairo_surface_destroy(surface);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, unsigned(fbo));
    glViewport(0, 0, w, h);
    glUseProgram(prog_);
    glUniform1i(glGetUniformLocation(prog_, "t"), 0);
    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}
