#include "caption.h"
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
#if defined(__linux__)
#include <fontconfig/fontconfig.h>
#elif defined(__APPLE__)
#include <CoreText/CoreText.h>
#endif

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
          << look.color[0] << ' ' << look.color[1] << ' ' << look.color[2] << '\n' << look.font << '\n' << text_;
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
        std::getline(f, k.font);
        k.style = std::clamp(k.style, 0, 3);
        for (float* v : {&k.bright, &k.tilt, &k.color[0], &k.color[1], &k.color[2]}) *v = std::isfinite(*v) ? std::clamp(*v, 0.f, 1.f) : .5f;
        look = k;
    } else look.size = k.size;
    set(std::string(std::istreambuf_iterator<char>(f), {}));
}

#if defined(_WIN32)
static bool covers(const std::string& font, const std::string& text) {
    auto wide = [](const std::string& s) {
        std::wstring w(s.size() + 1, 0);
        w.resize(size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size()))));
        return w;
    };
    std::wstring t = wide(text);
    std::erase_if(t, [](wchar_t c) { return c <= L' ' || (c >= 0xD800 && c < 0xE000); });
    if (t.empty()) return true;
    HDC dc = CreateCompatibleDC(nullptr);
    HFONT f = CreateFontW(-32, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, 0, 0, wide(font).c_str());
    HGDIOBJ old = SelectObject(dc, f);
    std::vector<WORD> glyphs(t.size());
    const bool ok = GetGlyphIndicesW(dc, t.data(), int(t.size()), glyphs.data(), GGI_MARK_NONEXISTING_GLYPHS) != GDI_ERROR;
    SelectObject(dc, old);
    DeleteObject(f);
    DeleteDC(dc);
    return !ok || std::find(glyphs.begin(), glyphs.end(), WORD(0xFFFF)) == glyphs.end();
}
#elif defined(__APPLE__)
static bool covers(const std::string& font, const std::string& text) {
    std::string t = text;
    std::erase_if(t, [](char c) { return c == '\n' || c == ' '; });
    CFStringRef name = CFStringCreateWithCString(nullptr, font.c_str(), kCFStringEncodingUTF8), s = CFStringCreateWithCString(nullptr, t.c_str(), kCFStringEncodingUTF8);
    bool ok = true;
    if (name && s && CFStringGetLength(s)) {
        const void *key = kCTFontFamilyNameAttribute, *value = name;
        CFDictionaryRef d = CFDictionaryCreate(nullptr, &key, &value, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CTFontDescriptorRef q = CTFontDescriptorCreateWithAttributes(d);
        CTFontRef f = CTFontCreateWithFontDescriptor(q, 32, nullptr);
        std::vector<UniChar> c(size_t(CFStringGetLength(s)));
        std::vector<CGGlyph> g(c.size());
        CFStringGetCharacters(s, CFRangeMake(0, CFIndex(c.size())), c.data());
        ok = CTFontGetGlyphsForCharacters(f, c.data(), g.data(), CFIndex(c.size()));
        CFRelease(f);
        CFRelease(q);
        CFRelease(d);
    }
    if (s) CFRelease(s);
    if (name) CFRelease(name);
    return ok;
}
#endif

// cairo's simple text calls draw boxes for letters the font lacks, so pick one that has them.
std::string fontFor(const std::string& s, const std::string& choice) {
    const bool ascii = std::none_of(s.begin(), s.end(), [](char c) { return c & 0x80; });
    if (choice == "vector" && ascii) return "@cairo:";
    const std::string wanted = choice == "vector" || choice == "default" ? "" : choice;
#if defined(_WIN32) || defined(__APPLE__)
    if (!wanted.empty() && covers(wanted, s)) return wanted;
    bool han = false, kana = false, hangul = false;
    for (size_t i = 0; i + 2 < s.size(); i++) {
        auto b = [&](size_t k) { return unsigned(static_cast<unsigned char>(s[i + k])); };
        if ((b(0) & 0xF0) != 0xE0) continue;
        const unsigned c = (b(0) & 15) << 12 | (b(1) & 63) << 6 | (b(2) & 63);
        kana |= (c >= 0x3000 && c < 0x3100) || (c >= 0xFF00 && c < 0xFFF0);
        han |= c >= 0x3400 && c < 0xA000;
        hangul |= c >= 0xAC00 && c < 0xD7B0;
    }
#ifdef _WIN32
    return hangul ? "Malgun Gothic" : kana ? "Yu Gothic UI" : han ? "Microsoft YaHei" : "Segoe UI";
#else
    return hangul ? "Apple SD Gothic Neo" : kana ? "Hiragino Sans" : han ? "PingFang SC" : "Helvetica Neue";
#endif
#else
    std::string name = "Noto Sans";
    FcPattern* p = FcPatternCreate();
    FcCharSet* set = FcCharSetCreate();
    auto* at = reinterpret_cast<const FcChar8*>(s.data());
    for (int left = int(s.size()), n; left > 0; at += n, left -= n) {
        FcChar32 c;
        if ((n = FcUtf8ToUcs4(at, &c, left)) <= 0) break;
        if (c > ' ') FcCharSetAddChar(set, c);
    }
    if (!wanted.empty()) FcPatternAddString(p, FC_FAMILY, reinterpret_cast<const FcChar8*>(wanted.c_str()));
    FcPatternAddString(p, FC_FAMILY, reinterpret_cast<const FcChar8*>(name.c_str()));
    FcPatternAddInteger(p, FC_WEIGHT, FC_WEIGHT_BOLD);
    FcPatternAddCharSet(p, FC_CHARSET, set);
    FcConfigSubstitute(nullptr, p, FcMatchPattern);
    FcDefaultSubstitute(p);
    FcResult r;
    if (FcPattern* m = FcFontMatch(nullptr, p, &r)) {
        FcChar8* f = nullptr;
        if (FcPatternGetString(m, FC_FAMILY, 0, &f) == FcResultMatch) name = reinterpret_cast<const char*>(f);
        FcPatternDestroy(m);
    }
    FcCharSetDestroy(set);
    FcPatternDestroy(p);
    return name;
#endif
}

const std::vector<std::string>& fontNames() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> v;
#if defined(_WIN32)
        LOGFONTW f{};
        f.lfCharSet = DEFAULT_CHARSET;
        HDC dc = GetDC(nullptr);
        EnumFontFamiliesExW(dc, &f, [](const LOGFONTW* l, const TEXTMETRICW*, DWORD kind, LPARAM to) -> int {
            char b[LF_FACESIZE * 4];
            if (kind == TRUETYPE_FONTTYPE && l->lfFaceName[0] != L'@' && WideCharToMultiByte(CP_UTF8, 0, l->lfFaceName, -1, b, sizeof b, nullptr, nullptr) > 1)
                reinterpret_cast<std::vector<std::string>*>(to)->push_back(b);
            return 1;
        }, reinterpret_cast<LPARAM>(&v), 0);
        ReleaseDC(nullptr, dc);
#elif defined(__APPLE__)
        CFArrayRef all = CTFontManagerCopyAvailableFontFamilyNames();
        for (CFIndex i = 0; all && i < CFArrayGetCount(all); i++) {
            char b[256];
            if (CFStringGetCString(static_cast<CFStringRef>(CFArrayGetValueAtIndex(all, i)), b, sizeof b, kCFStringEncodingUTF8) && b[0] != '.') v.push_back(b);
        }
        if (all) CFRelease(all);
#else
        FcPattern* p = FcPatternCreate();
        FcObjectSet* want = FcObjectSetBuild(FC_FAMILY, nullptr);
        FcFontSet* all = FcFontList(nullptr, p, want);
        for (int i = 0; all && i < all->nfont; i++) {
            FcChar8* f = nullptr;
            if (FcPatternGetString(all->fonts[i], FC_FAMILY, 0, &f) == FcResultMatch) v.push_back(reinterpret_cast<const char*>(f));
        }
        if (all) FcFontSetDestroy(all);
        FcObjectSetDestroy(want);
        FcPatternDestroy(p);
#endif
        auto lower = [](std::string t) { for (char& c : t) if (c >= 'A' && c <= 'Z') c = char(c + 32); return t; };
        std::sort(v.begin(), v.end(), [&](auto& a, auto& b) { return std::pair(lower(a), a) < std::pair(lower(b), b); });
        v.erase(std::unique(v.begin(), v.end()), v.end());
        v.insert(v.begin(), {"default", "vector"});
        return v;
    }();
    return names;
}

