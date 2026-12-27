#include "render.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <utility>

namespace fs = std::filesystem;
static double ticks() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

void Render::add(const std::vector<std::string>& songs, const Settings& st, const Caption& text, Morph& drawing) {
    auto d = std::make_shared<Morph>();
    d->like(drawing);
    for (auto& s : songs) {
        waiting_.push_back({s, st, text.copy(), d});
        waiting_.back().st.zoom = 1;
    }
}

void Render::cancel() {
    waiting_.clear();
    if (song_) finish(false);
}

void Render::finish(bool keep) {
    film_.stop(keep);
    took_ = ticks() - began_;
    song_.reset();
    job_->text.drop();
}

void Render::next() {
    job_ = std::make_unique<Job>(std::move(waiting_.front()));
    waiting_.pop_front();
    std::string error;
    const std::string name = fs::path(job_->path).stem().string();
    song_ = std::make_unique<Song>();
    if (!song_->open(job_->path, job_->drawing.get(), false, error) || !film_.start(song_->rate(), error, name)) {
        song_.reset();
        news_.push_back(name + ": " + error);
        failed_ = true;
        return;
    }
    if (!crt_) crt_ = std::make_unique<Crt>(), crt_->init();
    crt_->resize(Recorder::W, Recorder::H);
    crt_->newTube();
    amp_ = {};
    sweep_ = {};
    depth_ = {};
    done_ = frame_ = 0;
    began_ = ticks();
}

void Render::ink() {
    crt_->caption = job_->text.texture();
    job_->text.ink(crt_->ink, job_->st.phosphor);
    crt_->inkGlows = job_->text.look.glow;
}

void Render::run(double seconds) {
    const double until = ticks() + seconds;
    do {
        if (!song_) {
            if (waiting_.empty() || film_.busy()) return;  // the last film is still being put together
            listen();  // before it is forgotten
            next();
            if (!song_) return;
        }
        const Settings& st = job_->st;
        const int rate = song_->rate();
        // Exactly the sound of one picture.
        const int64_t to = ((frame_ + 1) * rate + Recorder::Fps - 1) / Recorder::Fps;
        sound_.clear();
        beam_.clear();
        const size_t n = song_->read(size_t(to - done_), sound_, beam_);
        if (!n) { finish(true); continue; }
        done_ += int64_t(n);
        frame_++;
        const double dt = double(n) / rate;
        const AmpSettings a = st.amp();
        path_.clear();
        amp_.run(beam_, rate * song_->over(), dt, a, path_);
        if (st.timeMode()) sweep_.run(path_, dt, st.secPerDiv(), st.mode == 2, a.posY);
        else if (st.solid()) depth_.run(path_, dt, st.depth * 4, std::abs(st.spin - .5f) < .02f ? 0 : (st.spin - .5f) * 5);
        ink();
        crt_->step(path_, float(dt), st.crt());
        if (!film_.push(sound_, 1, [&](int fbo) { crt_->draw(fbo, 0, 0, Recorder::W, Recorder::H, st.crt(), false); })) finish(true);
    } while (ticks() < until);
}

void Render::draw(int fbo, int x, int y, int w, int h) {
    if (!song_ || !crt_) return;
    ink();
    crt_->draw(fbo, x, y, w, h, job_->st.crt(), false);
}

void Render::listen() {
    std::string s;
    if (!film_.result(s)) return;
    if (s.rfind("saved", 0) == 0) {
        char b[64];
        snprintf(b, sizeof b, " (%.0fx speed)", double(done_) / std::max(1e-3, took_) / std::max(1, film_.rate()));
        s += b;
    } else failed_ = true;
    news_.push_back(s);
}

bool Render::result(std::string& text) {
    listen();
    if (news_.empty()) return false;
    text = news_.front();
    news_.pop_front();
    return true;
}

std::string Render::progress() const {
    if (!song_) return active() ? "rendering, almost done" : "";
    char b[96];
    const double t = std::max(.1, ticks() - began_), s = double(done_) / song_->rate();
    snprintf(b, sizeof b, "rendering %.0f %%   %.0fx speed", 100. * double(done_) / double(song_->frames()), s / t);
    return b + (waiting_.empty() ? std::string() : ", " + std::to_string(waiting_.size()) + " more");
}
