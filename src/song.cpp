// Sound files that draw: read ahead of time, and written.
#include "morph.h"
#include "wire.h"
#include <algorithm>
#include <cmath>
#include <sndfile.h>
#include <thread>

Song::~Song() {
    work_.clear();  // waits for them
    if (file_) sf_close(file_);
}

bool Song::open(const std::string& path, Morph* drawing, bool file, std::string& error) {
    SF_INFO in{};
    file_ = sf_open(path.c_str(), SFM_READ, &in);
    if (!file_) { error = "can't read that song"; return false; }
    if (in.channels < 1 || in.channels > 64 || in.samplerate < 4000 || in.samplerate > 768000 || in.frames <= 0) { error = "unsupported audio format"; return false; }
    rate_ = in.samplerate;
    channels_ = in.channels;
    frames_ = in.frames;
    forFile_ = file;
    if (drawing && drawing->active()) {
        draws_ = true;
        over_ = Morph::factor(rate_, file);
        like_ = std::make_unique<Morph>();
        like_->like(*drawing);
    }
    return true;
}

void Song::feed() {
    const size_t cores = std::clamp<size_t>(std::thread::hardware_concurrency(), 2, 18) - 1;
    const size_t whole = size_t(rate_) * 2, warm = size_t(rate_) / 4;
    while (!end_ && work_.size() < (draws_ ? cores : 1)) {
        std::vector<float> raw(whole * size_t(channels_));
        const sf_count_t n = sf_readf_float(file_, raw.data(), sf_count_t(whole));
        if (n <= 0) { end_ = true; break; }
        std::vector<Frame> in(tail_);     // some of what came before, to get going on
        const size_t lead = in.size();
        const float loud = loud_;
        for (size_t i = 0; i < size_t(n); i++) {
            const float *s = &raw[i * size_t(channels_)], l = s[0], r = s[channels_ > 1 ? 1 : 0];
            in.push_back({std::isfinite(l) ? l : 0.f, std::isfinite(r) ? r : 0.f});
        }
        if (draws_) {
            const size_t keep = std::min(in.size(), warm);
            float next = loud;
            for (size_t i = lead; i < in.size() - keep; i++) next = Morph::loudness(next, in[i], rate_);
            loud_ = next;
            tail_.assign(in.end() - long(keep), in.end());
        }
        const double from = double(at_ - int64_t(lead)) / rate_;
        at_ += n;
        if (!draws_) {
            std::promise<Piece> p;
            work_.push_back(p.get_future());
            p.set_value({in, in});
            continue;
        }
        work_.push_back(std::async(std::launch::async, [this, in = std::move(in), lead, loud, from] {
            Morph m;
            m.like(*like_);
            m.start(rate_, forFile_);
            m.jump(from, loud);
            Piece p;
            p.sound.resize(in.size());
            p.beam.resize(in.size() * size_t(over_));
            for (size_t i = 0; i < in.size(); i += 1024) m.run(&in[i], std::min<size_t>(1024, in.size() - i), &p.beam[i * size_t(over_)], &p.sound[i]);
            p.sound.erase(p.sound.begin(), p.sound.begin() + long(lead));
            p.beam.erase(p.beam.begin(), p.beam.begin() + long(lead * size_t(over_)));
            return p;
        }));
    }
}

size_t Song::read(size_t n, std::vector<Frame>& sound, std::vector<Frame>& beam) {
    size_t got = 0;
    while (got < n) {
        if (used_ == now_.sound.size()) {
            feed();
            if (work_.empty()) break;
            now_ = work_.front().get();
            work_.pop_front();
            used_ = 0;
        }
        const size_t c = std::min(n - got, now_.sound.size() - used_), o = size_t(over_);
        sound.insert(sound.end(), now_.sound.begin() + long(used_), now_.sound.begin() + long(used_ + c));
        beam.insert(beam.end(), now_.beam.begin() + long(used_ * o), now_.beam.begin() + long((used_ + c) * o));
        used_ += c;
        got += c;
    }
    return got;
}

bool saveMorph(const std::string& song, Morph& like, const std::string& to, std::string& error) {
    Song in;
    if (!in.open(song, &like, true, error)) return false;
    SF_INFO out{};
    out.samplerate = in.rate() * in.over();
    out.channels = 2;
    out.format = SF_FORMAT_FLAC | SF_FORMAT_PCM_16;
    SNDFILE* g = out.samplerate <= 655350 ? sf_open(to.c_str(), SFM_WRITE, &out) : nullptr;
    if (!g) { error = "can't write that file"; return false; }
    std::vector<Frame> sound, beam;
    std::vector<float> flat;
    bool ok = true;
    while (ok && in.read(4096, sound, beam)) {
        flat.clear();
        for (const Frame& f : beam) flat.push_back(f.l), flat.push_back(f.r);
        ok = sf_writef_float(g, flat.data(), sf_count_t(beam.size())) == sf_count_t(beam.size());
        sound.clear();
        beam.clear();
    }
    ok = sf_close(g) == 0 && ok;
    if (!ok) error = "couldn't write all of it";
    return ok;
}

bool saveWire(const Wire& like, const std::string& to, std::string& error) {
    constexpr int Rate = 384000;
    Wire w;
    w.like(like);                         // from the front
    // Ends as it began, so that it can be looped: whole turns take whole loops.
    const double hz = double(w.hertz()), spin = std::abs(double(w.spin.load()));
    double seconds = 10;
    if (spin > 0) seconds = 1 / spin > 60 ? 60 : std::ceil(10 * spin) / spin;
    const long loops = std::max(1L, std::lround(seconds * hz));
    if (spin > 0 && 1 / spin <= 60) w.spin = float(std::round(seconds * spin) * hz / double(loops)) * (like.spin < 0 ? -1.f : 1.f);
    SF_INFO out{};
    out.samplerate = Rate;
    out.channels = 2;
    out.format = SF_FORMAT_FLAC | SF_FORMAT_PCM_16;
    SNDFILE* g = sf_open(to.c_str(), SFM_WRITE, &out);
    if (!g) { error = "can't write that file"; return false; }
    std::vector<Frame> beam;
    std::vector<float> flat;
    bool ok = true;
    for (long i = 0; ok && i < loops; i++) {
        beam.clear();
        flat.clear();
        w.loop(Rate, beam);
        for (const Frame& f : beam) flat.push_back(f.l), flat.push_back(f.r);
        ok = sf_writef_float(g, flat.data(), sf_count_t(beam.size())) == sf_count_t(beam.size());
    }
    ok = sf_close(g) == 0 && ok;
    if (!ok) error = "couldn't write all of it";
    return ok;
}
