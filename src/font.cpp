#include "font.h"
#include <algorithm>
#include <cairo-ft.h>
#include <cstdint>
#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <CoreText/CoreText.h>
#else
#include <fontconfig/fontconfig.h>
#endif

// --- the built-in font. FONTS: the folder's path, from the build
#if defined(__APPLE__)
#define SECTION ".section __TEXT,__const\n"
#define SYMBOL "_"
#define AFTER ".text\n"
#elif defined(_WIN32)
#define SECTION ".section .rdata,\"dr\"\n"
#define SYMBOL ""
#define AFTER ".text\n"
#else
#define SECTION ".pushsection .rodata\n"
#define SYMBOL ""
#define AFTER ".popsection\n"
#endif
#define EMBED(name, file) \
    extern "C" __attribute__((visibility("hidden"))) const unsigned char name[]; \
    __asm__(SECTION ".globl " SYMBOL #name "\n.balign 16\n" SYMBOL #name ":\n.incbin \"" FONTS "/" file "\"\n" AFTER)
EMBED(osciNunitoRegular, "Nunito-Regular.ttf");
EMBED(osciNunitoBold, "Nunito-Bold.ttf");
EMBED(osciNunitoItalic, "Nunito-Italic.ttf");
EMBED(osciNunitoBoldItalic, "Nunito-BoldItalic.ttf");

static const unsigned char* builtIn(int i) {  // 1: bold, 2: italic
    const unsigned char* all[] = {osciNunitoRegular, osciNunitoBold, osciNunitoItalic, osciNunitoBoldItalic};
    return all[i];
}
static unsigned u16(const unsigned char* p) { return unsigned(p[0] << 8 | p[1]); }
static unsigned u32(const unsigned char* p) { return u16(p) << 16 | u16(p + 2); }
static unsigned sizeOf(const unsigned char* f) {  // the end of the last table
    unsigned end = 0;
    for (unsigned i = 0; i < u16(f + 4); i++) end = std::max(end, u32(f + 12 + i * 16 + 8) + u32(f + 12 + i * 16 + 12));
    return (end + 3) & ~3u;
}

// Whether the built-in font has all the letters (all four styles have the same ones).
static bool builtInCovers(const std::string& s) {
    const unsigned char *f = builtIn(0), *cmap = nullptr, *t = nullptr;
    for (unsigned i = 0; i < u16(f + 4); i++)
        if (u32(f + 12 + i * 16) == 0x636D6170) cmap = f + u32(f + 12 + i * 16 + 8);
    for (unsigned i = 0; cmap && i < u16(cmap + 2); i++)
        if (const unsigned char* p = cmap + u32(cmap + 4 + i * 8 + 4); u16(p) == 4) t = p;
    if (!t) return false;
    const unsigned n = u16(t + 6);  // twice the number of segments
    for (size_t i = 0; i < s.size();) {
        const unsigned b = static_cast<unsigned char>(s[i]);
        const size_t len = b < 0x80 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4;
        if (i + len > s.size() || len == 4) return false;
        unsigned c = len == 1 ? b : b & (0x7F >> len);
        for (size_t k = 1; k < len; k++) c = c << 6 | (static_cast<unsigned char>(s[i + k]) & 63);
        i += len;
        if (c <= ' ') continue;
        unsigned k = 0;
        while (k + 2 < n && u16(t + 14 + k) < c) k += 2;
        if (u16(t + 16 + n + k) > c || c == 0xFFFF) return false;
    }
    return true;
}

static cairo_font_face_t* load(int i) {  // FreeType on every system, for the same look
    static FT_Library lib = [] { FT_Library l = nullptr; return FT_Init_FreeType(&l) ? nullptr : l; }();
    FT_Face f = nullptr;
    if (!lib || FT_New_Memory_Face(lib, builtIn(i), FT_Long(sizeOf(builtIn(i))), 0, &f)) return nullptr;
    return cairo_ft_font_face_create_for_ft_face(f, 0);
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
static std::string fontFor(const std::string& s, const std::string& choice) {
    const bool ascii = std::none_of(s.begin(), s.end(), [](char c) { return c & 0x80; });
    if (choice == "vector" && ascii) return "@cairo:";
    const std::string wanted = choice == "vector" || choice == "system" || choice == kDefaultFont ? "" : choice;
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
    if (wanted.empty() && std::none_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) >= 0xE0; })) return name;  // the usual case, quickly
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
        std::erase(v, kDefaultFont);
        v.insert(v.begin(), {kDefaultFont, "vector", "system"});
        return v;
    }();
    return names;
}

void useFont(cairo_t* c, const std::string& text, const std::string& name, bool italic, bool bold) {
    if ((name.empty() || name == kDefaultFont) && builtInCovers(text)) {
        static cairo_font_face_t* const faces[] = {load(0), load(1), load(2), load(3)};
        if (cairo_font_face_t* f = faces[(bold ? 1 : 0) + (italic ? 2 : 0)]; f && !cairo_font_face_status(f)) {
            cairo_set_font_face(c, f);
            cairo_font_options_t* o = cairo_font_options_create();  // even spacing at small sizes
            cairo_font_options_set_hint_metrics(o, CAIRO_HINT_METRICS_OFF);
            cairo_font_options_set_hint_style(o, CAIRO_HINT_STYLE_SLIGHT);
            cairo_set_font_options(c, o);
            cairo_font_options_destroy(o);
            return;
        }
    }
    cairo_select_font_face(c, fontFor(text, name).c_str(), italic ? CAIRO_FONT_SLANT_ITALIC : CAIRO_FONT_SLANT_NORMAL, bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
}
