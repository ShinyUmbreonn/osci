#include "panel.h"
#include "caption.h"
#include "crt.h"
#include "settings.h"
#include <algorithm>
#include <cairo.h>
#include <cmath>
#include "font.h"
#include "typed.h"
#include "gl.h"

static const char* kFs = R"(#version 410 core
in vec2 uv; out vec4 o; uniform sampler2D t;
void main(){ o = vec4(texture(t, vec2(uv.x,1.-uv.y)).rgb,1); }
)";

static constexpr float M = 14;  // side margin

void Panel::page(int n) {
    endRow();
    page_ = n;
    cy_ = 54;
}
void Panel::go(int page) {
    shown_ = page;
    hot_ = open_ = active_ = -1;
    dirtyAll_ = true;
}
void Panel::section(const char* t, int next, int back) {
    endRow();
    cy_ += 6;
    Item k{Section, t, M, cy_, W - 2 * M, 16};
    k.next = next; k.back = back;
    add(std::move(k));
    cy_ += 21;
    rowStart_ = items_.size();
}
void Panel::knob(const char* l, float* v, float def, std::function<std::string()> text, bool centred) {
    Item k{Knob, l, 0, cy_, 0, 80};
    k.f = v; k.def = def; k.text = std::move(text); k.centred = centred;
    add(std::move(k));
}
void Panel::alt(const char* l, float* v, float def, std::function<std::string()> text, std::function<bool()> when, bool centred) {
    Item& k = items_.back();
    if (k.roles.empty()) k.roles.push_back({k.label, k.f, k.def, k.text, {}, k.centred});
    k.roles.push_back({l, v, def, std::move(text), std::move(when), centred});
}
void Panel::menu(const char* l, std::function<std::vector<std::string>()> list, std::function<void(const std::string&)> pick) {
    Item k{Menu, l, 0, cy_, 0, 24};
    k.list = std::move(list); k.pick = std::move(pick);
    add(std::move(k));
}
void Panel::select(const char* l, int* v, std::vector<std::string> o, std::function<std::string()> note) {
    endRow();
    Item k{Select, l, M, cy_, W - 2 * M, note ? 38.f : 24.f};
    k.i = v; k.options = std::move(o); k.text = std::move(note);
    cy_ += k.h + 4;
    add(std::move(k));
    rowStart_ = items_.size();
}
void Panel::color(const char* l, std::function<void(float*)> get, std::function<void(const float*)> set) {
    endRow();
    Item k{Color, l, M, cy_, W - 2 * M, 24};
    k.get = std::move(get); k.set = std::move(set);
    cy_ += k.h + 4;
    add(std::move(k));
    rowStart_ = items_.size();
}
void Panel::toggle(const char* l, bool* v) {
    Item k{Toggle, l, 0, cy_, 0, 24};
    k.b = v;
    add(std::move(k));
}
void Panel::button(const char* l, std::function<void()> fn) {
    Item k{Button, l, 0, cy_, 0, 24};
    k.fn = std::move(fn);
    add(std::move(k));
}
void Panel::choose(const char* l, std::function<std::vector<std::string>()> list, std::function<std::string()> current,
                   std::function<void(const std::string&)> pick) {
    endRow();
    Item k{Menu, l, M, cy_, W - 2 * M, 24};
    k.list = std::move(list); k.text = std::move(current); k.pick = std::move(pick);
    cy_ += k.h + 4;
    add(std::move(k));
    rowStart_ = items_.size();
}
void Panel::tabs(int* v, std::vector<std::string> o) {
    endRow();
    for (size_t i = 0; i < o.size(); i++) {
        Item k{Tab, "", 0, cy_, 0, 24};
        k.i = v; k.nth = int(i); k.options = {o[i]};
        add(std::move(k));
    }
    endRow();
}
void Panel::value(const char* l, float* v, float def, std::function<std::string()> text, bool centred) {
    knob(l, v, def, std::move(text), centred);
    items_.back().small = true;
    items_.back().h = 34;
}
void Panel::stop(const char* l, bool* on, float* v, float def, std::function<std::string()> text) {
    knob(l, v, def, std::move(text));
    items_.back().b = on;
    items_.back().h = 24;
}
int Panel::area(float h, std::function<void(const Touch&)> touch) {
    Item k{Area, "", 0, cy_, 0, h};
    k.touch = std::move(touch); k.nth = areas_;
    add(std::move(k));
    return areas_++;
}
std::vector<Panel::Place> Panel::areas() const {
    std::vector<Place> a;
    for (const Item& k : items_)
        if (k.kind == Area && k.page == shown_) a.push_back({k.nth, int(k.x * s_), int(k.y * s_), int(k.w * s_), int(k.h * s_)});
    return a;
}
bool Panel::popup(Place& p) const {
    if (open_ < 0) return false;
    const Item& k = items_[size_t(open_)];
    const float y = asking() ? askTop() : k.y + k.h + 2, h = picking() ? PickH : asking() ? AskH : RowH * float(rowsShown());
    p = {open_, int((M - 1) * s_), int((y - 1) * s_), int((W - 2 * M + 2) * s_) + 1, int((h + 2) * s_) + 1};
    return true;
}
void Panel::touched(const Item& k, int what, float x, float y, float d, bool fine) const {
    Touch t{};
    t.what = decltype(t.what)(what);
    t.x = (x / s_ - k.x) / k.w; t.y = 1 - (y / s_ - k.y) / k.h; t.d = d; t.fine = fine;
    k.touch(t);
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
void Panel::text(cairo_t* c, std::string s, double x, double y, double size, double align, bool bold, double maxW) const {
    if (font_ == "vector")  // knows no signs beyond ASCII
        for (auto [from, to] : {std::pair{"µ", "u"}, std::pair{"°", ""}})
            if (size_t at = s.find(from); at != std::string::npos) s.replace(at, 2, to);
    useFont(c, s, font_, style_ >= 3, style_ ? style_ % 2 == 0 : bold);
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

static std::string hexOf(const double* c) {
    char b[8];
    auto n = [&](int i) { return unsigned(std::lround(std::clamp(c[i], 0., 1.) * 255)); };
    snprintf(b, sizeof b, "%02x%02x%02x", n(0), n(1), n(2));
    return b;
}

// Labels are written in capitals. Only words entirely in capitals change, which leaves
// units such as kHz alone.
std::string Panel::cased(const std::string& s) const {
    const int how = letters ? *letters : Theme::Upper;
    if (how == Theme::Upper) return s;
    auto upper = [](char c) { return c >= 'A' && c <= 'Z'; };
    auto word = [&](char c) { return upper(c) || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (c & 0x80); };
    std::string out;
    bool first = true;
    for (size_t i = 0, n; i < s.size(); i += n) {
        for (n = 1; word(s[i]) && i + n < s.size() && word(s[i + n]);) n++;
        std::string w = s.substr(i, n);
        // The capitals with dots and accents: two bytes, and 32 to the small one, too.
        const auto accent = [&](size_t k) { return k < n && k && w[k - 1] == '\xC3' && uint8_t(w[k]) >= 0x80 && uint8_t(w[k]) < 0x9F && uint8_t(w[k]) != 0x97; };
        bool caps = std::any_of(w.begin(), w.end(), upper);
        for (size_t k = 0; k < n; k++) caps = caps && (!word(w[k]) || upper(w[k]) || (w[k] >= '0' && w[k] <= '9') || accent(k) || accent(k + 1));
        const bool name = n == 1 || w == "AC" || std::any_of(w.begin(), w.end(), [](char c) { return c >= '0' && c <= '9'; });  // X, 3D, P31
        if (caps && w != "FS" && (how == Theme::Lower || !name))
            for (size_t k = how == Theme::Title || (how == Theme::Sentence && first) ? 1 : 0; k < n; k++)
                if (upper(w[k]) || accent(k)) w[k] = char(w[k] + 32);
        if (word(s[i])) first = false;
        out += w;
    }
    return out;
}

void Panel::use(Tone t, double a) { rgb(cr_, tone_[t][0], tone_[t][1], tone_[t][2], a); }

static double luminance(const double* c) { return .2126 * std::pow(c[0], 2.2) + .7152 * std::pow(c[1], 2.2) + .0722 * std::pow(c[2], 2.2); }
static void mix(const double* a, const double* b, double t, double* o) { for (int i = 0; i < 3; i++) o[i] = std::clamp(a[i] + (b[i] - a[i]) * t, 0., 1.); }

void Panel::colors(const double* back, const double* accent) {
    static const double stock[Tones][3] = {
        {.118, .137, .157}, {.055, .065, .075}, {.21, .24, .27}, {.27, .30, .33}, {.56, .72, .78}, {.86, .88, .88}, {.62, .67, .69}, {.97, .97, .94},
        {.95, .80, .48}, {.10, .10, .08}, {.31, .33, .35}, {.40, .42, .44}, {.07, .08, .09}, {.13, .14, .155}, {.33, .33, .33}};
    double t[Tones][3];
    if (!back) std::copy(&stock[0][0], &stock[0][0] + Tones * 3, &t[0][0]);
    else {
        static const double black[3] = {0, 0, 0}, white[3] = {1, 1, 1};
        const bool dark = luminance(back) < .18;
        const double *away = dark ? white : black, *toward = dark ? black : white;
        auto from = [&](Tone o, double amount) { mix(back, away, amount, t[o]); };
        // Moves a colour away from what it stands on until it can be read there.
        auto readable = [&](Tone o, const double* c, Tone on, double want) {
            for (double k = 0; k <= 1; k += .05) {
                mix(c, away, k, t[o]);
                const double a = luminance(t[o]) + .05, b = luminance(t[on]) + .05;
                if (std::max(a, b) / std::min(a, b) >= want) break;
            }
        };
        mix(back, toward, 0, t[Back]);
        mix(back, dark ? black : white, .5, t[Well]);
        if (luminance(back) < .002) from(Well, .07);  // no room to go darker
        from(Key, .11); from(KeyHot, .19); from(KnobTop, .22); from(KnobHot, .33);
        mix(back, black, dark ? .45 : .2, t[KnobLow]);
        from(Cap, .02); from(Faint, .25); from(Dim, .62); from(Ink, .86); from(Title, .96);
        readable(Accent, accent, Back, 5);
        double soft[3];
        mix(accent, t[Dim], .35, soft);
        readable(Rule, soft, Back, 3.5);
        const bool lit = luminance(t[Accent]) > .18;
        mix(t[Accent], lit ? black : white, .9, t[OnAccent]);
    }
    if (std::equal(&t[0][0], &t[0][0] + Tones * 3, &tone_[0][0])) return;
    std::copy(&t[0][0], &t[0][0] + Tones * 3, &tone_[0][0]);
    dirtyAll_ = true;
}

void Panel::paint(const Item& k, bool hot) {
    cairo_t* c = cr_;
    cairo_save(c);
    cairo_rectangle(c, k.x - 1, k.y - 1, k.w + 2, k.h + 2);
    cairo_clip(c);
    use(Back);
    cairo_paint(c);
    double cx = k.x + k.w / 2;
    switch (k.kind) {
    case Section: {
        use(Rule);
        const double left = k.x + (k.back < 0 ? 0 : 19);
        text(c, cased(k.label), left, k.y + 12, 10.5, 0, true);
        cairo_text_extents_t e;
        cairo_text_extents(c, cased(k.label).c_str(), &e);
        cairo_set_line_width(c, 1);
        use(Rule, .35);
        cairo_move_to(c, left + e.x_advance + 8, k.y + 8.5);
        cairo_line_to(c, k.x + k.w - (k.next < 0 ? 0 : 17), k.y + 8.5);
        cairo_stroke(c);
        for (const bool back : {false, true}) {
            if ((back ? k.back : k.next) < 0) continue;
            const double x = back ? k.x + 6.5 : k.x + k.w - 6.5, y = k.y + 8.5, d = back ? -6 : 6;
            use(Rule, hot && hotBack_ == back ? 1 : .6);
            cairo_move_to(c, x + d, y);
            cairo_line_to(c, x - d, y - 6);
            cairo_line_to(c, x - d, y + 6);
            cairo_close_path(c);
            cairo_fill(c);
        }
        break;
    }
    case Color: {
        const double x = k.x + 88, w = k.w - 88;
        float v[3];
        k.get(v);
        double q[3];
        rgbOf(v, q);
        use(Ink);
        text(c, cased(k.label), k.x, k.y + 16, 9.5, 0, true, 84);
        round(c, x, k.y + 1, w, 22, 3);
        use(Well);
        cairo_fill(c);
        round(c, x + 4.5, k.y + 4.5, 26, 15, 2.5);
        rgb(c, q[0], q[1], q[2]);
        cairo_fill_preserve(c);
        use(Ink, hot ? .8 : .4);
        cairo_set_line_width(c, 1);
        cairo_stroke(c);
        use(Accent);
        text(c, "#" + hexOf(q), x + 30 + (w - 30) / 2, k.y + 16, 10.5, .5, true);
        break;
    }
    case Menu:
        if (k.text) {
            const double x = k.x + 78, w = k.w - 78;
            use(Ink);
            text(c, cased(k.label), k.x, k.y + 16, 9.5, 0, true, 74);
            round(c, x, k.y + 1, w, 22, 3);
            use(Well);
            cairo_fill(c);
            use(Rule, hot ? 1 : .6);
            for (int d : {-1, 1}) {
                const double ax = d < 0 ? x + 8 : x + w - 8, ay = k.y + 12;
                cairo_move_to(c, ax + d * 3, ay);
                cairo_line_to(c, ax - d * 3, ay - 4.5);
                cairo_line_to(c, ax - d * 3, ay + 4.5);
                cairo_close_path(c);
                cairo_fill(c);
            }
            use(Accent);
            text(c, k.text(), x + w / 2, k.y + 16, 10.5, .5, true, w - 34);
            break;
        }
        [[fallthrough]];
    default: {
        bool on = k.b && *k.b;
        round(c, k.x + .5, k.y + .5, k.w - 1, k.h - 1, 3);
        if (on) use(Accent); else use(hot ? KeyHot : Key);
        cairo_fill(c);
        if (on) use(OnAccent); else use(Ink);
        text(c, cased(k.label), cx, k.y + 16, 9.5, .5, true, k.w - 6);
        if (k.kind == Menu) {
            double ax = k.x + k.w - 13, ay = k.y + 10;
            cairo_move_to(c, ax - 4, ay);
            cairo_line_to(c, ax + 4, ay);
            cairo_line_to(c, ax, ay + 5);
            cairo_close_path(c);
            cairo_fill(c);
        }
        break;
    }
    case Area: break;
    case Tab: {
        const bool on = *k.i == k.nth;
        round(c, k.x + .5, k.y + .5, k.w - 1, k.h - 1, 3);
        use(on ? Accent : hot ? KeyHot : Key);
        cairo_fill(c);
        use(on ? OnAccent : Ink);
        text(c, cased(k.options[0]), cx, k.y + 16, 9.5, .5, true, k.w - 6);
        break;
    }
    case Knob: {
        if (k.b) {
            const bool on = *k.b, turning = active_ >= 0 && &k == &items_[size_t(active_)] && pulled_ >= 4;
            round(c, k.x + .5, k.y + .5, k.w - 1, k.h - 1, 3);
            use(on ? Accent : hot ? KeyHot : Key);
            cairo_fill(c);
            cairo_rectangle(c, k.x + 6, k.y + 20, (k.w - 12) * *k.f, 1.6);  // how loud
            use(on ? OnAccent : Ink, on ? .7 : .3);
            cairo_fill(c);
            use(on ? OnAccent : Ink);
            text(c, cased(turning ? k.text() : k.label), cx, k.y + 14.5, 9.5, .5, true, k.w - 8);
            break;
        }
        if (k.small) {
            use(Ink);
            text(c, cased(k.label), cx, k.y + 10, 9, .5, true, k.w);
            round(c, k.x, k.y + 14, k.w, 19, 3);
            use(hot ? Key : Well);
            cairo_fill(c);
            const double from = k.centred ? .5 : 0, in = k.w - 8;  // how far it is turned up
            cairo_rectangle(c, k.x + 4 + in * std::min(from, double(*k.f)), k.y + 31, in * std::abs(*k.f - from), 1.2);
            use(Accent, .55);
            cairo_fill(c);
            use(Accent);
            text(c, cased(k.text()), cx, k.y + 26, 9.5, .5, false, k.w - 6);
            break;
        }
        const double y = k.y + 38, r = 17;
        use(Ink);
        text(c, cased(k.label), cx, k.y + 11, 9.5, .5, true, k.w);
        for (int i = 0; i <= 10; i++) {
            double a = M_PI * (.75 + 1.5 * i / 10);
            use(Ink, i % 5 ? .35 : .85);
            cairo_set_line_width(c, 1.1);
            cairo_move_to(c, cx + cos(a) * (r + 3), y + sin(a) * (r + 3));
            cairo_line_to(c, cx + cos(a) * (r + 6), y + sin(a) * (r + 6));
            cairo_stroke(c);
        }
        cairo_pattern_t* g = cairo_pattern_create_linear(cx, y - r, cx, y + r);
        const double *top = tone_[hot ? KnobHot : KnobTop], *low = tone_[KnobLow];
        cairo_pattern_add_color_stop_rgb(g, 0, top[0], top[1], top[2]);
        cairo_pattern_add_color_stop_rgb(g, 1, low[0], low[1], low[2]);
        cairo_arc(c, cx, y, r, 0, 2 * M_PI);
        cairo_set_source(c, g);
        cairo_fill(c);
        cairo_pattern_destroy(g);
        cairo_arc(c, cx, y, r - 4, 0, 2 * M_PI);
        use(Cap);
        cairo_fill(c);
        double a = M_PI * (.75 + 1.5 * *k.f);
        const double from = M_PI * (k.centred ? 1.5 : .75);  // how far it is turned up
        if (std::abs(a - from) > .01) {
            cairo_arc(c, cx, y, r - 2, std::min(a, from), std::max(a, from));
            cairo_set_line_cap(c, CAIRO_LINE_CAP_BUTT);
            cairo_set_line_width(c, 4);
            use(Accent);
            cairo_stroke(c);
        }
        cairo_set_line_cap(c, CAIRO_LINE_CAP_ROUND);
        cairo_set_line_width(c, 2.4);
        use(Title);
        cairo_move_to(c, cx + cos(a) * 5, y + sin(a) * 5);
        cairo_line_to(c, cx + cos(a) * (r - 2), y + sin(a) * (r - 2));
        cairo_stroke(c);
        use(Accent);
        text(c, cased(k.text()), cx, k.y + 74, 10, .5, false, k.w);
        break;
    }
    case Select: {
        double x = k.x + 78, w = k.w - 78;
        use(Ink);
        text(c, cased(k.label), k.x, k.y + 16, 9.5, 0, true, 74);
        round(c, x, k.y + 1, w, 22, 3);
        use(Well);
        cairo_fill(c);
        use(Rule, hot ? 1 : .6);
        for (int d : {-1, 1}) {
            double ax = d < 0 ? x + 8 : x + w - 8, ay = k.y + 12;
            cairo_move_to(c, ax + d * 3, ay);
            cairo_line_to(c, ax - d * 3, ay - 4.5);
            cairo_line_to(c, ax - d * 3, ay + 4.5);
            cairo_close_path(c);
            cairo_fill(c);
        }
        use(Accent);
        text(c, k.i == letters ? k.options[size_t(*k.i)] : cased(k.options[size_t(*k.i)]), x + w / 2, k.y + 16, 10.5, .5, true, w - 34);
        if (k.text) {
            use(Dim);
            text(c, k.text(), k.x + k.w, k.y + 34, 9.5, 1, false, k.w);
        }
        break;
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
    const std::string current = items_[size_t(open_)].text ? items_[size_t(open_)].text() : "";
    round(c, M, y, w, RowH * n, 4);
    use(Well);
    cairo_fill_preserve(c);
    use(Rule, .7);
    cairo_set_line_width(c, 1);
    cairo_stroke(c);
    if (!all) {
        use(Dim);
        text(c, "nothing saved yet", W / 2, y + 15, 10.5, .5, false);
    }
    for (int i = 0; i < n && top_ + i < all; i++) {
        const std::string& name = names_[size_t(top_ + i)];
        const bool hot = top_ + i == row_, is = name == current;
        if (hot) {
            round(c, M + 2, y + RowH * i + 2, w - 4, RowH - 4, 3);
            use(KeyHot);
            cairo_fill(c);
        }
        use(!current.empty() && !is && !hot ? Ink : Accent);
        text(c, name, M + 10, y + RowH * i + 15, 10.5, 0, hot || is, w - 28);
    }
    if (all > n) {  // scroll bar
        use(Rule, .7);
        cairo_rectangle(c, W - M - 5, y + 3 + (RowH * n - 6) * top_ / all, 2, (RowH * n - 6) * n / all);
        cairo_fill(c);
    }
}

void Panel::paintPicker() {
    cairo_t* c = cr_;
    const Item& k = items_[size_t(open_)];
    const double y = k.y + k.h + 2, w = W - 2 * M, x = M + 8, in = w - 16;
    round(c, M, y, w, PickH, 4);
    use(Well);
    cairo_fill_preserve(c);
    use(Rule, .7);
    cairo_set_line_width(c, 1);
    cairo_stroke(c);

    // saturation across, brightness up
    const float pure[3] = {pick_[0], 1, 1};
    double q[3];
    rgbOf(pure, q);
    for (int pass = 0; pass < 2; pass++) {
        cairo_pattern_t* g = pass ? cairo_pattern_create_linear(0, y + 8, 0, y + 8 + SquareH) : cairo_pattern_create_linear(x, 0, x + in, 0);
        if (pass) cairo_pattern_add_color_stop_rgba(g, 0, 0, 0, 0, 0), cairo_pattern_add_color_stop_rgba(g, 1, 0, 0, 0, 1);
        else cairo_pattern_add_color_stop_rgb(g, 0, 1, 1, 1), cairo_pattern_add_color_stop_rgb(g, 1, q[0], q[1], q[2]);
        cairo_rectangle(c, x, y + 8, in, SquareH);
        cairo_set_source(c, g);
        cairo_fill(c);
        cairo_pattern_destroy(g);
    }
    cairo_pattern_t* g = cairo_pattern_create_linear(x, 0, x + in, 0);
    for (int i = 0; i <= 6; i++) {
        const float h[3] = {float(i) / 6, 1, 1};
        rgbOf(h, q);
        cairo_pattern_add_color_stop_rgb(g, i / 6., q[0], q[1], q[2]);
    }
    cairo_rectangle(c, x, y + SquareH + 16, in, 12);
    cairo_set_source(c, g);
    cairo_fill(c);
    cairo_pattern_destroy(g);

    rgbOf(pick_, q);
    auto ring = [&](double px, double py) {
        cairo_new_sub_path(c);
        cairo_arc(c, px, py, 6, 0, 2 * M_PI);
        rgb(c, 0, 0, 0, .8);
        cairo_set_line_width(c, 3.4);
        cairo_stroke_preserve(c);
        rgb(c, 1, 1, 1);
        cairo_set_line_width(c, 1.8);
        cairo_stroke(c);
    };
    ring(x + pick_[1] * in, y + 8 + (1 - pick_[2]) * SquareH);
    ring(x + pick_[0] * in, y + SquareH + 22);

    const double by = y + SquareH + 37;
    round(c, x, by, 40, 22, 3);
    rgb(c, q[0], q[1], q[2]);
    cairo_fill(c);
    round(c, x + 46, by, in - 46, 22, 3);
    use(Key);
    cairo_fill(c);
    use(Ink);
    text(c, "#" + hex_, x + 56, by + 15.5, 11.5, 0, true);
    if (keyboard) {
        double cx, cy;
        cairo_get_current_point(c, &cx, &cy);
        cairo_rectangle(c, cx + 1.5, by + 5, 1.2, 12);
        use(Accent);
        cairo_fill(c);
        use(Dim);
        text(c, pastes ? "type or paste" : "type it", W - M - 16, by + 15, 9.5, 1, false);
    }
}

void Panel::picked() {  // the picker's colour changed: show its code
    double q[3];
    rgbOf(pick_, q);
    hex_ = hexOf(q);
    fresh_ = dirtyAll_ = true;
}

void Panel::pickAt(float x, float y) {
    const Item& k = items_[size_t(open_)];
    const float u = std::clamp((x / s_ - (M + 8)) / (W - 2 * M - 16), 0.f, 1.f), v = std::clamp((y / s_ - (k.y + k.h + 10)) / SquareH, 0.f, 1.f);
    if (grab_ == 1) pick_[1] = u, pick_[2] = 1 - v;
    else pick_[0] = u;
    picked();
    k.set(pick_);
}

void Panel::ask(const std::string& suggestion, std::function<void(const std::string&)> done) {
    open_ = pressed_;
    line_ = suggestion;
    done_ = std::move(done);
    fresh_ = dirtyAll_ = true;
    wrong_ = false;
}

// Knobs whose text comes straight from their value can be tried out.
std::string Panel::shows(Item& k, float x) {
    if (k.says) return k.says(x);
    const float was = *k.f;
    *k.f = x;
    std::string s = k.text();
    *k.f = was;
    return s;
}

bool Panel::pressRight(float x, float y) {
    if (!keyboard) return false;
    if (open_ >= 0 && (!asking() || (y / s_ >= askTop() && y / s_ < askTop() + AskH))) return true;
    const int i = at(x, y);
    if (i < 0 || items_[size_t(i)].kind != Knob) return close();
    pressed_ = i;
    ask(cased(items_[size_t(i)].text()), {});
    return true;
}

void Panel::key(const std::string& s) {
    if (!typing()) return;
    if (s == "\r") enter();
    else if (s == "\b") backspace();
    else if (s == "\x1b") close();
    else type(s);
}

float Panel::askTop() const {
    const Item& k = items_[size_t(open_)];
    const float below = k.y + k.h + 2;
    return below + AskH < H ? below : k.y - AskH - 2;
}

void Panel::enter() {
    const bool ask = asking();
    if (ask && items_[size_t(open_)].kind == Knob) {
        Item& k = items_[size_t(open_)];
        float to = *k.f;
        if (!fresh_ && !line_.empty() && !findTyped([&](float x) { return shows(k, x); }, line_, *k.f, k.def, to)) { wrong_ = dirtyAll_ = true; return; }
        *k.f = to;
        close();
        return;
    }
    if (!ask && !picking() && row_ >= 0 && row_ < int(names_.size())) items_[size_t(open_)].pick(names_[size_t(row_)]);
    close();
    if (ask) done_(line_);
}

void Panel::paintAsk() {
    cairo_t* c = cr_;
    const Item& k = items_[size_t(open_)];
    const double y = askTop(), w = W - 2 * M, x = M + 8, in = w - 16;
    round(c, M, y, w, AskH, 4);
    use(Well);
    cairo_fill_preserve(c);
    use(Rule, .7);
    cairo_set_line_width(c, 1);
    cairo_stroke(c);
    round(c, x, y + 8, in, 22, 3);
    use(Key);
    cairo_fill(c);
    use(fresh_ ? Dim : Ink);  // the suggestion gives way to the first letter
    text(c, line_, x + 8, y + 23.5, 11.5, 0, true, in - 20);
    double cx = x + 8, cy;
    if (!line_.empty()) cairo_get_current_point(c, &cx, &cy);
    cairo_rectangle(c, fresh_ ? x + 5.5 : cx + 1.5, y + 13, 1.2, 12);
    use(Accent);
    cairo_fill(c);
    use(wrong_ ? Accent : Dim);
    if (k.kind == Knob) text(c, cased((wrong_ ? "it goes from " : "from ") + shows(items_[size_t(open_)], 0) + " to " + shows(items_[size_t(open_)], 1)) + (wrong_ ? "" : "   enter: set"), W / 2, y + 45, 9.5, .5, wrong_, in);
    else text(c, "type a name   enter: save   esc: cancel", W / 2, y + 45, 9.5, .5, false, in);
}

void Panel::type(const std::string& s) {
    if (asking()) {
        if (fresh_) line_.clear();
        fresh_ = wrong_ = false;
        for (char ch : s) if (line_.size() < 200 && (static_cast<unsigned char>(ch) >= 0x20 && ch != 0x7F)) line_ += ch;
        dirtyAll_ = true;
    }
    if (open_ >= 0 && !asking() && !picking()) {
        auto lower = [](std::string t) { for (char& c : t) if (c >= 'A' && c <= 'Z') c = char(c + 32); return t; };
        line_ += lower(s);
        for (int tries = 0; tries < 2; tries++, line_ = lower(s))  // nothing starts like that: begin anew
            for (size_t i = 0; i < names_.size(); i++)
                if (lower(names_[i]).rfind(line_, 0) == 0) {
                    row_ = int(i);
                    top_ = std::clamp(row_ - 2, 0, std::max(0, int(names_.size()) - rowsShown()));
                    dirtyAll_ = true;
                    return;
                }
        return;
    }
    if (!picking()) return;
    for (char ch : s) {
        if (ch >= 'A' && ch <= 'F') ch = char(ch + 32);
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) continue;
        if (fresh_ || hex_.size() >= 6) hex_.clear();
        fresh_ = false;
        hex_ += ch;
    }
    dirtyAll_ = true;
    if (hex_.size() != 6) return;
    const unsigned long n = std::stoul(hex_, nullptr, 16);
    const double q[3] = {double(n >> 16 & 255) / 255, double(n >> 8 & 255) / 255, double(n & 255) / 255};
    hsvOf(q, pick_);
    items_[size_t(open_)].set(pick_);
}

void Panel::backspace() {
    if (asking()) {
        if (fresh_) line_.clear();
        while (!line_.empty() && (static_cast<unsigned char>(line_.back()) & 0xC0) == 0x80) line_.pop_back();
        if (!line_.empty()) line_.pop_back();
    } else if (!picking()) line_.clear();
    else if (!hex_.empty()) hex_.pop_back();
    fresh_ = wrong_ = false;
    dirtyAll_ = true;
}

void Panel::paintStatus() {
    cairo_t* c = cr_;
    cairo_save(c);
    cairo_rectangle(c, 0, 0, W, 50);
    cairo_clip(c);
    use(Back);
    cairo_paint(c);
    use(Title);
    text(c, name, M, 36, 28, 0, true);
    if (*suffix) {
        double x, y;
        cairo_get_current_point(c, &x, &y);  // right behind the name
        use(Faint);
        text(c, suffix, x - .8, 36, 18, 0, false);
    }
    const double room = *suffix ? 172 : 200;
    cairo_arc(c, W - M - 4, 20, 4, 0, 2 * M_PI);
    if (ok_) rgb(c, .45, .95, .55); else rgb(c, .85, .35, .25);
    cairo_fill(c);
    use(Ink);
    text(c, st1_, W - M - 14, 24, 10, 1, false, room - 10);
    use(Dim);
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
        use(Back);
        cairo_paint(cr_);
        for (Item& k : items_)
            for (size_t r = 0; r < k.roles.size(); r++)
                if (!r || k.roles[r].when()) k.label = k.roles[r].label, k.f = k.roles[r].f, k.def = k.roles[r].def, k.text = k.roles[r].text, k.centred = k.roles[r].centred;
        for (size_t i = 0; i < items_.size(); i++) if (items_[i].page == shown_) paint(items_[i], int(i) == hot_);
        paintStatus();
        if (picking()) paintPicker();
        else if (asking()) paintAsk();
        else if (open_ >= 0) paintMenu();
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
        if (k.page != shown_) continue;
        if (k.kind == Section && !onBack(k, x * s_) && (k.next < 0 || x < k.x + k.w - 24)) continue;
        if (x >= k.x && x < k.x + k.w && y >= k.y && y < k.y + k.h) return int(i);
    }
    return -1;
}

void Panel::hover(float x, float y) {
    if (active_ >= 0 || picking() || asking()) return;
    if (open_ >= 0) {
        if (int r = rowAt(x, y); r != row_) row_ = r, dirtyAll_ = true;
        return;
    }
    int h = at(x, y);
    const bool back = h >= 0 && items_[size_t(h)].kind == Section && onBack(items_[size_t(h)], x);
    if (h == hot_ && back == hotBack_) return;
    hotBack_ = back;
    int old = hot_;
    hot_ = h;
    if (dirtyAll_) return;
    for (int i : {old, h})
        if (i >= 0) { paint(items_[size_t(i)], i == hot_); upload(items_[size_t(i)].y, items_[size_t(i)].h); }
}

bool Panel::press(float x, float y, int clicks) {
    if (picking()) {
        const Item& k = items_[size_t(open_)];
        const float u = x / s_ - M, v = y / s_ - (k.y + k.h + 2);
        if (u >= 0 && u < W - 2 * M && v >= 0 && v < PickH) {
            grab_ = v < SquareH + 11 ? 1 : v < SquareH + 34 ? 2 : 0;
            if (grab_) pickAt(x, y);
        } else open_ = -1, dirtyAll_ = true;
        return true;
    }
    if (asking()) {
        const float v = y / s_ - askTop();
        if (v < 0 || v >= AskH) open_ = -1, dirtyAll_ = true;
        return true;
    }
    if (open_ >= 0) {  // choose, or click elsewhere to close
        int r = rowAt(x, y), menu = open_;
        if (r < 0 || !items_[size_t(menu)].text) open_ = -1;
        dirtyAll_ = true;
        if (r >= 0 && r < int(names_.size())) items_[size_t(menu)].pick(names_[size_t(r)]);
        return true;
    }
    int i = at(x, y);
    if (i < 0) return false;
    Item& k = items_[size_t(i)];
    switch (k.kind) {
    case Section: { const int to = onBack(k, x) ? k.back : k.next; go(leads ? leads(to) : to); break; }
    case Color:
        open_ = i;
        k.get(pick_);
        picked();
        break;
    case Knob:
        active_ = i;
        pulled_ = 0;
        if (clicks < 2 || k.b) return false;
        *k.f = k.def;
        break;
    case Select: {
        int n = int(k.options.size()), d = x / s_ < k.x + 78 + (k.w - 78) * .35f ? n - 1 : 1;
        *k.i = (*k.i + d) % n;
        break;
    }
    case Toggle: *k.b = !*k.b; break;
    case Tab: *k.i = k.nth; break;
    case Area: active_ = i; touched(k, clicks > 1 ? Touch::Twice : Touch::Press, x, y, 0, false); return true;
    case Button: pressed_ = i; k.fn(); break;
    case Menu: {
        names_ = k.list();
        const int all = int(names_.size());
        top_ = 0;
        row_ = -1;
        line_.clear();
        if (k.text) {
            const int is = int(std::find(names_.begin(), names_.end(), k.text()) - names_.begin()) % std::max(1, all);
            const float u = x / s_ - k.x;
            if (const int d = u > k.w - 24 ? 1 : u > 78 && u < 102 ? -1 : 0; d && all) {
                k.pick(names_[size_t((is + d + all) % all)]);
                break;
            }
            top_ = std::clamp(is - 4, 0, std::max(0, all - rowsShown()));
        }
        open_ = i;
        break;
    }
    default: return false;
    }
    dirtyAll_ = true;
    return true;
}

bool Panel::drag(float x, float y, float dy, bool fine) {
    if (grab_) return pickAt(x, y), true;
    if (active_ < 0) return false;
    Item& k = items_[size_t(active_)];
    if (k.kind == Area) return touched(k, Touch::Drag, x, y, 0, fine), true;
    if (k.b) {
        pulled_ += std::abs(dy) / s_;
        if (pulled_ < 4) return true;  // still a click
        if (!*k.b) *k.b = dirtyAll_ = true;
    }
    *k.f = std::clamp(*k.f - dy / s_ / (fine ? 1500.f : 220.f), 0.f, 1.f);
    if (!dirtyAll_) { paint(k, true); upload(k.y, k.h); }
    return true;
}

void Panel::release() {
    if (active_ >= 0 && items_[size_t(active_)].kind == Knob && items_[size_t(active_)].b && pulled_ < 4) *items_[size_t(active_)].b = !*items_[size_t(active_)].b, dirtyAll_ = true;
    if (active_ >= 0 && items_[size_t(active_)].kind == Area) touched(items_[size_t(active_)], Touch::Release, 0, 0, 0, false);
    active_ = -1; grab_ = 0;
}

bool Panel::wheel(float x, float y, float dir, bool fine) {
    if (picking() || asking()) return false;
    if (open_ >= 0) {
        top_ = std::clamp(top_ - int(dir > 0 ? 1 : -1) * (names_.size() > 60 ? 4 : 1), 0, std::max(0, int(names_.size()) - rowsShown()));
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
    } else if (k.kind == Area) return touched(k, Touch::Wheel, x, y, dir, fine), true;
    else return false;
    dirtyAll_ = true;
    return true;
}
