#include "panel.h"
#include "crt.h"
#include <algorithm>
#include <cairo.h>
#include <cmath>
#include "gl.h"

#if defined(_WIN32)
static const char* kFont = "Segoe UI";
#elif defined(__APPLE__)
static const char* kFont = "Helvetica Neue";
#else
static const char* kFont = "Noto Sans";
#endif
static const char* kFs = R"(#version 410 core
in vec2 uv; out vec4 o; uniform sampler2D t;
void main(){ o = vec4(texture(t, vec2(uv.x,1.-uv.y)).rgb,1); }
)";

static constexpr float M = 14;  // side margin

void Panel::section(const char* t) {
    endRow();
    cy_ += 6;
    items_.push_back({Section, t, M, cy_, W - 2 * M, 16});
    cy_ += 21;
    rowStart_ = items_.size();
}
void Panel::knob(const char* l, float* v, float def, std::function<std::string()> text) {
    Item k{Knob, l, 0, cy_, 0, 80};
    k.f = v; k.def = def; k.text = std::move(text);
    items_.push_back(std::move(k));
}
void Panel::alt(const char* l, float* v, float def, std::function<std::string()> text, std::function<bool()> when) {
    Item& k = items_.back();
    if (k.roles.empty()) k.roles.push_back({k.label, k.f, k.def, k.text, {}});
    k.roles.push_back({l, v, def, std::move(text), std::move(when)});
}
void Panel::menu(const char* l, std::function<std::vector<std::string>()> list, std::function<void(const std::string&)> pick) {
    Item k{Menu, l, 0, cy_, 0, 24};
    k.list = std::move(list); k.pick = std::move(pick);
    items_.push_back(std::move(k));
}
void Panel::select(const char* l, int* v, std::vector<std::string> o, std::function<std::string()> note) {
    endRow();
    Item k{Select, l, M, cy_, W - 2 * M, note ? 38.f : 24.f};
    k.i = v; k.options = std::move(o); k.text = std::move(note);
    cy_ += k.h + 4;
    items_.push_back(std::move(k));
    rowStart_ = items_.size();
}
void Panel::toggle(const char* l, bool* v) {
    Item k{Toggle, l, 0, cy_, 0, 24};
    k.b = v;
    items_.push_back(std::move(k));
}
void Panel::button(const char* l, std::function<void()> fn) {
    Item k{Button, l, 0, cy_, 0, 24};
    k.fn = std::move(fn);
    items_.push_back(std::move(k));
}
void Panel::endRow() {
    size_t n = items_.size() - rowStart_;
    if (n) {
        float gap = 5, w = (W - 2 * M - gap * float(n - 1)) / float(n), h = 0;
        for (size_t i = 0; i < n; i++) {
            Item& k = items_[rowStart_ + i];
            k.x = M + float(i) * (w + gap);
            k.w = w;
            h = std::max(h, k.h);
        }
        cy_ += h + 6;
    }
    rowStart_ = items_.size();
}

void Panel::init() {
    prog_ = buildProgram(kFullscreenVs, kFs);
    glGenVertexArrays(1, &vao_);
}

void Panel::resize(int w, int h) {
    if (w == w_ && h == h_) return;
    w_ = w; h_ = h;
    s_ = float(w) / W;
    if (cr_) { cairo_destroy(cr_); cairo_surface_destroy(surf_); }
    surf_ = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
    cr_ = cairo_create(surf_);
    cairo_scale(cr_, s_, s_);
    if (tex_) glDeleteTextures(1, &tex_);
    glGenTextures(1, &tex_);
    glBindTexture(GL_TEXTURE_2D, tex_);
    texStorage(GL_RGBA8, w, h);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    dirtyAll_ = true;
}

void Panel::setStatus(const std::string& a, const std::string& b, bool ok) {
    if (a == st1_ && b == st2_ && ok == ok_) return;
    st1_ = a; st2_ = b; ok_ = ok;
    dirtyStatus_ = true;
}

