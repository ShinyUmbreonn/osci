// Front panel: drawn with cairo, shown as a texture beside the tube.
#pragma once
#include <functional>
#include <string>
#include <vector>

typedef struct _cairo cairo_t;
typedef struct _cairo_surface cairo_surface_t;

class Panel {
public:
    Panel() { colors(nullptr, nullptr); }
    static constexpr float W = 300, H = 828;  // layout units

    // next, back: the pages that arrows at the right and left end of the line lead to, if any.
    void section(const char* title, int next = -1, int back = -1);
    void page(int n);         // what follows goes on this page
    // A colour as hex code, with a picker. get and set use hue, saturation and value.
    void color(const char* label, std::function<void(float*)> get, std::function<void(const float*)> set);
    // centred: the middle is zero.
    void knob(const char* label, float* v, float def, std::function<std::string()> text, bool centred = false);
    // A second job for the last knob, while when() holds.
    void alt(const char* label, float* v, float def, std::function<std::string()> text, std::function<bool()> when, bool centred = false);
    void select(const char* label, int* v, std::vector<std::string> options, std::function<std::string()> note = {});
    void toggle(const char* label, bool* v);
    void button(const char* label, std::function<void()> fn);
    // Opens a list; pick() gets the chosen name.
    void menu(const char* label, std::function<std::vector<std::string>()> list, std::function<void(const std::string&)> pick);
    // A choice from a long list, by arrows or from the list itself, which stays open.
    void choose(const char* label, std::function<std::vector<std::string>()> list, std::function<std::string()> current,
                std::function<void(const std::string&)> pick);
    // For the knob just added, if its text() needs more than its own value: what it would say at 0..1.
    void says(std::function<std::string(float)> f) { items_.back().says = std::move(f); }
    // One of a few, side by side.
    void tabs(int* v, std::vector<std::string> options);
    // A knob without the dial, for what is mostly turned elsewhere.
    void value(const char* label, float* v, float def, std::function<std::string()> text, bool centred = false);
    // An organ stop: a click pulls it or pushes it in, dragging makes it louder or softer.
    void stop(const char* label, bool* on, float* v, float def, std::function<std::string()> text);
    // Room for a picture that somebody else draws over the panel. Touches come as 0..1 from its bottom left.
    struct Touch { enum { Press, Twice, Drag, Release, Wheel } what; float x, y, d; bool fine; };
    int area(float h, std::function<void(const Touch&)> touch);
    struct Place { int id, x, y, w, h; };  // panel pixels, from the top left
    std::vector<Place> areas() const;      // on this page
    bool popup(Place& p) const;            // what is open on top of everything
    void endRow();
    std::function<int(int)> leads;         // may send the arrows of a section elsewhere
    void show(int page) { if (page != shown_) go(page); }
    int shown() const { return shown_; }

    void init();
    void resize(int w, int h);
    void setStatus(const std::string& a, const std::string& b, bool ok);
    // Panel colours, sRGB; the rest is derived from these two. Null: the stock look.
    void colors(const double* back, const double* accent);
    enum Tone { Back, Well, Key, KeyHot, Rule, Ink, Dim, Title, Accent, OnAccent, KnobTop, KnobHot, KnobLow, Cap, Faint, Tones };
    const double* tone(Tone t) const { return tone_[t]; }
    void invalidate() { dirtyAll_ = true; }
    int width() const { return w_; }
    void draw(int fbo, int x, int winH);

