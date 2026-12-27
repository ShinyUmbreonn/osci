#include "tracer.h"
#include "crt.h"
#include "gl.h"
#include "platform.h"
#include <algorithm>
#include <cairo.h>
#include <cmath>
#include <fstream>
#include <locale>
#include <sstream>
#include <utility>
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_WINDOWS_UTF8
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wreturn-local-addr"
#include "../third/stb_image.h"
#pragma GCC diagnostic pop

namespace fs = std::filesystem;

static const char* kFs = R"(#version 410 core
in vec2 uv; out vec4 o; uniform sampler2D t;
void main(){ o = texture(t, vec2(uv.x,1.-uv.y)); }
)";

bool Tracer::load(const std::string& path, std::string& error) {
    int x, y, n;
    if (!stbi_info(path.c_str(), &x, &y, &n)) { error = "osci can't read that picture (png, jpg, bmp and gif work)"; return false; }
    if (int64_t(x) * y > 120'000'000) { error = "that picture is too big"; return false; }
    uint8_t* d = stbi_load(path.c_str(), &x, &y, &n, 4);
    if (!d) { error = "the picture is damaged"; return false; }
    const double k = std::min(1., 1600. / std::max(x, y));
    pw_ = std::max(1, int(x * k));
    ph_ = std::max(1, int(y * k));
    photo_.resize(size_t(pw_) * size_t(ph_) * 4);
    uint64_t sum = 14695981039346656037u;  // recognises the picture, wherever it is kept
    for (size_t i = 0; i < size_t(x) * size_t(y) * 4; i++) sum = (sum ^ d[i]) * 1099511628211u;
    for (int v = 0; v < ph_; v++) for (int u = 0; u < pw_; u++) {
        const int x0 = int(int64_t(u) * x / pw_), x1 = std::max(x0 + 1, int(int64_t(u + 1) * x / pw_)), y0 = int(int64_t(v) * y / ph_), y1 = std::max(y0 + 1, int(int64_t(v + 1) * y / ph_));
        unsigned c[4]{}, m = unsigned((x1 - x0) * (y1 - y0));
        for (int b = y0; b < y1; b++) for (int a = x0; a < x1; a++) {
            const uint8_t* q = d + (size_t(b) * size_t(x) + size_t(a)) * 4;
            for (int i = 0; i < 3; i++) c[i] += unsigned(q[i]) * q[3] / 255;
            c[3] += q[3];
        }
        uint8_t* o = &photo_[(size_t(v) * size_t(pw_) + size_t(u)) * 4];
        o[0] = uint8_t(c[2] / m); o[1] = uint8_t(c[1] / m); o[2] = uint8_t(c[0] / m); o[3] = uint8_t(c[3] / m);
    }
    stbi_image_free(d);
    auto stem = fs::path(std::u8string(path.begin(), path.end())).stem().u8string();
    name_.assign(stem.begin(), stem.end());
    char id[24];
    snprintf(id, sizeof id, "%016llx", static_cast<unsigned long long>(sum));
    notes_ = configDir() / "traces" / id;
    shapes_.clear();
    open_ = false;
    shape_ = -1;
    std::ifstream f(notes_);
    for (std::string line; std::getline(f, line);) {
        std::istringstream s(line);
        s.imbue(std::locale::classic());
        Shape k{};
        s >> k.curve;
        for (Dot p; s >> p.x >> p.y;) if (std::isfinite(p.x + p.y)) k.p.push_back(p);
        if (!k.p.empty()) shapes_.push_back(std::move(k));
    }
    fresh_ = true;
    touch();
    return true;
}

void Tracer::save() const {
    if (notes_.empty()) return;
    std::error_code ec;
    if (shapes_.empty()) { fs::remove(notes_, ec); return; }
    fs::create_directories(notes_.parent_path(), ec);
    std::ofstream f(notes_);
    f.imbue(std::locale::classic());
    for (auto& k : shapes_) {
        f << k.curve;
        for (Dot d : k.p) f << ' ' << d.x << ' ' << d.y;
        f << '\n';
    }
}