static void rgb(cairo_t* c, double r, double g, double b, double a = 1) { cairo_set_source_rgba(c, r, g, b, a); }
static void round(cairo_t* c, double x, double y, double w, double h, double r) {
    cairo_new_sub_path(c);
    cairo_arc(c, x + w - r, y + r, r, -M_PI / 2, 0);
    cairo_arc(c, x + w - r, y + h - r, r, 0, M_PI / 2);
    cairo_arc(c, x + r, y + h - r, r, M_PI / 2, M_PI);
    cairo_arc(c, x + r, y + r, r, M_PI, 1.5 * M_PI);
    cairo_close_path(c);
}
// align: 0 left, .5 centre, 1 right; shrinks to fit maxW
static void text(cairo_t* c, const std::string& s, double x, double y, double size, double align, bool bold, double maxW = 1e9) {
    cairo_select_font_face(c, kFont, CAIRO_FONT_SLANT_NORMAL, bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(c, size);
    cairo_text_extents_t e;
    cairo_text_extents(c, s.c_str(), &e);
    if (e.x_advance > maxW) {
        cairo_set_font_size(c, size * maxW / e.x_advance);
        cairo_text_extents(c, s.c_str(), &e);
    }
    cairo_move_to(c, x - e.x_advance * align, y);
    cairo_show_text(c, s.c_str());
}

static constexpr double Bg[3] = {.118, .137, .157};

void Panel::paint(const Item& k, bool hot) {
    cairo_t* c = cr_;
    cairo_save(c);
    cairo_rectangle(c, k.x - 1, k.y - 1, k.w + 2, k.h + 2);
    cairo_clip(c);
    rgb(c, Bg[0], Bg[1], Bg[2]);
    cairo_paint(c);
    double cx = k.x + k.w / 2;
    switch (k.kind) {
    case Section: {
        rgb(c, .56, .72, .78);
        text(c, k.label, k.x, k.y + 12, 10.5, 0, true);
        cairo_text_extents_t e;
        cairo_text_extents(c, k.label, &e);
        cairo_set_line_width(c, 1);
        rgb(c, .56, .72, .78, .35);
        cairo_move_to(c, k.x + e.x_advance + 8, k.y + 8.5);
        cairo_line_to(c, k.x + k.w, k.y + 8.5);
        cairo_stroke(c);
        break;
    }
    case Knob: {
        const double y = k.y + 38, r = 17;
        rgb(c, .86, .88, .88);
        text(c, k.label, cx, k.y + 11, 9.5, .5, true, k.w);
        for (int i = 0; i <= 10; i++) {
            double a = M_PI * (.75 + 1.5 * i / 10);
            rgb(c, .86, .88, .88, i % 5 ? .35 : .85);
            cairo_set_line_width(c, 1.1);
            cairo_move_to(c, cx + cos(a) * (r + 3), y + sin(a) * (r + 3));
            cairo_line_to(c, cx + cos(a) * (r + 6), y + sin(a) * (r + 6));
            cairo_stroke(c);
        }
        cairo_pattern_t* g = cairo_pattern_create_linear(cx, y - r, cx, y + r);
        cairo_pattern_add_color_stop_rgb(g, 0, hot ? .40 : .31, hot ? .42 : .33, hot ? .44 : .35);
        cairo_pattern_add_color_stop_rgb(g, 1, .07, .08, .09);
        cairo_arc(c, cx, y, r, 0, 2 * M_PI);
        cairo_set_source(c, g);
        cairo_fill(c);
        cairo_pattern_destroy(g);
        cairo_arc(c, cx, y, r - 4, 0, 2 * M_PI);
        rgb(c, .13, .14, .155);
        cairo_fill(c);
        double a = M_PI * (.75 + 1.5 * *k.f);
        cairo_set_line_cap(c, CAIRO_LINE_CAP_ROUND);
        cairo_set_line_width(c, 2.4);
        rgb(c, .97, .97, .94);
        cairo_move_to(c, cx + cos(a) * 5, y + sin(a) * 5);
        cairo_line_to(c, cx + cos(a) * (r - 2), y + sin(a) * (r - 2));
        cairo_stroke(c);
        rgb(c, .95, .80, .48);
        text(c, k.text(), cx, k.y + 74, 10, .5, false, k.w);
        break;
    }
    case Select: {
        double x = k.x + 78, w = k.w - 78;
        rgb(c, .86, .88, .88);
        text(c, k.label, k.x, k.y + 16, 9.5, 0, true, 74);
        round(c, x, k.y + 1, w, 22, 3);
        rgb(c, .055, .065, .075);
        cairo_fill(c);
        rgb(c, .56, .72, .78, hot ? 1 : .6);
        for (int d : {-1, 1}) {
            double ax = d < 0 ? x + 8 : x + w - 8, ay = k.y + 12;
            cairo_move_to(c, ax + d * 3, ay);
            cairo_line_to(c, ax - d * 3, ay - 4.5);
            cairo_line_to(c, ax - d * 3, ay + 4.5);
            cairo_close_path(c);
            cairo_fill(c);
        }
        rgb(c, .95, .80, .48);
        text(c, k.options[size_t(*k.i)], x + w / 2, k.y + 16, 10.5, .5, true, w - 34);
        if (k.text) {
            rgb(c, .62, .67, .69);
            text(c, k.text(), k.x + k.w, k.y + 34, 9.5, 1, false, k.w);
        }
        break;
    }
    default: {
        bool on = k.b && *k.b;
        round(c, k.x + .5, k.y + .5, k.w - 1, k.h - 1, 3);
        if (on) rgb(c, .95, .80, .48); else rgb(c, hot ? .27 : .21, hot ? .30 : .24, hot ? .33 : .27);
        cairo_fill(c);
        if (on) rgb(c, .10, .10, .08); else rgb(c, .86, .88, .88);
        text(c, k.label, cx, k.y + 16, 9.5, .5, true, k.w - 6);
        if (k.kind == Menu) {
            double ax = k.x + k.w - 13, ay = k.y + 10;
            cairo_move_to(c, ax - 4, ay);
            cairo_line_to(c, ax + 4, ay);
            cairo_line_to(c, ax, ay + 5);
            cairo_close_path(c);
            cairo_fill(c);
        }
    }
    }
    cairo_restore(c);
}

int Panel::rowsShown() const { return std::clamp(int(names_.size()), 1, MaxRows); }

int Panel::rowAt(float x, float y) const {
    const Item& k = items_[size_t(open_)];
    x /= s_; y = y / s_ - (k.y + k.h + 2);
    if (x < M || x >= W - M || y < 0 || y >= RowH * float(rowsShown())) return -1;
    return top_ + int(y / RowH);
}

void Panel::paintMenu() {
    cairo_t* c = cr_;
    const double y = items_[size_t(open_)].y + items_[size_t(open_)].h + 2, w = W - 2 * M;
    const int n = rowsShown(), all = int(names_.size());
    round(c, M, y, w, RowH * n, 4);
    rgb(c, .055, .065, .075);
    cairo_fill_preserve(c);
    rgb(c, .56, .72, .78, .7);
    cairo_set_line_width(c, 1);
    cairo_stroke(c);
    if (!all) {
        rgb(c, .62, .67, .69);
        text(c, "nothing saved yet", W / 2, y + 15, 10.5, .5, false);
    }
    for (int i = 0; i < n && top_ + i < all; i++) {
        const bool hot = top_ + i == row_;
        if (hot) {
            round(c, M + 2, y + RowH * i + 2, w - 4, RowH - 4, 3);
            rgb(c, .27, .30, .33);
            cairo_fill(c);
        }
        rgb(c, .95, .80, .48);
        text(c, names_[size_t(top_ + i)], M + 10, y + RowH * i + 15, 10.5, 0, hot, w - 28);
    }
    if (all > n) {  // scroll bar
        rgb(c, .56, .72, .78, .7);
        cairo_rectangle(c, W - M - 5, y + 3 + (RowH * n - 6) * top_ / all, 2, (RowH * n - 6) * n / all);
        cairo_fill(c);
    }
}

void Panel::paintStatus() {
    cairo_t* c = cr_;
    cairo_save(c);
    cairo_rectangle(c, 0, 0, W, 50);
    cairo_clip(c);
    rgb(c, Bg[0], Bg[1], Bg[2]);
    cairo_paint(c);
    rgb(c, .97, .97, .94);
    text(c, "osci", M, 36, 28, 0, true);
    if (*suffix) {
        double x, y;
        cairo_get_current_point(c, &x, &y);  // right behind the name
        rgb(c, .33, .33, .33);
        text(c, suffix, x - .8, 36, 18, 0, false);
    }
    const double room = *suffix ? 172 : 200;
    cairo_arc(c, W - M - 4, 20, 4, 0, 2 * M_PI);
    if (ok_) rgb(c, .45, .95, .55); else rgb(c, .85, .35, .25);
    cairo_fill(c);
    rgb(c, .86, .88, .88);
    text(c, st1_, W - M - 14, 24, 10, 1, false, room - 10);
    rgb(c, .62, .67, .69);
    text(c, st2_, W - M, 40, 9.5, 1, false, room);
    cairo_restore(c);
}

void Panel::upload(float y, float h) {
    int y0 = std::max(0, int(std::floor(y * s_)) - 1), y1 = std::min(h_, int(std::ceil((y + h) * s_)) + 1);
    if (y1 <= y0) return;
    cairo_surface_flush(surf_);
    int stride = cairo_image_surface_get_stride(surf_);
    glBindTexture(GL_TEXTURE_2D, tex_);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, stride / 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, y0, w_, y1 - y0, GL_BGRA, GL_UNSIGNED_BYTE,
                    cairo_image_surface_get_data(surf_) + y0 * stride);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}

