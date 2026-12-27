#include "caption.h"
#include "crt.h"
#include "font.h"
#include "gl.h"
#include "platform.h"
#include "settings.h"
#include <algorithm>
#include <cairo.h>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <locale>
#include <sstream>
#include <vector>

namespace fs = std::filesystem;

static fs::path file() { return configDir() / "text"; }
static long long stampOf() {
    std::error_code ec;
    auto t = fs::last_write_time(file(), ec);
    return ec ? 0 : (long long)t.time_since_epoch().count();
}

// Whole characters of valid UTF-8, without control codes other than line breaks: cairo
// refuses to draw anything after a bad byte.
static std::string clean(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const size_t n = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
        bool ok = n && i + n <= s.size();
        for (size_t k = 1; ok && k < n; k++) ok = (static_cast<unsigned char>(s[i + k]) & 0xC0) == 0x80;
        if (!ok) { i++; continue; }
        if (c == '\t') out += ' ';
        else if (c == '\n' || (c >= 0x20 && c != 0x7F)) out.append(s, i, n);
        i += n;
    }
    return out;
}

void Caption::set(const std::string& s) {
    text_.clear();
    type(s);
}
void Caption::type(const std::string& s) {
    const std::string t = clean(s);
    if (text_.size() + t.size() <= 400) text_ += t;
    dirty_ = true;
}
void Caption::backspace() {
    while (!text_.empty() && (static_cast<unsigned char>(text_.back()) & 0xC0) == 0x80) text_.pop_back();
    if (!text_.empty()) text_.pop_back();
    dirty_ = true;
}
void Caption::move(float dx, float dy) {
    x_ = std::clamp(x_ + dx, 0.f, 1.f);
    y_ = std::clamp(y_ + dy, 0.f, 1.f);
    dirty_ = true;
}
void Caption::grow(float steps) {
    look.size = std::clamp(look.size + steps * .018f, 0.f, 1.f);
}

void Caption::sync() {
    if (typing) { wasTyping_ = true; return; }
    if (wasTyping_) {
        wasTyping_ = false;
        dirty_ = true;
        std::error_code ec;
        fs::create_directories(file().parent_path(), ec);
        fs::path tmp = file();
        tmp += ".new";
        std::ofstream f(tmp, std::ios::binary);
        f.imbue(std::locale::classic());
        f << x_ << ' ' << y_ << ' ' << scaleOf(look.size) << ' ' << look.style << ' ' << look.outline << ' ' << look.bright << ' ' << look.tilt << ' '
          << look.color[0] << ' ' << look.color[1] << ' ' << look.color[2] << ' ' << look.glow << '\n' << look.font << '\n' << text_;
        f.close();
        if (f) fs::rename(tmp, file(), ec);
        stamp_ = stampOf();
        return;
    }
    const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (t < next_) return;
    next_ = t + .25;
    const long long s = stampOf();
    if (!s || s == stamp_) return;
    std::ifstream f(file(), std::ios::binary);
    std::string line;
    std::getline(f, line);
    std::istringstream head(line);
    head.imbue(std::locale::classic());
    float x, y, z;
    if (!(head >> x >> y >> z)) return;
    stamp_ = s;
    x_ = std::clamp(x, 0.f, 1.f);
    y_ = std::clamp(y, 0.f, 1.f);
    Look k;
    k.size = std::clamp(std::log(std::max(z, .15f) / .15f) / std::log(26.667f), 0.f, 1.f);
    if (head >> k.style >> k.outline >> k.bright >> k.tilt >> k.color[0] >> k.color[1] >> k.color[2]) {  // older files stop at the size
        if (!(head >> k.glow)) k.glow = 0;
        k.glow = std::clamp(k.glow, 0, 2);
        std::getline(f, k.font);
        k.style = std::clamp(k.style, 0, 3);
        for (float* v : {&k.bright, &k.tilt, &k.color[0], &k.color[1], &k.color[2]}) *v = std::isfinite(*v) ? std::clamp(*v, 0.f, 1.f) : .5f;
        look = k;
    } else look.size = k.size;
    set(std::string(std::istreambuf_iterator<char>(f), {}));
}

void Caption::ink(float* rgb, int phosphor) const {
    if (look.glow == 1) {
        beamColor(phosphor, rgb);
        for (int i = 0; i < 3; i++) rgb[i] *= .9f * std::pow(10.f, (look.bright - .5f) * 2.4f);
        return;
    }
    double c[3];
    rgbOf(look.color, c);
    for (int i = 0; i < 3; i++) rgb[i] = (look.glow ? .9f : .085f) * std::pow(10.f, (look.bright - .5f) * 2.4f) * float(std::pow(c[i], 2.2));
}

void Caption::paint() {
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, W, H);
    cairo_t* c = cairo_create(s);
    std::vector<std::string> lines(1);
    for (char k : text_)
        if (k == '\n') lines.emplace_back();
        else lines.back() += k;
    useFont(c, text_, look.font, look.style >= 2, look.style % 2 == 0);
    // Size 1 fills the width, up to a limit; long names come out smaller.
    cairo_set_font_size(c, 100);
    double wide = 1;
    cairo_text_extents_t e;
    for (auto& l : lines) cairo_text_extents(c, l.c_str(), &e), wide = std::max(wide, e.x_advance);
    const double size = std::min({170., 100 * W * .84 / wide, H * .8 / (1.2 * double(lines.size()))}) * scaleOf(look.size);
    cairo_set_font_size(c, size);
    cairo_translate(c, x_ * W, y_ * H);
    cairo_rotate(c, (look.tilt - .5) * M_PI);
    cairo_set_line_width(c, std::max(4., size * .055));
    cairo_set_line_join(c, CAIRO_LINE_JOIN_ROUND);
    double y = -.6 * size * double(lines.size()) + .95 * size, x = 0;
    for (auto& l : lines) {
        cairo_text_extents(c, l.c_str(), &e);
        x = -e.x_advance / 2;
        cairo_set_source_rgb(c, 1, 0, 0);
        cairo_move_to(c, x, y);
        if (look.outline) {
            cairo_text_path(c, l.c_str());
            cairo_stroke_preserve(c);
            cairo_set_source_rgb(c, 0, 0, 0);  // only the outer half: strokes of a letter may overlap
            cairo_fill(c);
        } else cairo_show_text(c, l.c_str());
        x += e.x_advance;
        y += 1.2 * size;
    }
    cairo_set_operator(c, CAIRO_OPERATOR_ADD);
    cairo_set_source_rgb(c, 0, 1, 0);
    cairo_rectangle(c, x + size * .06, y - 1.2 * size - size * .76, std::max(4., size * .05), size * .9);
    cairo_fill(c);
    cairo_surface_flush(s);

    if (!tex_) glGenTextures(1, &tex_);
    glBindTexture(GL_TEXTURE_2D, tex_);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, cairo_image_surface_get_stride(s) / 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_BGRA, GL_UNSIGNED_BYTE, cairo_image_surface_get_data(s));
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    cairo_destroy(c);
    cairo_surface_destroy(s);
}

unsigned Caption::texture() {
    if (text_.empty() && !typing) return 0;
    if (dirty_ || !tex_ || look != drawn_) paint(), drawn_ = look;
    dirty_ = false;
    return tex_;
}

void Caption::drop() {
    if (tex_) glDeleteTextures(1, &tex_);
    tex_ = 0;
}