float Tracer::unit() const { return !w_ ? 1 : .5f * std::min(float(w_) * .8f / float(pw_), float(h_) * .8f / float(ph_)) * float(std::max(pw_, ph_)); }
Dot Tracer::from(float x, float y) const {
    const float u = std::max(1.f, unit());
    return {(x - float(x_) - float(w_) / 2) / u, -(y - float(y_) - float(h_) / 2) / u};
}
bool Tracer::find(Dot d, int& shape, int& point) const {
    float close = 9 / std::max(1.f, unit());
    if (h_ > 1200) close *= 1.6f;
    bool hit = false;
    for (int i = int(shapes_.size()) - 1; i >= 0; i--)
        for (int k = 0; k < int(shapes_[size_t(i)].p.size()); k++) {
            const Dot p = shapes_[size_t(i)].p[size_t(k)];
            if (float e = std::hypot(p.x - d.x, p.y - d.y); e < close) close = e, shape = i, point = k, hit = true;
        }
    return hit;
}

void Tracer::press(float x, float y, int clicks) {
    if (!loaded()) return;
    mouse_ = from(x, y);
    moved_ = false;
    if (clicks > 1 && open_) { finish(); return; }  // the first click already placed the point
    if (find(mouse_, shape_, point_)) return;       // hold it; release() tells a click from a drag
    shape_ = -1;
    if (!open_) shapes_.push_back({tool == 1, {}}), open_ = true;
    shapes_.back().p.push_back(mouse_);
    touch();
}

void Tracer::move(float x, float y) {
    const Dot d = from(x, y);
    if (shape_ >= 0 && shape_ < int(shapes_.size())) {
        if (!moved_ && std::hypot(d.x - mouse_.x, d.y - mouse_.y) * unit() < 4) return;
        moved_ = true;
        // Points that lie on each other stay together.
        const Dot was = shapes_[size_t(shape_)].p[size_t(point_)];
        for (auto& k : shapes_) for (Dot& p : k.p) if (p.x == was.x && p.y == was.y) p = d;
        changed_ = true;
    }
    mouse_ = d;
    dirty_ = true;
}

void Tracer::release() {
    if (shape_ < 0) return;
    const int s = std::exchange(shape_, -1);
    if (moved_) { if (!open_) save(); return; }
    // A click on a point: start there, connect to it, or end on it.
    const Dot d = shapes_[size_t(s)].p[size_t(point_)];
    if (!open_) shapes_.push_back({tool == 1, {d}}), open_ = true;
    else {
        auto& p = shapes_.back().p;
        const bool own = s == int(shapes_.size()) - 1, last = own && point_ == int(p.size()) - 1;
        if (last) finish();
        else {
            p.push_back(d);
            if (own && point_ == 0) finish();  // round and closed
        }
    }
    touch();
}

void Tracer::finish() {
    if (!open_) return;
    open_ = false;
    save();
    touch();
}
void Tracer::undo() {
    shape_ = -1;
    if (shapes_.empty()) return;
    shapes_.back().p.pop_back();
    if (shapes_.back().p.empty()) shapes_.pop_back(), open_ = false;
    save();
    touch();
}
void Tracer::clear() {
    shapes_.clear();
    open_ = false;
    shape_ = -1;
    save();
    touch();
}

// A smooth curve through all the points (Catmull and Rom, centripetal: no loops of its own).
Line Tracer::bend(const Shape& k) {
    const auto& p = k.p;
    if (!k.curve || p.size() < 3) return p;
    const bool ring = p.front().x == p.back().x && p.front().y == p.back().y;
    const long n = long(p.size());
    auto get = [&](long i) -> Dot {
        if (i < 0) return ring ? p[size_t(n - 2)] : Dot{2 * p[0].x - p[1].x, 2 * p[0].y - p[1].y};
        if (i >= n) return ring ? p[1] : Dot{2 * p[size_t(n - 1)].x - p[size_t(n - 2)].x, 2 * p[size_t(n - 1)].y - p[size_t(n - 2)].y};
        return p[size_t(i)];
    };
    Line out;
    for (long i = 0; i + 1 < n; i++) {
        const Dot q[4] = {get(i - 1), get(i), get(i + 1), get(i + 2)};
        float t[4] = {0};
        for (int j = 1; j < 4; j++) t[j] = t[j - 1] + std::max(1e-4f, std::sqrt(std::hypot(q[j].x - q[j - 1].x, q[j].y - q[j - 1].y)));
        const int steps = std::clamp(int(std::hypot(q[2].x - q[1].x, q[2].y - q[1].y) * 80), 6, 60);
        for (int s = 0; s < steps; s++) {
            const float u = t[1] + (t[2] - t[1]) * float(s) / float(steps);
            auto mix = [&](Dot a, Dot b, float t0, float t1) { const float v = (u - t0) / (t1 - t0); return Dot{a.x + (b.x - a.x) * v, a.y + (b.y - a.y) * v}; };
            const Dot a = mix(q[0], q[1], t[0], t[1]), b = mix(q[1], q[2], t[1], t[2]), c = mix(q[2], q[3], t[2], t[3]);
            out.push_back(mix(mix(a, b, t[0], t[2]), mix(b, c, t[1], t[3]), t[1], t[2]));
        }
    }
    out.push_back(p.back());
    return out;
}