void Panel::draw(int fbo, int x, int winH) {
    if (dirtyAll_) {
        rgb(cr_, Bg[0], Bg[1], Bg[2]);
        cairo_paint(cr_);
        for (Item& k : items_)
            for (size_t r = 0; r < k.roles.size(); r++)
                if (!r || k.roles[r].when()) k.label = k.roles[r].label, k.f = k.roles[r].f, k.def = k.roles[r].def, k.text = k.roles[r].text;
        for (size_t i = 0; i < items_.size(); i++) paint(items_[i], int(i) == hot_);
        paintStatus();
        if (open_ >= 0) paintMenu();
        upload(0, float(h_) / s_);
        dirtyAll_ = dirtyStatus_ = false;
    } else if (dirtyStatus_) {
        paintStatus();
        upload(0, 50);
        dirtyStatus_ = false;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, unsigned(fbo));
    glViewport(x, winH - h_, w_, h_);
    glUseProgram(prog_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_);
    glUniform1i(glGetUniformLocation(prog_, "t"), 0);
    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

int Panel::at(float x, float y) const {
    x /= s_; y /= s_;
    for (size_t i = 0; i < items_.size(); i++) {
        const Item& k = items_[i];
        if (k.kind != Section && x >= k.x && x < k.x + k.w && y >= k.y && y < k.y + k.h) return int(i);
    }
    return -1;
}

void Panel::hover(float x, float y) {
    if (active_ >= 0) return;
    if (open_ >= 0) {
        if (int r = rowAt(x, y); r != row_) row_ = r, dirtyAll_ = true;
        return;
    }
    int h = at(x, y);
    if (h == hot_) return;
    int old = hot_;
    hot_ = h;
    if (dirtyAll_) return;
    for (int i : {old, h})
        if (i >= 0) { paint(items_[size_t(i)], i == hot_); upload(items_[size_t(i)].y, items_[size_t(i)].h); }
}

bool Panel::press(float x, float y, int clicks) {
    if (open_ >= 0) {  // choose, or click elsewhere to close
        int r = rowAt(x, y), menu = open_;
        open_ = -1;
        dirtyAll_ = true;
        if (r >= 0 && r < int(names_.size())) items_[size_t(menu)].pick(names_[size_t(r)]);
        return true;
    }
    int i = at(x, y);
    if (i < 0) return false;
    Item& k = items_[size_t(i)];
    switch (k.kind) {
    case Knob:
        active_ = i;
        if (clicks < 2) return false;
        *k.f = k.def;
        break;
    case Select: {
        int n = int(k.options.size()), d = x / s_ < k.x + 78 + (k.w - 78) * .35f ? n - 1 : 1;
        *k.i = (*k.i + d) % n;
        break;
    }
    case Toggle: *k.b = !*k.b; break;
    case Button: k.fn(); break;
    case Menu:
        names_ = k.list();
        open_ = i;
        top_ = 0;
        row_ = -1;
        break;
    default: return false;
    }
    dirtyAll_ = true;
    return true;
}

bool Panel::drag(float dy, bool fine) {
    if (active_ < 0) return false;
    Item& k = items_[size_t(active_)];
    *k.f = std::clamp(*k.f - dy / s_ / (fine ? 1500.f : 220.f), 0.f, 1.f);
    if (!dirtyAll_) { paint(k, true); upload(k.y, k.h); }
    return true;
}

void Panel::release() { active_ = -1; }

bool Panel::wheel(float x, float y, float dir, bool fine) {
    if (open_ >= 0) {
        top_ = std::clamp(top_ - int(dir > 0 ? 1 : -1), 0, std::max(0, int(names_.size()) - rowsShown()));
        row_ = rowAt(x, y);
        dirtyAll_ = true;
        return true;
    }
    int i = at(x, y);
    if (i < 0) return false;
    Item& k = items_[size_t(i)];
    if (k.kind == Knob) *k.f = std::clamp(*k.f + dir * (fine ? .004f : .025f), 0.f, 1.f);
    else if (k.kind == Select) {
        int n = int(k.options.size());
        *k.i = (*k.i + (dir > 0 ? n - 1 : 1)) % n;
    } else return false;
    dirtyAll_ = true;
    return true;
}
