// Tracing paper: a picture lies see-through over the tube, and is traced with lines and curves.
#pragma once
#include "morph.h"
#include "panel.h"
#include <cstdint>
#include <filesystem>
#include <utility>
#include <string>
#include <vector>

class Tracer {
public:
    bool on = false;
    int tool = 0;                         // for new shapes: line, curve
    float opacity = .4f;

    bool load(const std::string& picture, std::string& error);  // brings back what was traced on it before
    bool loaded() const { return !photo_.empty(); }
    const std::string& name() const { return name_; }
    std::vector<Line> lines() const;      // for Path; the longer side of the picture spans -1..1
    bool changed() { return std::exchange(changed_, false); }
    bool empty() const { return shapes_.empty(); }

    // Mouse in window pixels. A click adds a point or takes hold of one; the shape goes on until finish().
    void press(float x, float y, int clicks);
    void move(float x, float y);
    void release();
    void finish();
    bool drawing() const { return open_; }
    bool holding() const { return shape_ >= 0; }
    void undo();
    void clear();

    float unit() const;                   // pixels per 1

    // Over the tube, whose place is given from the window's top left.
    void draw(const Panel&, int fbo, int winH, int x, int y, int w, int h);

private:
    struct Shape { bool curve; std::vector<Dot> p; };
    std::vector<Shape> shapes_;
    bool open_ = false;                   // the last shape is still being drawn
    bool changed_ = false, dirty_ = true, fresh_ = false;
    int shape_ = -1, point_ = -1;         // held by the mouse
    bool moved_ = false;
    Dot mouse_;
    std::vector<uint8_t> photo_;          // premultiplied BGRA
    int pw_ = 0, ph_ = 0;
    std::string name_;
    std::filesystem::path notes_;         // where the shapes are kept
    int x_ = 0, y_ = 0, w_ = 0, h_ = 0;
    std::string seen_;
    unsigned tex_ = 0, prog_ = 0, vao_ = 0;
    Dot from(float x, float y) const;
    bool find(Dot d, int& shape, int& point) const;
    static Line bend(const Shape&);
    void touch() { changed_ = dirty_ = true; }
    void save() const;
};
