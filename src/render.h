// Films sound files without playing them, as fast as the machine can: the same tube with the same
// settings and text, only that its clock runs on the file.
#pragma once
#include "caption.h"
#include "crt.h"
#include "morph.h"
#include "recorder.h"
#include "settings.h"
#include "shape.h"
#include <deque>
#include <memory>
#include <string>
#include <vector>

class Render {
public:
    // Look, text and drawing are kept as they are now. More files wait their turn.
    void add(const std::vector<std::string>& songs, const Settings&, const Caption&, Morph& drawing);
    void cancel();                        // and forget the rest
    bool active() const { return song_ || !waiting_.empty() || film_.busy(); }
    void run(double seconds);             // call every frame: works for about that long
    void draw(int fbo, int x, int y, int w, int h);  // the picture it is at
    bool result(std::string& text);       // true when there is news
    std::string progress() const;
    bool failed() const { return failed_; }

private:
    struct Job { std::string path; Settings st; Caption text; std::shared_ptr<Morph> drawing; };
    std::deque<Job> waiting_;
    std::unique_ptr<Job> job_;
    std::unique_ptr<Song> song_;
    std::unique_ptr<Crt> crt_;
    Amplifier amp_;
    Sweep sweep_;
    Relief depth_;
    Recorder film_;
    int64_t done_ = 0, frame_ = 0;        // of the song, of the film
    double began_ = 0, took_ = 0;
    std::vector<Frame> sound_, beam_;
    std::vector<Beam> path_;
    std::deque<std::string> news_;
    bool failed_ = false;
    void next();
    void listen();
    void finish(bool keep);
    void ink();
};