    // Coordinates in panel pixels. Return true when a setting changed.
    bool press(float x, float y, int clicks);
    bool pressRight(float x, float y);    // on a knob: asks for its value
    bool drag(float x, float y, float dy, bool fine);
    void release();
    bool wheel(float x, float y, float dir, bool fine);
    bool picking() const { return open_ >= 0 && items_[size_t(open_)].kind == Color; }
    // Asks for a line of text below the button being pressed; done() runs on Enter.
    void ask(const std::string& suggestion, std::function<void(const std::string&)> done);
    bool asking() const { return open_ >= 0 && (items_[size_t(open_)].kind == Button || items_[size_t(open_)].kind == Knob); }
    bool typing() const { return open_ >= 0; }  // in a menu, letters find a name
    void type(const std::string& s);      // while typing()
    void enter();
    void backspace();
    void key(const std::string& s);       // the same from one place: \r, \b and \x1b are the keys, the rest is text
    bool keyboard = false;                // whether anyone calls type()
    bool pastes = false;
    const int* letters = nullptr;         // letter case: Theme::Title and so on
    std::string cased(const std::string&) const;
    void setFont(const std::string& name, int style) {  // from fontNames(); see Theme::style
        if (name != font_ || style != style_) font_ = name, style_ = style, dirtyAll_ = true;
    }
    std::string look() const {            // differs whenever colours or font do
        return font_ + char('0' + style_) + std::string(reinterpret_cast<const char*>(tone_), sizeof tone_);
    }
    // align: 0 left, .5 centre, 1 right; shrinks to fit maxW
    void text(cairo_t* c, std::string s, double x, double y, double size, double align, bool bold, double maxW = 1e9) const;
    const char* name = "osci";
    const char* suffix = "";  // small print after the name
    bool close() { return open_ >= 0 && (open_ = -1, dirtyAll_ = true); }  // an open menu
    void hover(float x, float y);

private:
    enum Kind { Section, Color, Knob, Select, Toggle, Button, Menu, Tab, Area };
    struct Role {
        const char* label;
        float* f;
        float def;
        std::function<std::string()> text;
        std::function<bool()> when;
        bool centred;
    };
    struct Item {
        Kind kind;
        const char* label;
        float x, y, w, h;
        float* f = nullptr;
        float def = 0;
        int* i = nullptr;
        bool* b = nullptr;
        std::vector<std::string> options;
        std::function<std::string()> text;
        std::function<void()> fn;
        std::vector<Role> roles;  // knobs only: [0] is the everyday one
        std::function<std::vector<std::string>()> list;
        std::function<void(const std::string&)> pick;
        bool centred = false;
        int page = 0, next = -1, back = -1;
        std::function<void(float*)> get;
        std::function<void(const float*)> set;
        std::function<std::string(float)> says;
        bool small = false;               // a value
        int nth = 0;                      // of the tabs, of the areas
        std::function<void(const Touch&)> touch;
    };
    void touched(const Item& k, int what, float x, float y, float d, bool fine) const;
    int areas_ = 0;
    int page_ = 0, shown_ = 0;            // being filled, on view
    double tone_[Tones][3];
    void use(Tone t, double a = 1);
    std::string font_ = "Nunito";
    int style_ = 0;
    // The colour picker, open while open_ is a Color.
    static constexpr float PickH = 196, SquareH = 128;
    float pick_[3]{};
    std::string hex_, line_;
    std::function<void(const std::string&)> done_;
    int pressed_ = -1;
    static constexpr float AskH = 54;
    void paintAsk();
    float askTop() const;
    bool wrong_ = false;                  // what was typed can't be
    std::string shows(Item& k, float x);
    bool fresh_ = true;                   // the next digit starts a new code
    int grab_ = 0;                        // 1: the square, 2: the hue strip
    void paintPicker();
    void pickAt(float x, float y);
    void picked();
    void add(Item k) { k.page = page_; items_.push_back(std::move(k)); }
    static constexpr float RowH = 22;
    static constexpr int MaxRows = 14;
    int open_ = -1, top_ = 0, row_ = -1;  // open menu: item, first row shown, row under the mouse
    std::vector<std::string> names_;
    int rowsShown() const;
    int rowAt(float x, float y) const;    // -1: outside the list
    void paintMenu();
    std::vector<Item> items_;
    float cy_ = 54;
    size_t rowStart_ = 0;
    int w_ = 0, h_ = 0, active_ = -1, hot_ = -1;
    float pulled_ = 0;                    // how far the mouse went since it took a stop
    bool hotBack_ = false;                // of a section's two arrows, the left one
    float s_ = 1;
    bool dirtyAll_ = true, dirtyStatus_ = true, ok_ = true;
    std::string st1_, st2_;
    cairo_surface_t* surf_ = nullptr;
    cairo_t* cr_ = nullptr;
    unsigned tex_ = 0, prog_ = 0, vao_ = 0;

    void go(int page);
    int at(float x, float y) const;
    bool onBack(const Item& k, float x) const { return k.back >= 0 && x / s_ < k.x + 24; }
    void paint(const Item&, bool hot);
    void paintStatus();
    void upload(float y, float h);
};