void Caption::ink(float* rgb) const {
    double c[3];
    rgbOf(look.color, c);
    for (int i = 0; i < 3; i++) rgb[i] = .085f * std::pow(10.f, (look.bright - .5f) * 2.4f) * float(std::pow(c[i], 2.2));
}

void Caption::paint() {
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, W, H);
    cairo_t* c = cairo_create(s);
    std::vector<std::string> lines(1);
    for (char k : text_)
        if (k == '\n') lines.emplace_back();
        else lines.back() += k;
    cairo_select_font_face(c, fontFor(text_, look.font).c_str(), look.style >= 2 ? CAIRO_FONT_SLANT_ITALIC : CAIRO_FONT_SLANT_NORMAL,
                           look.style % 2 ? CAIRO_FONT_WEIGHT_NORMAL : CAIRO_FONT_WEIGHT_BOLD);
    // Size 1 fills the width, up to a limit; long names come out smaller.
    cairo_set_font_size(c, 100);
    double wide = 1;
    cairo_text_extents_t e;
    for (auto& l : lines) cairo_text_extents(c, l.c_str(), &e), wide = std::max(wide, e.x_advance);
    const double size = std::min({170., 100 * W * .84 / wide, H * .8 / (1.2 * double(lines.size()))}) * scaleOf(look.size);
    cairo_set_font_size(c, size);
    cairo_translate(c, x_ * W, y_ * H);
    cairo_rotate(c, (look.tilt - .5) * M_PI);
    cairo_set_line_width(c, std::max(3., size * .035));
    cairo_set_line_join(c, CAIRO_LINE_JOIN_ROUND);
    double y = -.6 * size * double(lines.size()) + .95 * size, x = 0;
    for (auto& l : lines) {
        cairo_text_extents(c, l.c_str(), &e);
        x = -e.x_advance / 2;
        cairo_set_source_rgb(c, 1, 0, 0);
        cairo_move_to(c, x, y);
        if (look.outline) {
            cairo_text_path(c, l.c_str());
            cairo_stroke(c);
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