std::vector<Line> Tracer::lines() const {
    std::vector<Line> v;
    for (auto& k : shapes_) v.push_back(bend(k));
    return v;
}

void Tracer::draw(const Panel& panel, int fbo, int winH, int x, int y, int w, int h) {
    if (!prog_) {
        prog_ = buildProgram(kFullscreenVs, kFs);
        glGenVertexArrays(1, &vao_);
        glGenTextures(1, &tex_);
    }
    x_ = x; y_ = y; w_ = w; h_ = h;
    std::string key = std::to_string(w) + ' ' + std::to_string(h) + ' ' + std::to_string(opacity) + panel.look();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_);
    if (dirty_ || fresh_ || key != seen_) {
        seen_ = key;
        dirty_ = fresh_ = false;
        cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
        cairo_t* c = cairo_create(surface);
        const float u = unit(), thick = std::max(1.f, float(h) / 700);
        cairo_translate(c, w / 2., h / 2.);
        cairo_surface_t* photo = cairo_image_surface_create_for_data(photo_.data(), CAIRO_FORMAT_ARGB32, pw_, ph_, pw_ * 4);
        cairo_save(c);
        const double k = 2. * u / std::max(pw_, ph_);
        cairo_scale(c, k, k);
        cairo_set_source_surface(c, photo, -pw_ / 2., -ph_ / 2.);
        cairo_paint_with_alpha(c, opacity);
        cairo_restore(c);
        cairo_surface_destroy(photo);
        const double* a = panel.tone(Panel::Accent);
        cairo_set_line_cap(c, CAIRO_LINE_CAP_ROUND);
        cairo_set_line_join(c, CAIRO_LINE_JOIN_ROUND);
        auto stroke = [&](const Line& l, double alpha) {
            for (Dot d : l) cairo_line_to(c, d.x * u, -d.y * u);
            cairo_set_source_rgba(c, 0, 0, 0, .55 * alpha);  // to stand out on any picture
            cairo_set_line_width(c, 4.5 * thick);
            cairo_stroke_preserve(c);
            cairo_set_source_rgba(c, a[0], a[1], a[2], alpha);
            cairo_set_line_width(c, 2.2 * thick);
            cairo_stroke(c);
        };
        for (auto& s : shapes_) stroke(bend(s), 1);
        int hs = -1, hp = -1;
        const bool over = find(mouse_, hs, hp);
        if (open_ && shape_ < 0) {  // where the next click would lead
            Shape next = shapes_.back();
            next.p.push_back(over ? shapes_[size_t(hs)].p[size_t(hp)] : mouse_);
            if (next.p.size() > 1) stroke(bend(next), .45);
        }
        for (size_t i = 0; i < shapes_.size(); i++) for (size_t j = 0; j < shapes_[i].p.size(); j++) {
            const Dot d = shapes_[i].p[j];
            const bool hot = over && int(i) == hs && int(j) == hp;
            cairo_new_sub_path(c);
            cairo_arc(c, d.x * u, -d.y * u, (hot ? 6.5 : 3.6) * thick, 0, 2 * M_PI);
            cairo_set_source_rgb(c, 1, 1, 1);
            cairo_fill_preserve(c);
            cairo_set_source_rgb(c, a[0] * .6, a[1] * .6, a[2] * .6);
            cairo_set_line_width(c, 1.3 * thick);
            cairo_stroke(c);
        }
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
    glViewport(x, winH - y - h, w, h);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(prog_);
    glUniform1i(glGetUniformLocation(prog_, "t"), 0);
    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glDisable(GL_BLEND);
}
