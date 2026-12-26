// Front panel: drawn with cairo, shown as a texture beside the tube.
#pragma once
#include <functional>
#include <string>
#include <vector>

typedef struct _cairo cairo_t;
typedef struct _cairo_surface cairo_surface_t;

class Panel {
public:
    static constexpr float W = 300, H = 828;  // layout units

    void section(const char* title);
    void knob(const char* label, float* v, float def, std::function<std::string()> text);
    // A second job for the last knob, while when() holds.
    void alt(const char* label, float* v, float def, std::function<std::string()> text, std::function<bool()> when);
    void select(const char* label, int* v, std::vector<std::string> options, std::function<std::string()> note = {});
    void toggle(const char* label, bool* v);
    void button(const char* label, std::function<void()> fn);
    // Opens a list; pick() gets the chosen name.
    void menu(const char* label, std::function<std::vector<std::string>()> list, std::function<void(const std::string&)> pick);
    void endRow();

    void init();
    void resize(int w, int h);
    void setStatus(const std::string& a, const std::string& b, bool ok);
    void invalidate() { dirtyAll_ = true; }
    void draw(int fbo, int x, int winH);

    // Coordinates in panel pixels. Return true when a setting changed.
    bool press(float x, float y, int clicks);
    bool drag(float dy, bool fine);
    void release();
    bool wheel(float x, float y, float dir, bool fine);
    const char* suffix = "";  // small print after the name
    bool close() { return open_ >= 0 && (open_ = -1, dirtyAll_ = true); }  // an open menu
    void hover(float x, float y);

private:
    enum Kind { Section, Knob, Select, Toggle, Button, Menu };
    struct Role {
        const char* label;
        float* f;
        float def;
        std::function<std::string()> text;
        std::function<bool()> when;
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
    };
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
    float s_ = 1;
    bool dirtyAll_ = true, dirtyStatus_ = true, ok_ = true;
    std::string st1_, st2_;
    cairo_surface_t* surf_ = nullptr;
    cairo_t* cr_ = nullptr;
    unsigned tex_ = 0, prog_ = 0, vao_ = 0;

    int at(float x, float y) const;
    void paint(const Item&, bool hot);
    void paintStatus();
    void upload(float y, float h);
};
