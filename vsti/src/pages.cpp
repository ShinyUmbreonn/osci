#include "pages.h"
#include "gl.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <random>

namespace fs = std::filesystem;
using std::string;

static const char* kEffects[] = {"Chorus", "Compressor", "Delay", "Distortion", "Equalizer", "Filter", "Flanger", "Phaser", "Reverb"};  // as Vital counts them
static constexpr int kEffectCount = 9;

const std::vector<string>& Pages::names() {
    static const std::vector<string> n = {"Scope", "Looks + drawing", "", "Sound", "Oscillators", "Unison", "Sample", "Filters", "Envelopes", "LFOs", "Random", "Modulation",
                                          "Effects", "Chorus + flanger", "Phaser + distortion", "Delay + reverb", "Compressor", "Equalizer",
                                          "Great", "Swell", "Choir", "Solo", "Pedal", "Wind + room", "Nes noise"};
    return n;
}

// --- controls

// In capitals, which the panel then writes the way the theme says. Units keep theirs: 12dB.
static string loud(const string& s) {
    string o, word;
    for (const char c : s + " ") {
        if (c != ' ') { word += c; continue; }
        if (word.find_first_of("0123456789") == string::npos) for (char& x : word) x = char(toupper(static_cast<unsigned char>(x)));
        o += word + " ";
        word.clear();
    }
    o.pop_back();
    return o;
}
string Pages::cased(const string& s) const { return p_.cased(loud(s)); }

int Pages::need(const string& name) {
    if (const int i = own_.find(name); i >= 0) return Own + i;
    const int i = e_.find(name);
    if (i < 0) error_ = "this Vital has no \"" + name + "\"";
    else shown_[size_t(i)] = true;
    return i;
}

Pages::Opt Pages::opt(const string& name) {
    const size_t at = name.find('#');
    if (at == string::npos || !tab_) return [i = need(name)] { return i; };
    std::vector<int> all;
    for (const string& t : tabs_) all.push_back(need(string(name).replace(at, 1, t)));
    return [all, tab = tab_] { return all[size_t(*tab)]; };
}

void Pages::tabs(int* which, std::vector<string> options, std::vector<string> labels) {
    tab_ = which;
    tabs_ = std::move(options);
    p_.tabs(which, labels.empty() ? tabs_ : labels);
}

void Pages::knob(const char* label, Opt option, bool centred, bool small) {
    Bind& b = binds_.emplace_back();
    b.option = std::move(option);
    const int i = b.option();
    const float def = i >= 0 ? usual(i) : 0;
    const auto text = [this, &b] { const int i = b.option(); return i < 0 ? string("-") : this->text(i); };
    if (small) p_.value(label, &b.f, def, text, centred);
    else p_.knob(label, &b.f, def, text, centred);
    p_.says([this, &b](float x) { const int i = b.option(); return i < 0 ? string("-") : say(i, x); });
}
void Pages::knob(const char* label, const string& option) {
    const Opt o = opt(option);
    knob(label, o, centred(o()));
}
void Pages::value(const char* label, const string& option) {
    const Opt o = opt(option);
    knob(label, o, centred(o()), true);
}

void Pages::list(const char* label, const string& option) {
    const Opt o = opt(option);
    const int i = o();
    if (i < 0) return;
    Bind& b = binds_.emplace_back();
    b.option = o;
    b.kind = Bind::List;
    std::vector<string> c;
    if (i < Own) c = e_.options()[size_t(i)].choices;
    else for (int n = own_.controls()[size_t(i - Own)].choices, k = 0; k < n; k++) c.push_back(say(i, float(k) / float(n - 1)));
    if (c.size() < 2) c = {"0", "1"};
    for (size_t k = 0; k < c.size(); k++) {
        if (c[k].empty()) c[k] = "Style " + std::to_string(k + 1);  // Vital has no words for some
        if (c[k].find("<-") == string::npos) continue;
        c[k].replace(c[k].find("<-"), 2, "by");
    }
    for (string& s : c) s = loud(s);
    b.count = int(c.size());
    p_.select(label, &b.i, c);
}

void Pages::flip(const char* label, Opt option) {
    Bind& b = binds_.emplace_back();
    b.option = std::move(option);
    b.kind = Bind::Switch;
    p_.toggle(label, &b.b);
}
void Pages::flip(const char* label, const string& option) { flip(label, opt(option)); }

void Pages::snap(const string& option) {
    static const char* notes[13] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B", "ALL"};
    Snap& s = snaps_.emplace_back();
    s.option = opt(option);
    for (int i = 0; i < 13; i++) p_.toggle(notes[i], &s.note[i]);
    p_.endRow();
}

void Pages::chooser(int page) {
    p_.choose("PAGE", [this] { std::vector<string> n; for (size_t i = 0; i < names().size(); i++) if (!names()[i].empty() && (i < First || within(int(i)))) n.push_back(cased(names()[i])); return n; },
              [this, page] { return page == 2 ? cased("Text") : cased(names()[size_t(page)]); },
              [this](const string& n) { for (size_t i = 0; i < names().size(); i++) if (cased(names()[i]) == n) return p_.show(int(i)); });
}

void Pages::begin(const char* title) {
    whole();
    p_.page(page_);
    chooser(page_);
    const int next = page_ + 1;
    p_.section(title, next == OrganPage || next == DrumPage || next == End ? 0 : next, page_ == First || page_ == OrganPage || page_ == DrumPage ? 1 : page_ - 1);
    page_++;
}

int Pages::first() const { return own_.voice() == Builtin::Organ ? OrganPage : own_.voice() == Builtin::Drum ? DrumPage : vital_ ? First : 0; }
bool Pages::within(int page) const {
    const int a = first();
    return a && page >= a && page < (a == First ? OrganPage : a == OrganPage ? DrumPage : End);
}

// Work for the host's thread. What went wrong is shown.
void Pages::does(std::function<bool(string&)> job) {
    e_.post([this, here = std::weak_ptr<bool>(here_), job = std::move(job)] {
        if (here.expired()) return;  // the window was closed since
        string s;
        const bool ok = job(s);
        std::lock_guard g(lock_);
        if (!ok || !s.empty()) said_ = s;
    });
}
string Pages::message() {
    std::lock_guard g(lock_);
    string s = error_.empty() ? said_ : error_;
    error_.clear();
    said_.clear();
    return s;
}

// Files anywhere in Vital's folder, called by the pack they come from.
static std::map<string, string> filesOf(const char* folder, const char* ending) {
    std::map<string, string> found;
    std::error_code ec;
    const fs::path root = vitalDir();
    for (fs::recursive_directory_iterator i(root, fs::directory_options::skip_permission_denied, ec), end; !ec && i != end; i.increment(ec)) {
        if (i->path().extension() != ending) continue;
        const fs::path in = i->path().lexically_relative(root);
        if (std::none_of(in.begin(), in.end(), [&](const fs::path& p) { return p == folder; })) continue;
        const string name = utf8(i->path().stem()), pack = utf8(*in.begin());
        found[pack + " / " + name] = utf8(i->path());
    }
    return found;
}

void Pages::files(const char* label, const char* folder, const char* ending, std::function<string()> current, std::function<bool(const string&, string&)> load) {
    auto known = std::make_shared<std::map<string, string>>();
    p_.choose(label, [=] {
        *known = filesOf(folder, ending);
        std::vector<string> n;
        for (auto& [name, path] : *known) n.push_back(name);
        return n;
    }, [=] {  // the sound only knows its last part
        const string now = current();
        if (known->empty()) *known = filesOf(folder, ending);
        for (auto& [name, path] : *known) if (name.size() > now.size() + 3 && name.compare(name.size() - now.size() - 3, string::npos, " / " + now) == 0) return name;
        return now.empty() ? string("-") : now;
    }, [=, this](const string& name) {
        if (auto it = known->find(name); it != known->end()) does([=, path = it->second](string& error) { return load(path, error); });
    });
}

// --- graphs

void Pages::add(const Opt& o, float d) {
    const int i = o ? o() : -1;
    if (i < 0) return;
    const float was = value(i), to = std::clamp(was + d, 0.f, 1.f);
    if (to != was) turn(i, to);
}

Pages::Pull Pages::at(const string& x, float x0, float x1, const string& y, float y0, float y1, const string& z) {
    Pull p;
    if (!x.empty()) p.x = opt(x);
    if (!y.empty()) p.y = opt(y);
    if (!z.empty()) p.z = opt(z);
    p.at = [=, this, ox = p.x, oy = p.y] { return Graph::Dot{ox ? x0 + (x1 - x0) * v(ox) : x0, oy ? y0 + (y1 - y0) * v(oy) : y0}; };
    p.per = [=] { return std::pair{x1 != x0 ? 1 / (x1 - x0) : 0, y1 != y0 ? 1 / (y1 - y0) : 0}; };
    return p;
}

Graph& Pages::graph(float h, std::vector<Pull> pulls, const string& lit) {
    const int id = p_.area(h, [this, id = int(tubes_.graphs.size())](const Panel::Touch& t) { tubes_.graphs[id].touch(t); });
    Graph& g = tubes_.graphs[id];
    if (!lit.empty()) g.lit = [this, o = opt(lit)] { return v(o) > .5f; };
    if (pulls.empty()) return g;
    auto all = std::make_shared<std::vector<Pull>>(std::move(pulls));
    g.dots = [all] {
        std::vector<Graph::Dot> d;
        for (const Pull& p : *all) d.push_back(!p.when || p.when() ? p.at() : Graph::Dot{-9, -9});
        return d;
    };
    g.pull = [this, all](int i, float dx, float dy) {
        const Pull& p = (*all)[size_t(i)];
        const auto [kx, ky] = p.per();
        add(p.x, dx * kx);
        add(p.y, dy * ky);
    };
    g.roll = [this, all](int i, float d) { const Pull& p = (*all)[size_t(i)]; add(p.z ? p.z : p.y, d); };
    g.twice = [this, all](int i, float, float) {
        if (i < 0) return;
        const Pull& p = (*all)[size_t(i)];
        for (const Opt* o : {&p.x, &p.y, &p.z}) if (*o && (*o)() >= 0) turn((*o)(), usual((*o)()));
    };
    return g;
}

// depends: the beginnings of the names of all options that change the answer.
std::vector<float> Pages::ask(const string& kind, const std::vector<string>& depends, size_t also, std::function<std::vector<float>(Probe&, const Probe::Values&)> how) {
    size_t h = std::hash<string>()(kind) ^ also * 0x9E3779B97F4A7C15u ^ size_t(tables_.load()) * 0x2545F4914F6CDD1Du;
    for (const string& d : depends) {
        auto [it, fresh] = groups_.try_emplace(d);
        if (fresh) for (size_t i = 0; i < e_.options().size(); i++) if (e_.options()[i].shown.rfind(d, 0) == 0) it->second.push_back(int(i));
        for (int i : it->second) h = (h ^ std::hash<float>()(e_.value(i))) * 0x100000001B3u;
    }
    if (!tables_) return {};
    Probe::Values all;
    const auto now = [&] { all.resize(e_.options().size()); for (size_t i = 0; i < all.size(); i++) all[i] = e_.value(int(i)); };
    if (size_t& was = last_[kind]; was != h) now(), was = h;  // no copying when nothing is new
    return meter_.ask(kind, h, [how = std::move(how), all = std::move(all)](Probe& p) { return how(p, all); });
}

std::vector<float> Pages::response(const string& of, float middle, float perDb) {
    std::vector<float> r = ask("response " + of, {of + " "}, 0, [of](Probe& p, const Probe::Values& v) { return p.response(v, of); });
    for (float& x : r) x = middle + x * perDb;
    return r;
}

// All of the wavetable one behind the other, and the frame that plays.
void Pages::oscGraph(float h) {
    static constexpr float Wide = .74f, Up = .52f, Tall = .19f;
    const Opt frame = opt("Oscillator # Wave Frame"), phase = opt("Oscillator # Phase");
    Pull p;
    p.x = phase; p.y = frame;
    p.at = [=, this] { const float f = v(frame); return Graph::Dot{(1 - Wide) * f + Wide * v(phase), .24f + Up * f}; };
    p.per = [] { return std::pair{1 / Wide, 1 / Up}; };
    graph(h, {p}, "Oscillator # Switch").draw = [=, this](Trace& t) {
        const int n = osc_ + 1;
        const string name = "Oscillator " + std::to_string(n);
        const float f = v(frame);
        static constexpr int Rows = 11;
        const auto wave = [&](const std::vector<float>& w, size_t from, float f, float light) {
            std::vector<float> y;
            for (size_t i = from; i < std::min(w.size(), from + Probe::Points); i++) y.push_back(.24f + Up * f + Tall * std::clamp(w[i] * 3, -1.15f, 1.15f));
            t.line(y, light, (1 - Wide) * f, (1 - Wide) * f + Wide);
        };
        // Everything but the frame decides about the stack. It only counts for the one in front.
        static const std::vector<string> others = [] {
            std::vector<string> o;
            for (int n = 1; n <= 3; n++) for (const char* k : {" Distortion", " Frequency Morph", " Phase", " Spectral", " Smooth"}) o.push_back("Oscillator " + std::to_string(n) + k);
            return o;
        }();
        const std::vector<float> all = ask("table " + name, others, 0, [n](Probe& p, const Probe::Values& v) {
            std::vector<float> o;
            for (int i = 0; i < Rows; i++) {
                const std::vector<float> w = p.wave(v, n, float(i) / (Rows - 1));
                if (w.empty()) return w;
                o.insert(o.end(), w.begin(), w.end());
            }
            return o;
        });
        for (int i = 0; i < Rows; i++) wave(all, size_t(i * Probe::Points), float(i) / (Rows - 1), .09f);
        wave(ask("wave " + name, others, std::hash<float>()(f), [n, f](Probe& p, const Probe::Values& v) { return p.wave(v, n, f); }), 0, f, 1.1f);
    };
}

void Pages::filterGraph(float h, bool tabbed) {
    const string o = tabbed ? "Filter # " : "Filter fx ";
    const Opt model = opt(o + "Model");
    const auto vowels = [=, this] { return std::lround(v(model) * 7) == 5; };
    Pull cut = at(o + "Cutoff", 0, 1, o + "Resonance", .12f, .95f), vowel = at(o + "Formant X", .1f, .9f, o + "Formant Y", .1f, .9f);
    cut.when = [=] { return !vowels(); };
    vowel.when = vowels;
    graph(h, {cut, vowel}, o + "Switch").draw = [=, this](Trace& t) {
        std::vector<float> r = response("Filter " + string(!tabbed ? "fx" : filter_ ? "2" : "1"), .64f, 1 / 72.f);
        // Close to full resonance these sing by themselves, which gets into the measurement. They have one peak and are even beside it.
        if (std::lround(v(model) * 7) < 5 && v(cut.y) > .7f && !r.empty()) {
            const int peak = int(std::max_element(r.begin(), r.end()) - r.begin()), n = int(r.size());
            const auto beside = [&](const std::vector<float>& from, int i, bool middle) {  // of what is on the same side of the peak
                std::vector<float> w;
                const int reach = std::min(9, std::max(0, std::abs(i - peak) - 1));
                for (int k = std::max(0, i - reach); k <= std::min(n - 1, i + reach); k++) w.push_back(from[size_t(k)]);
                if (middle) return std::nth_element(w.begin(), w.begin() + long(w.size() / 2), w.end()), w[w.size() / 2];
                float sum = 0;
                for (float x : w) sum += x;
                return sum / float(w.size());
            };
            for (const bool middle : {true, false}) {
                const std::vector<float> from = r;
                for (int i = 0; i < n; i++) r[size_t(i)] = beside(from, i, middle);
            }
        }
        t.line(r);
    };
}

void Pages::envelopeGraph(float h) {
    std::array<Opt, 9> o;
    const char* parts[] = {"Delay", "Attack", "Hold", "Decay", "Sustain", "Release", "Attack Power", "Decay Power", "Release Power"};
    for (size_t i = 0; i < 9; i++) o[i] = opt("Envelope # " + string(parts[i]));
    // Where each part begins and ends. Lengths are as the knobs turn, not in seconds: from half a millisecond to half a minute.
    const auto where = [=, this] {
        std::array<float, 6> x{};
        for (size_t i = 0; i < 4; i++) x[i + 1] = x[i] + v(o[i]);
        x[5] = x[4] + .12f;
        for (float& k : x) k *= zoom_;
        return x;
    };
    const auto bent = [=, this](size_t i) { return (v(o[i]) - .5f) * 40; };
    const auto pull = [&](int x, int y, auto at, auto per) { Pull p; if (x >= 0) p.x = o[size_t(x)]; if (y >= 0) p.y = o[size_t(y)]; p.at = at; p.per = per; return p; };
    const auto along = [this] { return std::pair{1 / zoom_, 1.f}; };
    std::vector<Pull> all = {
        pull(1, -1, [=] { return Graph::Dot{where()[2], 1}; }, along),
        pull(3, 4, [=, this] { return Graph::Dot{where()[4], v(o[4])}; }, along),
        pull(5, -1, [=, this] { return Graph::Dot{where()[5] + v(o[5]) * zoom_, 0}; }, along),
        pull(0, -1, [=] { return Graph::Dot{where()[1], 0}; }, along),
        pull(2, -1, [=] { return Graph::Dot{where()[3], 1}; }, along),
        pull(-1, 6, [=] { const auto x = where(); return Graph::Dot{(x[1] + x[2]) / 2, bend(.5f, bent(6)), true}; }, [] { return std::pair{0.f, -.5f}; }),
        pull(-1, 7, [=, this] { const auto x = where(); return Graph::Dot{(x[3] + x[4]) / 2, 1 - (1 - v(o[4])) * bend(.5f, bent(7)), true}; }, [] { return std::pair{0.f, .5f}; }),
        pull(-1, 8, [=, this] { return Graph::Dot{where()[5] + v(o[5]) * zoom_ / 2, v(o[4]) * (1 - bend(.5f, bent(8))), true}; }, [] { return std::pair{0.f, .5f}; })};
    Graph& g = graph(h, all);
    g.draw = [=, this, &g](Trace& t) {
        const float whole = v(o[0]) + v(o[1]) + v(o[2]) + v(o[3]) + .12f + v(o[5]), fits = 1 / std::max(whole * 1.08f, .5f);
        zoom_ = g.held < 0 ? zoom_ + (fits - zoom_) * .2f : std::min(zoom_, 1 / whole);
        const auto x = where();
        const float s = v(o[4]);
        t.to(0, 0, 0);
        t.to(x[1], 0, 1);
        const auto curve = [&](float x0, float x1, float y0, float y1, float power) { for (int i = 1; i <= 40; i++) t.to(x0 + (x1 - x0) * float(i) / 40, y0 + (y1 - y0) * bend(float(i) / 40, power), 1); };
        curve(x[1], x[2], 0, 1, bent(6));
        t.to(x[3], 1, 1);
        curve(x[3], x[4], 1, s, bent(7));
        t.to(x[5], s, 1);
        curve(x[5], x[5] + v(o[5]) * zoom_, s, 0, bent(8));
    };
}

static float along(const Sound::Line& l, float x) {
    for (size_t i = 1; i < l.x.size(); i++) {
        if (x > l.x[i] && i + 1 < l.x.size()) continue;
        const float w = l.x[i] - l.x[i - 1];
        float t = w > 1e-6f ? std::clamp((x - l.x[i - 1]) / w, 0.f, 1.f) : 1;
        if (l.smooth) t = std::sin((t - .5f) * float(M_PI)) * .5f + .5f;
        return l.y[i - 1] + (l.y[i] - l.y[i - 1]) * bend(t, l.power[i - 1]);
    }
    return l.y.empty() ? 0 : l.y[0];
}

// The points can be moved, the ways between them bent. Twice on a point takes it away, elsewhere makes one.
void Pages::lfoGraph(float h) {
    Graph& g = graph(h);
    g.draw = [this](Trace& t) {
        for (size_t i = 0; i < edit_.x.size(); i++) {
            if (!i) { t.to(edit_.x[0], edit_.y[0], 0); continue; }
            const float a = edit_.x[i - 1], b = edit_.x[i];
            const int n = std::max(2, int((b - a) * 200));
            for (int k = 1; k < n; k++) t.to(a + (b - a) * float(k) / float(n), along(edit_, a + (b - a) * float(k) / float(n)), 1);
            t.to(b, edit_.y[i], 1);
        }
    };
    g.dots = [this] {
        std::vector<Graph::Dot> d;
        for (size_t i = 0; i < edit_.x.size(); i++) d.push_back({edit_.x[i], edit_.y[i]});
        for (size_t i = 1; i < edit_.x.size(); i++) {
            const bool any = edit_.x[i] - edit_.x[i - 1] > .03f && std::abs(edit_.y[i] - edit_.y[i - 1]) > .02f;
            const float x = (edit_.x[i] + edit_.x[i - 1]) / 2;
            d.push_back(any ? Graph::Dot{x, along(edit_, x), true} : Graph::Dot{-9, -9});
        }
        return d;
    };
    g.pull = [this](int k, float dx, float dy) {
        const size_t i = size_t(k), n = edit_.x.size();
        edited_ = true;
        if (i < n) {
            if (i && i + 1 < n) edit_.x[i] = std::clamp(edit_.x[i] + dx, edit_.x[i - 1], edit_.x[i + 1]);
            edit_.y[i] = std::clamp(edit_.y[i] + dy, 0.f, 1.f);
        } else if (i + 1 < 2 * n) edit_.power[i - n] = std::clamp(edit_.power[i - n] - dy * 20 * (edit_.y[i - n + 1] > edit_.y[i - n] ? 1.f : -1.f), -20.f, 20.f);
    };
    g.let = [this] {
        if (!edited_) return;
        edited_ = false;
        does([this, n = editIs_, l = edit_](string& e) { return e_.drawShape(n, l, e); });
    };
    g.twice = [this, let = g.let](int k, float x, float y) {
        const size_t n = edit_.x.size();
        if (k >= int(n)) edit_.power[size_t(k) - n] = 0;
        else if (k > 0 && k + 1 < int(n)) for (auto* l : {&edit_.x, &edit_.y, &edit_.power}) l->erase(l->begin() + k);
        else if (k < 0 && n > 1 && n < 100) {
            size_t i = 1;
            while (i + 1 < n && edit_.x[i] < x) i++;
            edit_.x.insert(edit_.x.begin() + long(i), x);
            edit_.y.insert(edit_.y.begin() + long(i), y);
            edit_.power.insert(edit_.power.begin() + long(i), 0);
        } else return;
        edited_ = true;
        let();
    };
}

// What each kind of random does, at its speed. An example: the values Vital draws are its own.
void Pages::randomGraph(float h) {
    const Opt style = opt("Random LFO # Style"), sync = opt("Random LFO # Sync"), tempo = opt("Random LFO # Tempo"), free = opt("Random LFO # Frequency"), bpm = opt("Beats Per Minute");
    const auto speed = [=, this] {  // in turns a second
        const long how = std::lround(v(sync) * 4);
        if (how == 0) return std::exp2(v(free) * 16 - 7);
        if (how == 4) return 6.f;
        int a = 1, b = 4;
        if (sscanf(e_.text(tempo()).c_str(), "%d/%d", &a, &b) != 2 || !a || !b) return .2f;
        const float per = float(atof(e_.text(bpm()).c_str())) / 60 / (4 * float(a) / float(b));
        return how == 2 ? per / 1.5f : how == 3 ? per * 1.5f : per;
    };
    Pull p;
    p.y = [=, this] { return std::lround(v(sync) * 4) == 0 ? free() : tempo(); };
    p.at = [this, y = p.y] { return Graph::Dot{1, v(y)}; };
    p.per = [] { return std::pair{0.f, 1.f}; };
    graph(h, {p}).draw = [=, this](Trace& t) {
        const long how = std::lround(v(style) * 3);
        static thread_local float phase[4]{}, was = 0;
        static thread_local double l[4][3] = {{1, 1, 20}, {-4, 2, 25}, {5, -3, 18}, {8, 8, 30}};
        const float step = std::clamp(clock_ - was, 0.f, .1f) * std::min(speed(), 8.f);
        was = clock_;
        phase[random_] += step;
        if (how == 3) {  // Lorenz's butterfly
            double* a = l[random_];
            const auto on = [](double* a, double d) {
                const double x = 10 * (a[1] - a[0]), y = a[0] * (28 - a[2]) - a[1], z = a[0] * a[1] - 8 / 3. * a[2];
                a[0] += x * d; a[1] += y * d; a[2] += z * d;
            };
            for (int i = 0; i < 50; i++) on(a, step * .8 / 50);
            double b[3] = {a[0], a[1], a[2]};
            for (int i = 0; i < 1600; i++) on(b, .004), t.to(float(.5 + b[0] / 50), float(b[2] / 52), i ? .16f + .5f * float(1600 - i) / 1600 : 0);
            return;
        }
        const auto value = [](long k) { uint32_t h = uint32_t(k) * 2654435761u; h ^= h >> 15; h *= 2246822519u; h ^= h >> 13; return float(h % 1000) / 1000; };
        std::vector<float> y;
        for (int i = 0; i < 400; i++) {
            const float at = phase[random_] + float(i) / 400 * 8, f = at - std::floor(at);
            const long k = long(std::floor(at));
            y.push_back(how == 1 ? value(k) : value(k) + (value(k + 1) - value(k)) * (how ? .5f - .5f * std::cos(f * float(M_PI)) : f * f * f * (f * (f * 6 - 15) + 10)));
        }
        t.line(y);
    };
}

// What comes in from the source, and what of it arrives.
void Pages::wireGraph(float h, const Opt& amount, const Opt& power, const Opt& both) {
    const auto out = [=, this](float x) {
        const Sound::Line& m = sound_.map[wire_];
        const float y = bend(m.x.size() > 1 ? along(m, x) : x, (v(power) - .5f) * 20);
        return .5f + (v(amount) - .5f) * (v(both) > .5f ? 2 * y - 1 : y);
    };
    Pull end, middle;
    end.x = {}; end.y = amount;
    end.at = [=] { return Graph::Dot{1, out(1)}; };
    end.per = [] { return std::pair{0.f, 1.f}; };
    middle.y = power;
    middle.at = [=] { return Graph::Dot{.5f, out(.5f), true}; };
    middle.per = [=, this] { return std::pair{0.f, v(amount) < .5f ? 1.f : -1.f}; };
    Graph& g = graph(h, {end, middle});
    g.lit = [this] { return !sound_.wire[wire_].source.empty(); };
    g.draw = [=](Trace& t) {
        t.line({.5f, .5f}, .15f);
        std::vector<float> y;
        for (int i = 0; i <= 200; i++) y.push_back(out(float(i) / 200));
        t.line(y);
    };
}

// Loudness in across, out upwards.
void Pages::compressorGraph(float h) {
    struct Band { Opt gain, above, over, below, under; };
    std::array<Band, 3> b;
    static const char* names[] = {"Low", "Band", "High"};
    for (size_t i = 0; i < 3; i++) {
        const string n = names[i];
        b[i] = {opt("Compressor " + n + " Gain"), opt(n + " Upper Threshold"), opt(n + " Upper Ratio"), opt(n + " Lower Threshold"), opt(n + " Lower Ratio")};
    }
    static constexpr float Span = 115, Floor = 85;
    const auto up = [](float db) { return (db + Floor) / Span; };
    const auto out = [=, this](const Band& b, float in) {
        const float hi = v(b.above) * 80 - 80, lo = v(b.below) * 80 - 80;
        float o = in;
        if (in > hi) o = hi + (in - hi) * (1 - v(b.over));
        else if (in < lo) o = lo + (in - lo) * (1 - (2 * v(b.under) - 1));
        return up(o + (v(b.gain) - .5f) * 60);
    };
    const auto now = [=, this] { return b[size_t(band_)]; };
    const auto pick = [=](Opt Band::* o) { return Opt([=] { return (now().*o)(); }); };
    const auto pull = [&](Opt x, Opt y, auto at, auto per) { Pull p; p.x = x; p.y = y; p.at = at; p.per = per; return p; };
    const Opt gain = pick(&Band::gain), above = pick(&Band::above), over = pick(&Band::over), below = pick(&Band::below), under = pick(&Band::under);
    const auto dot = [=](float x) { return Graph::Dot{x, out(now(), x * 80 - 80)}; };
    const std::vector<Pull> all = {
        pull(below, {}, [=, this] { return dot(v(below)); }, [] { return std::pair{1.f, 0.f}; }),
        pull(above, {}, [=, this] { return dot(v(above)); }, [] { return std::pair{1.f, 0.f}; }),
        pull({}, over, [=] { return dot(1); }, [=, this] { return std::pair{0.f, -Span / std::max(12.f, 80 - v(above) * 80)}; }),
        pull({}, under, [=] { return dot(0); }, [=, this] { return std::pair{0.f, Span / std::max(12.f, v(below) * 80) / 2}; }),
        pull({}, gain, [=, this] { Graph::Dot d = dot((v(above) + v(below)) / 2); d.small = true; return d; }, [] { return std::pair{0.f, Span / 60}; })};
    graph(h, all, "Compressor Switch").draw = [=, this](Trace& t) {
        for (int i = 0; i < 3; i++) {
            std::vector<float> y;
            for (int k = 0; k <= 160; k++) y.push_back(out(b[size_t(i)], float(k) / 2 - 80));
            t.line(y, i == band_ ? 1 : .15f);
        }
    };
}

// What gets into the room, and, fainter, what each echo loses.
void Pages::reverbGraph(float h) {
    const string r = "Reverb ";
    const Opt preLow = opt(r + "Pre Low Cutoff"), preHigh = opt(r + "Pre High Cutoff"), low = opt(r + "Low Cutoff"), lowGain = opt(r + "Low Gain"), high = opt(r + "High Cutoff"), highGain = opt(r + "High Gain");
    static constexpr float Zero = .82f, PerDb = 1 / 24.f;
    const auto y = [](float power) { return Zero + 10 * std::log10(std::max(power, 1e-9f)) * PerDb; };
    const auto ratio = [](float x, float cut) { return std::exp2((x - cut) * 128 / 12 * 2); };  // of the frequencies, squared
    const auto pre = [=, this](float x) { return y(1 / (1 + ratio(x, v(preHigh))) / (1 + 1 / std::max(1e-9f, ratio(x, v(preLow))))); };
    const auto shelves = [=, this](float x) {
        const float gl = std::pow(10.f, (v(lowGain) - 1) * .6f), gh = std::pow(10.f, (v(highGain) - 1) * .6f), a = ratio(x, v(low)), c = ratio(x, v(high));
        return y((gl + a) / (1 + a) * (1 + gh * c) / (1 + c));
    };
    const auto edge = [&](const Opt& cut) { Pull p; p.x = cut; p.at = [=, this] { return Graph::Dot{v(cut), pre(v(cut))}; }; p.per = [] { return std::pair{1.f, 0.f}; }; return p; };
    const auto shelf = [&](const Opt& cut, const Opt& gain) {
        Pull p;
        p.x = cut; p.y = gain;
        p.at = [=, this] { return Graph::Dot{v(cut), Zero + (v(gain) - 1) * 6 * PerDb, true}; };
        p.per = [] { return std::pair{1.f, 1 / (6 * PerDb)}; };
        return p;
    };
    graph(h, {edge(preLow), edge(preHigh), shelf(low, lowGain), shelf(high, highGain)}, "Reverb Switch").draw = [=](Trace& t) {
        std::vector<float> a, b;
        for (int i = 0; i <= 200; i++) a.push_back(pre(float(i) / 200)), b.push_back(shelves(float(i) / 200));
        t.line(a);
        t.line(b, .3f);
    };
}

void Pages::draw(int left, int winH, const CrtSettings& look, double dt) {
    clock_ += float(dt);
    tubes_.draw(p_, left, winH, look, dt);
    Panel::Place at;
    if (!p_.popup(at)) return;
    glEnable(GL_SCISSOR_TEST);  // an open list goes over them
    glScissor(left + at.x, winH - at.y - at.h, at.w, at.h);
    p_.draw(0, left, winH);
    glDisable(GL_SCISSOR_TEST);
}

// --- pages

void Pages::filter(const string& o) {
    list("MODEL", o + "Model");
    list("STYLE", o + "Style");
    filterGraph(o[7] == '#' ? 300.f : 190.f, o[7] == '#');
    row();
    value("CUTOFF", o + "Cutoff"); value("RESONANCE", o + "Resonance"); value("VOWEL X", o + "Formant X"); value("VOWEL Y", o + "Formant Y");
    row();
    knob("DRIVE", o + "Drive"); knob("MIX", o + "Mix"); knob("KEYS", o + "Key Track"); knob("BLEND", o + "Blend"); knob("COMB", o + "Comb Blend Offset");
    row();
    knob("VOWEL TUNE", o + "Formant Transpose"); knob("VOWEL RES", o + "Formant Resonance"); knob("VOWEL SPREAD", o + "Formant Spread");
    row();
}

// --- modulation

static const std::pair<const char*, const char*> kSources[] = {
    {"Envelope 1", "env_1"}, {"Envelope 2", "env_2"}, {"Envelope 3", "env_3"}, {"Envelope 4", "env_4"}, {"Envelope 5", "env_5"}, {"Envelope 6", "env_6"},
    {"LFO 1", "lfo_1"}, {"LFO 2", "lfo_2"}, {"LFO 3", "lfo_3"}, {"LFO 4", "lfo_4"}, {"LFO 5", "lfo_5"}, {"LFO 6", "lfo_6"}, {"LFO 7", "lfo_7"}, {"LFO 8", "lfo_8"},
    {"Random 1", "random_1"}, {"Random 2", "random_2"}, {"Random 3", "random_3"}, {"Random 4", "random_4"},
    {"Macro 1", "macro_control_1"}, {"Macro 2", "macro_control_2"}, {"Macro 3", "macro_control_3"}, {"Macro 4", "macro_control_4"},
    {"Mod wheel", "mod_wheel"}, {"Pitch wheel", "pitch_wheel"}, {"Velocity", "velocity"}, {"Note", "note"}, {"Note in octave", "note_in_octave"},
    {"Aftertouch", "aftertouch"}, {"Slide", "slide"}, {"Lift", "lift"}, {"Stereo", "stereo"}, {"Random per note", "random"}};
static string sourceName(const string& saved) { for (auto& [n, s] : kSources) if (saved == s) return n; return saved; }

// "Oscillator 1 Level" is the "Level" of "Oscillator 1".
static std::pair<string, string> split(const string& shown) {
    static const char* one[] = {"Chorus", "Compressor", "Delay", "Distortion", "EQ", "Flanger", "Phaser", "Reverb", "Sample", "Voice"};
    static const char* many[] = {"Random LFO", "Oscillator", "Envelope", "Filter", "LFO"};
    for (auto* p : many)
        if (shown.rfind(string(p) + " ", 0) == 0)
            if (const size_t at = shown.find(' ', strlen(p) + 1); at != string::npos) return {shown.substr(0, at), shown.substr(at + 1)};
    if (shown.rfind("Modulation ", 0) == 0) return {"Modulation", shown.substr(11)};
    if (shown.rfind("Band ", 0) == 0 || shown.rfind("High ", 0) == 0 || shown.rfind("Low ", 0) == 0) return {"Compressor", shown};
    for (auto* p : one) if (shown.rfind(string(p) + " ", 0) == 0) return {p, shown.substr(strlen(p) + 1)};
    return {"Everything", shown};
}

void Pages::rewire() {  // once both ends are known
    if (source_.empty() || target_.empty()) return;
    does([this, w = wire_, s = source_, t = target_](string& e) { return e_.connect(w, s, t, e); });
}

void Pages::wires() {
    begin("MODULATION");
    const auto line = [this](int i) {
        const auto& w = sound_.wire[i];
        if (w.source.empty()) return std::to_string(i + 1) + "   " + cased("free");
        const int t = e_.findSaved(w.target);
        return std::to_string(i + 1) + "   " + cased(sourceName(w.source) + " > " + (t < 0 ? w.target : e_.options()[size_t(t)].shown));
    };
    p_.choose("WIRE", [=, this] {  // those in use, and one more
        std::vector<string> n;
        bool free = false;
        for (int i = 0; i < Engine::Wires; i++) if (const bool used = !sound_.wire[i].source.empty(); used || !free || i == wire_) n.push_back(line(i)), free |= !used;
        return n;
    }, [=, this] { return line(wire_); }, [this](const string& n) { wire_ = std::clamp(atoi(n.c_str()) - 1, 0, Engine::Wires - 1); });
    p_.choose("FROM", [this] { std::vector<string> n; for (auto& s : kSources) n.push_back(cased(s.first)); return n; },
              [this] { return source_.empty() ? string("-") : cased(sourceName(source_)); },
              [this](const string& n) { for (auto& [name, saved] : kSources) if (n == cased(name)) source_ = saved; rewire(); });
    p_.choose("TO", [this] {
        std::vector<string> n;
        for (const Option& o : e_.options()) if (o.target) if (const string g = cased(split(o.shown).first); std::find(n.begin(), n.end(), g) == n.end()) n.push_back(g);
        std::sort(n.begin(), n.end());
        return n;
    }, [this] { return group_.empty() ? string("-") : cased(group_); }, [this](const string& n) {
        for (const Option& o : e_.options()) if (o.target) if (const string g = split(o.shown).first; cased(g) == n && g != group_) group_ = g, target_.clear();
    });
    p_.choose("ITS", [this] {
        std::vector<string> n;
        for (const Option& o : e_.options()) if (o.target && split(o.shown).first == group_) n.push_back(cased(split(o.shown).second));
        return n;
    }, [this] { const int i = e_.findSaved(target_); return i < 0 ? string("-") : cased(split(e_.options()[size_t(i)].shown).second); },
              [this](const string& n) {
                  for (const Option& o : e_.options()) if (o.target && split(o.shown).first == group_ && cased(split(o.shown).second) == n) target_ = o.saved;
                  rewire();
              });
    // These belong to whichever wire is chosen.
    std::array<std::vector<int>, 7> of;
    const char* parts[] = {"_amount", "_power", "_ramp_up", "_ramp_down", "_bipolar", "_stereo", "_bypass"};
    for (size_t k = 0; k < 7; k++)
        for (int i = 0; i < Engine::Wires; i++) {
            of[k].push_back(e_.findSaved("modulation_" + std::to_string(i + 1) + parts[k]));
            if (of[k].back() >= 0) shown_[size_t(of[k].back())] = true;
        }
    const auto of_ = [&](size_t k) { return Opt([this, all = of[k]] { return all[size_t(wire_)]; }); };
    wireGraph(300, of_(0), of_(1), of_(4));
    row();
    knob("AMOUNT", of_(0), true, true); knob("BEND", of_(1), true, true);
    row();
    knob("RAMP UP", of_(2), false); knob("RAMP DOWN", of_(3), false);
    row();
    flip("BOTH WAYS", of_(4)); flip("STEREO", of_(5)); flip("BYPASS", of_(6));
    row();
    p_.button("NEXT FREE", [this] { for (int i = 0; i < Engine::Wires; i++) if (sound_.wire[i].source.empty()) { wire_ = i; return; } });
    p_.button("REMOVE", [this] {
        source_.clear(); group_.clear(); target_.clear();
        if (!sound_.wire[wire_].source.empty()) does([this, w = wire_](string& e) { return e_.connect(w, "", "", e); });
    });
    p_.endRow();
}

// --- the order of effects: one number stands for all 9! of them

std::vector<int> Pages::order() const {
    std::vector<int> o(kEffectCount);
    for (int i = 0; i < kEffectCount; i++) o[size_t(i)] = i;
    const int i0 = e_.find("Effect Chain Order");
    int code = i0 < 0 ? 0 : int(std::lround(double(e_.value(i0)) * 362879));
    for (int i = 0; i < kEffectCount; i++) {
        const int left = kEffectCount - i, at = left - 1, by = code % left;
        code /= left;
        const int it = o[size_t(at - by)];
        for (int k = at - by; k < at; k++) o[size_t(k)] = o[size_t(k + 1)];
        o[size_t(at)] = it;
    }
    return o;
}

void Pages::move(int by) {
    std::vector<int> o = order();
    const int at = int(std::find(o.begin(), o.end(), effect_) - o.begin()), to = at + by, i0 = e_.find("Effect Chain Order");
    if (to < 0 || to >= kEffectCount || i0 < 0) return;
    std::swap(o[size_t(at)], o[size_t(to)]);
    int code = 0;
    for (int i = 1; i < kEffectCount; i++) {
        int index = 0;
        for (int k = 0; k < i; k++) index += o[size_t(i)] < o[size_t(k)];
        code = code * (i + 1) + index;
    }
    e_.turn(i0, float(code / 362879.));
}

// --- the organ and the drum

void Pages::pull(const std::vector<const char*>& keys) {
    for (const Stop& s : stops()) {
        const bool on = std::any_of(keys.begin(), keys.end(), [&](const char* k) { return !strcmp(k, s.key); });
        const int i = own_.find(s.shown);
        if ((own_.value(i) > .5f) != on) own_.turn(i, on);
    }
}

void Pages::division(int which, const char* title) {
    begin(title);
    graph(144).draw = [this](Trace& t) {  // what all pulled stops add up to
        const auto* v = own_.values() + 1;
        std::vector<float> now;
        for (size_t i = 0; i < 2 * stops().size(); i++) now.push_back(v[OrganSound::Knobs + i]);
        if (now != waveOf_) waveOf_ = now, wave_ = OrganSound::wave(v, 1200);
        std::vector<float> y;
        for (float x : wave_) y.push_back(.5f + .47f * x);
        t.line(y);
    };
    row();
    p_.button("SOFT", [this] { pull({"gedackt8", "aeoline8", "dulciana8", "subbass16"}); });
    p_.button("FLUTES", [this] { pull({"flute8", "flute4", "gedackt8", "nazard", "piccolo2", "subbass16"}); });
    p_.button("BRIGHT", [this] { pull({"principal8", "octave4", "octave2", "mixture", "subbass16", "pedoctave8", "choral4"}); });
    p_.button("FULL", [this] { pull({"bourdon16", "principal8", "flute8", "octave4", "quint3", "octave2", "mixture", "scharf", "trumpet8", "clarion4", "gedackt8", "viola8", "swflute4", "cymbal", "cornopean8", "oboe8",
                                     "tuba8", "contra32", "subbass16", "principal16", "pedoctave8", "choral4", "pedmixture", "bombarde16", "pedtrumpet8"}); });
    p_.button("LEAD", [this] {  // all the metal at once, in a big church
        pull({"gtprincipal16", "principal8", "octave4", "quint3", "octave2", "mixture", "scharf", "trumpet16", "trumpet8", "clarion4", "cymbal", "sobombarde16", "ophicleide8", "tuba8", "chamade8", "militaire8",
              "principal16", "pedoctave8", "pedmixture", "contra32", "bombarde32", "bombarde16", "ophicleide16", "pedtrumpet8"});
        for (auto [name, v] : {std::pair{"Organ Level", .58f}, {"Organ Swell Box", 1.f}, {"Organ Room", .5f}, {"Organ Room Time", .75f}, {"Organ Room Size", .85f}}) own_.turn(own_.find(name), v);
    });
    p_.button("NONE", [this] { pull({}); });
    static const char* sorts[] = {"PRINCIPALS", "FLUTES", "STRINGS", "REEDS"};
    int in = -1, n = 0;
    for (const Stop& s : stops()) {
        if (s.division != which) continue;
        if (in != s.sort) in = s.sort, n = 0, head(sorts[in]);
        Bind& on = binds_.emplace_back();
        on.option = opt(s.shown);
        on.kind = Bind::Switch;
        Bind& b = binds_.emplace_back();
        b.option = opt(s.shown + " Level");
        const int i = b.option();
        p_.stop(s.label, &on.b, &b.f, usual(i), [this, i] { return text(i); });
        p_.says([this, i](float x) { return say(i, x); });
        if (++n % 2 == 0) row();
    }
    row();
}

void Pages::organ() {
    page_ = OrganPage;
    static const char* titles[] = {"GREAT", "SWELL", "CHOIR", "SOLO", "PEDAL"};
    for (int d = 0; d < Stop::Divisions; d++) division(d, titles[d]);

    begin("WIND");
    knob("LEVEL", "Organ Level"); knob("SPEECH", "Organ Speech"); knob("WIND", "Organ Wind"); knob("OUT OF TUNE", "Organ Out Of Tune");
    row();
    head("SWELL + TREMULANT");
    flip("TREMULANT", "Organ Tremulant");
    row();
    knob("SWELL BOX", "Organ Swell Box"); knob("SPEED", "Organ Tremulant Speed"); knob("DEPTH", "Organ Tremulant Depth");
    row();
    head("PEDAL");
    flip("PEDAL ALONE ON ITS KEYS", "Organ Pedal Alone");
    row();
    value("PEDAL PLAYS UP TO", "Organ Pedal Up To");
    row();
    head("ROOM");
    const Opt mix = opt("Organ Room"), secs = opt("Organ Room Time"), size = opt("Organ Room Size");
    graph(150, {at("Organ Room Time", .1f, .95f, "Organ Room", .06f, .96f, "Organ Room Size")}).draw = [=, this](Trace& t) {
        // A clap in it, really. Six seconds, from its loudest down to -60 dB.
        static constexpr int Rate = 12000, Bins = 240;
        const std::array<float, 2> now = {v(size), v(secs)};
        if (now != roomOf_ || room_.empty()) {
            roomOf_ = now;
            Room r;
            r.start(Rate);
            r.set(std::round(now[0] * 50) / 50, OrganSound::seconds(now[1]));
            std::vector<float> in(6 * Rate, 0.f), l(in), q(in);
            in[0] = 1;
            r.run(in.data(), in.data(), l.data(), q.data(), int(in.size()), 1);
            room_.assign(Bins, 0);
            for (size_t i = 0; i < l.size(); i++) { float& m = room_[i * Bins / l.size()]; m = std::max(m, std::abs(l[i])); }
            const float most = std::max(1e-9f, *std::max_element(room_.begin(), room_.end()));
            for (float& x : room_) x = std::max(0.f, 1 + 20 * std::log10(std::max(x / most, 1e-9f)) / 60);
        }
        for (size_t i = 0; i < room_.size(); i++) {  // up and down, as loud as it is
            const float x = float(i) / float(room_.size()), y = room_[i] * (.06f + .9f * v(mix)) * .5f;
            t.to(x, .5f + y, i ? .5f : 0);
            t.to(x, .5f - y, .5f);
        }
    };
    row();
    knob("ROOM", "Organ Room"); knob("RINGS FOR", "Organ Room Time"); knob("SIZE", "Organ Room Size");
    row();
}

void Pages::drum() {
    page_ = DrumPage;
    const auto knobs = [this] { return own_.values() + 1 + OrganSound::Knobs + 2 * stops().size(); };
    begin("NES NOISE");
    graph(150).draw = [this, knobs](Trace& t) {  // a hit on middle C, as it is
        const auto* v = knobs();
        const float secs = DrumSound::length(int(std::lround(v[DrumSound::Decay] * 15))) * 1.05f;
        std::vector<float> now(v, v + DrumSound::Knobs);
        if (now != hitOf_) hitOf_ = now, hit_ = DrumSound::hit(v, 48000, secs);
        static constexpr size_t Bins = 320;
        for (size_t i = 0; i < Bins; i++) {
            float lo = 9, hi = -9;
            for (size_t k = i * hit_.size() / Bins; k < (i + 1) * hit_.size() / Bins; k++) lo = std::min(lo, hit_[k]), hi = std::max(hi, hit_[k]);
            const float x = float(i) / Bins;
            t.to(x, .5f + .6f * (i & 1 ? hi : lo), i ? .5f : 0);
            t.to(x, .5f + .6f * (i & 1 ? lo : hi), .5f);
        }
    };
    row();
    const auto sound = [this](const char* name, int metal, int pitch, int slide, int decay) {
        p_.button(name, [=, this] {
            turn(need("Drum Mode"), float(metal));
            turn(need("Drum Pitch"), float(pitch) / 15);
            turn(need("Drum Slide"), float(slide + DrumSound::Slides / 2) / (DrumSound::Slides - 1));
            turn(need("Drum Decay"), float(decay) / 15);
        });
    };
    sound("KICK", 0, 8, -2, 2); sound("SNARE", 0, 10, 0, 3); sound("HAT", 0, 14, 0, 0); sound("CRASH", 0, 12, 0, 12); sound("METAL", 1, 12, 0, 4);
    row();
    list("MODE", "Drum Mode");
    knob("PITCH", "Drum Pitch"); knob("SLIDE", "Drum Slide");
    row();

    head("VOLUME");
    const Opt loud = opt("Drum Volume"), fall = opt("Drum Decay");
    Pull p;                                // the corner where it begins, and where it is over
    p.y = loud; p.at = [=, this] { return Graph::Dot{0, v(loud)}; }; p.per = [] { return std::pair{0.f, 1.f}; };
    Pull q;
    q.x = fall; q.at = [=, this] { return Graph::Dot{(std::round(v(fall) * 15) + 1) / 16, 0}; }; q.per = [] { return std::pair{16 / 15.f, 0.f}; };
    graph(120, {p, q}).draw = [=, this](Trace& t) {
        const float full = std::round(v(loud) * 15), end = (std::round(v(fall) * 15) + 1) / 16;
        for (int i = 0; i < 15; i++) {     // the steps one hears
            const float y = std::ceil(float(15 - i) * full / 15 - 1e-4f) / 15;
            t.to(end * float(i) / 15, y, i ? 1 : 0);
            t.to(end * float(i + 1) / 15, y, 1);
        }
        t.to(end, 0, 1);
    };
    row();
    knob("VOLUME", "Drum Volume"); knob("DECAY", "Drum Decay");
    row();

    head("PLAYING");
    list("KEYS", "Drum Keys");
    list("CHANNELS", "Drum Channels");
    row();
}

void Pages::build() {
    organ();
    drum();
    page_ = First;
    vital_ = !e_.options().empty();
    if (!vital_) return p_.page(0), sync();
    shown_.assign(e_.options().size(), false);
    sound_ = e_.sound();

    begin("SOUND");
    files("PRESET", "Presets", ".vital", [this] { return sound_.name; }, [this](const string& f, string& e) { return e_.loadPreset(f, e); });
    p_.button("SAVE A COPY", [this] { does([this](string& e) { string n = e_.sound().name; return e_.savePreset(n, e) && (e = "saved " + n, true); }); });
    p_.button("PLAIN SOUND", [this] { does([this](string&) { return e_.init(), true; }); });
    p_.endRow();
    head("MACROS");
    knob("ONE", "Macro 1"); knob("TWO", "Macro 2"); knob("THREE", "Macro 3"); knob("FOUR", "Macro 4");
    p_.endRow();
    head("VOICES");
    list("TOO MANY", "Voice Priority");
    list("THE OLD ONE", "Voice Override");
    knob("VOICES", "Polyphony"); knob("TRANSPOSE", "Voice Transpose"); knob("TUNE", "Voice Tune"); knob("VELOCITY", "Velocity Track"); knob("BEND RANGE", "Pitch Bend Range");
    p_.endRow();
    knob("GLIDE", "Portamento Time"); knob("GLIDE BEND", "Portamento Slope"); knob("PITCH WHEEL", "Pitch Wheel"); knob("MOD WHEEL", "Mod Wheel");
    p_.endRow();
    flip("LEGATO", "Legato"); flip("ALWAYS GLIDE", "Portamento Force"); flip("GLIDE BY OCTAVE", "Portamento Scale"); flip("MPE", "MPE Enabled");
    p_.endRow();
    head("OUTPUT");
    list("STEREO", "Stereo Mode");
    list("OVERSAMPLE", "Oversampling");
    knob("VOLUME", "Volume"); knob("VOICE LEVEL", "Voice Amplitude"); knob("STEREO", "Stereo Routing"); knob("BPM", "Beats Per Minute");
    p_.endRow();
    flip("BYPASS", "Bypass");
    p_.endRow();

    const std::vector<string> three = {"1", "2", "3"};
    begin("OSCILLATOR");
    tabs(&osc_, three);
    flip("ON", "Oscillator # Switch"); flip("TRACK KEYS", "Oscillator # Midi Track"); flip("SMOOTH", "Oscillator # Smooth Interpolation");
    row();
    files("WAVETABLE", "Wavetables", ".vitaltable", [this] { return sound_.table[osc_]; }, [this, &n = osc_](const string& f, string& e) { return e_.loadTable(n, f, e); });
    list("GOES TO", "Oscillator # Destination");
    oscGraph(215);
    row();
    value("FRAME", "Oscillator # Wave Frame"); value("PHASE", "Oscillator # Phase");
    row();
    knob("LEVEL", "Oscillator # Level"); knob("PAN", "Oscillator # Pan"); knob("RANDOM", "Oscillator # Phase Randomization"); knob("TRANSPOSE", "Oscillator # Transpose"); knob("TUNE", "Oscillator # Tune");
    row();
    list("WARP", "Oscillator # Distortion Type");
    knob("AMOUNT", "Oscillator # Distortion Amount"); knob("PHASE", "Oscillator # Distortion Phase"); knob("SPREAD", "Oscillator # Distortion Spread");
    row();
    list("MORPH", "Oscillator # Frequency Morph Type");
    knob("AMOUNT", "Oscillator # Frequency Morph Amount"); knob("PHASE", "Oscillator # Frequency Morph Phase"); knob("SPREAD", "Oscillator # Frequency Morph Spread");
    row();

    begin("UNISON");
    tabs(&osc_, three);
    list("STACK", "Oscillator # Stack Style");
    knob("VOICES", "Oscillator # Unison Voices"); knob("DETUNE", "Oscillator # Unison Detune"); knob("BLEND", "Oscillator # Blend"); knob("WIDTH", "Oscillator # Stereo Spread");
    row();
    knob("POWER", "Oscillator # Detune Power"); knob("RANGE", "Oscillator # Detune Range"); knob("FRAMES", "Oscillator # Unison Frame Spread");
    row();
    flip("SPECTRAL", "Oscillator # Spectral Unison");
    row();
    head("TRANSPOSE ONLY TO");
    snap("Oscillator # Transpose Quantize");

    begin("SAMPLE");
    flip("ON", "Sample Switch"); flip("TRACK KEYS", "Sample Keytrack"); flip("LOOP", "Sample Loop"); flip("BOUNCE", "Sample Bounce"); flip("RANDOM", "Sample Random Phase");
    row();
    files("SAMPLE", "Samples", ".wav", [this] { return sound_.sample; }, [this](const string& f, string& e) { return e_.loadSample(f, e); });
    list("GOES TO", "Sample Destination");
    graph(240, {}, "Sample Switch").draw = [this](Trace& t) {
        std::vector<float> y;
        for (float p : sound_.peaks) y.push_back(.5f + p * .5f);
        t.line(y, .12f);
    };
    row();
    knob("LEVEL", "Sample Level"); knob("PAN", "Sample Pan"); knob("TRANSPOSE", "Sample Transpose"); knob("TUNE", "Sample Tune");
    row();
    head("TRANSPOSE ONLY TO");
    snap("Sample Transpose Quantize");

    begin("FILTER");
    tabs(&filter_, {"1", "2"});
    flip("ON", "Filter # Switch"); flip("AFTER THE OTHER", "Filter # FILTER Input");
    row();
    filter("Filter # ");

    begin("ENVELOPE");
    tabs(&env_, {"1", "2", "3", "4", "5", "6"}, {"1 LOUDNESS", "2", "3", "4", "5", "6"});
    envelopeGraph(320);
    row();
    value("DELAY", "Envelope # Delay"); value("ATTACK", "Envelope # Attack"); value("HOLD", "Envelope # Hold"); value("DECAY", "Envelope # Decay"); value("SUSTAIN", "Envelope # Sustain"); value("RELEASE", "Envelope # Release");
    row();
    value("ATTACK BEND", "Envelope # Attack Power"); value("DECAY BEND", "Envelope # Decay Power"); value("RELEASE BEND", "Envelope # Release Power");
    row();

    begin("LFO");
    tabs(&lfo_, {"1", "2", "3", "4", "5", "6", "7", "8"});
    files("SHAPE", "LFOs", ".vitallfo", [this] { return sound_.shape[lfo_]; }, [this, &n = lfo_](const string& f, string& e) { return e_.loadShape(n, f, e); });
    lfoGraph(300);
    row();
    list("PLAYS", "LFO # Sync Type");
    list("SPEED IN", "LFO # Sync");
    knob("TEMPO", "LFO # Tempo"); knob("SECONDS", "LFO # Frequency"); knob("TRANSPOSE", "LFO # Transpose"); knob("TUNE", "LFO # Tune");
    row();
    knob("PHASE", "LFO # Phase"); knob("STEREO", "LFO # Stereo"); knob("DELAY", "LFO # Delay"); knob("FADE IN", "LFO # Fade In"); knob("SMOOTH", "LFO # Smooth Time");
    row();
    p_.toggle("ROUND SHAPE", &round_);
    flip("SMOOTH, NOT FADE", "LFO # Smooth Mode");
    row();

    begin("RANDOM");
    tabs(&random_, {"1", "2", "3", "4"});
    list("STYLE", "Random LFO # Style");
    randomGraph(330);
    row();
    list("SPEED IN", "Random LFO # Sync");
    value("TEMPO", "Random LFO # Tempo"); value("SECONDS", "Random LFO # Frequency"); value("TRANSPOSE", "Random LFO # Transpose"); value("TUNE", "Random LFO # Tune");
    row();
    flip("STEREO", "Random LFO # Stereo"); flip("SYNC", "Random LFO # Sync Type");
    row();

    wires();

    begin("EFFECTS");
    flip("CHORUS", "Chorus Switch"); flip("COMPRESSOR", "Compressor Switch"); flip("DELAY", "Delay Switch");
    row();
    flip("DISTORTION", "Distortion Switch"); flip("EQUALIZER", "EQ Switch"); flip("FLANGER", "Flanger Switch");
    row();
    flip("PHASER", "Phaser Switch"); flip("REVERB", "Reverb Switch"); flip("FILTER", "Filter fx Switch");
    row();
    head("THEIR ORDER");
    p_.choose("EFFECT", [this] {
        std::vector<string> n;
        for (int i : order()) n.push_back(cased(kEffects[i]));
        return n;
    }, [this] { return cased(kEffects[effect_]); }, [this](const string& n) { for (int i = 0; i < kEffectCount; i++) if (n == cased(kEffects[i])) effect_ = i; });
    p_.button("EARLIER", [this] { move(-1); });
    p_.button("LATER", [this] { move(1); });
    row();
    if (const int i = e_.find("Effect Chain Order"); i >= 0) shown_[size_t(i)] = true;
    head("FILTER");
    filter("Filter fx ");

    // Chorus and delay share their kind of filter, and the delay's can be measured alone.
    const auto damper = [this](const string& of, float h) {
        const int from[2] = {need(of + " Filter Cutoff"), need(of + " Filter Spread")}, to[2] = {need("Delay Filter Cutoff"), need("Delay Filter Spread")};
        graph(h, {at(of + " Filter Cutoff", 0, 1, of + " Filter Spread", .08f, .6f)}, of + " Switch").draw = [=, this](Trace& t) {
            std::vector<float> r = ask("damper " + of, {of + " Filter"}, 0, [=](Probe& p, Probe::Values v) {
                for (int i = 0; i < 2; i++) v[size_t(to[i])] = v[size_t(from[i])];
                return p.response(v, "Delay");
            });
            for (float& x : r) x = .86f + x / 48;
            t.line(r);
        };
        row();
    };
    const auto comb = [this](const string& of, float h) {
        graph(h, {at(of + " Center", 0, 1, of + " Feedback", .05f, .95f)}, of + " Switch").draw = [=, this](Trace& t) { t.line(response(of, .68f, 1 / 54.f)); };
        row();
    };

    begin("CHORUS");
    flip("ON", "Chorus Switch");
    row();
    list("SPEED IN", "Chorus Sync");
    damper("Chorus", 104);
    value("CUTOFF", "Chorus Filter Cutoff"); value("SPREAD", "Chorus Filter Spread");
    row();
    knob("MIX", "Chorus Mix"); knob("FEEDBACK", "Chorus Feedback"); knob("DEPTH", "Chorus Mod Depth"); knob("TEMPO", "Chorus Tempo"); knob("SECONDS", "Chorus Frequency");
    row();
    knob("DELAY 1", "Chorus Delay 1"); knob("DELAY 2", "Chorus Delay 2"); knob("VOICES", "Chorus Voices");
    row();
    head("FLANGER");
    flip("ON", "Flanger Switch");
    row();
    list("SPEED IN", "Flanger Sync");
    comb("Flanger", 104);
    value("CENTER", "Flanger Center"); value("FEEDBACK", "Flanger Feedback");
    row();
    knob("MIX", "Flanger Mix"); knob("DEPTH", "Flanger Mod Depth"); knob("STEREO", "Flanger Phase Offset"); knob("TEMPO", "Flanger Tempo"); knob("SECONDS", "Flanger Frequency");
    row();

    begin("PHASER");
    flip("ON", "Phaser Switch");
    row();
    list("SPEED IN", "Phaser Sync");
    comb("Phaser", 150);
    value("CENTER", "Phaser Center"); value("FEEDBACK", "Phaser Feedback"); value("BLEND", "Phaser Blend");
    row();
    knob("MIX", "Phaser Mix"); knob("DEPTH", "Phaser Mod Depth"); knob("STEREO", "Phaser Phase Offset"); knob("TEMPO", "Phaser Tempo"); knob("SECONDS", "Phaser Frequency");
    row();
    head("DISTORTION");
    flip("ON", "Distortion Switch");
    row();
    list("KIND", "Distortion Type");
    list("FILTER", "Distortion Filter Order");
    {
        // In across, out upwards: this one is what a scope in X/Y mode shows.
        const Opt kind = opt("Distortion Type"), order = opt("Distortion Filter Order");
        Pull drive = at("", .5f, .5f, "Distortion Drive", .05f, .95f);
        graph(165, {drive}, "Distortion Switch").draw = [=, this](Trace& t) {
            const std::vector<float> a = ask("through", {"Distortion Type", "Distortion Drive", "Distortion Mix"}, 0, [](Probe& p, const Probe::Values& v) { return p.through(v); });
            if (a.empty()) return;
            if (std::lround(v(kind) * 5) == 5) {  // it is time that this one cuts into steps
                size_t from = 0;
                for (size_t i = 2; i < a.size(); i += 2) if (std::abs(a[i]) > std::abs(a[from])) from = i;
                std::vector<float> y;
                for (size_t i = 0; i < 700; i++) y.push_back(.5f + a[(i * 2 + 1) % a.size()] * .95f);
                return t.line(y, .7f);
            }
            std::array<float, 129> sum{}, n{};
            for (size_t i = 0; i + 1 < a.size(); i += 2) {
                const size_t k = size_t(std::clamp(a[i] + .5f, 0.f, 1.f) * 128);
                sum[k] += a[i + 1], n[k]++;
            }
            bool on = false;
            for (size_t k = 0; k < sum.size(); k++) if (n[k] > 0) t.to(float(k) / 128, .5f + sum[k] / n[k] * .95f, on ? 1 : 0), on = true;
        };
        Graph& g = graph(165, {at("Distortion Filter Cutoff", 0, 1, "Distortion Filter Resonance", .1f, .95f)});
        g.lit = [=, this, on = opt("Distortion Switch")] { return v(on) > .5f && v(order) > .1f; };
        g.draw = [this](Trace& t) { t.line(response("Distortion", .64f, 1 / 60.f)); };
        row();
    }
    value("DRIVE", "Distortion Drive"); value("MIX", "Distortion Mix"); value("CUTOFF", "Distortion Filter Cutoff"); value("RESONANCE", "Distortion Filter Resonance"); value("BLEND", "Distortion Filter Blend");
    row();

    begin("DELAY");
    flip("ON", "Delay Switch");
    row();
    list("STYLE", "Delay Style");
    list("LEFT IN", "Delay Sync");
    list("RIGHT IN", "Delay Sync 2");
    value("L TEMPO", "Delay Tempo"); value("L SECONDS", "Delay Frequency"); value("R TEMPO", "Delay Tempo 2"); value("R SECONDS", "Delay Frequency 2");
    row();
    damper("Delay", 98);
    value("CUTOFF", "Delay Filter Cutoff"); value("SPREAD", "Delay Filter Spread");
    row();
    knob("MIX", "Delay Mix"); knob("FEEDBACK", "Delay Feedback");
    row();
    head("REVERB");
    flip("ON", "Reverb Switch");
    row();
    reverbGraph(98);
    row();
    value("PRE LOW", "Reverb Pre Low Cutoff"); value("LOW CUT", "Reverb Low Cutoff"); value("LOW GAIN", "Reverb Low Gain"); value("PRE HIGH", "Reverb Pre High Cutoff"); value("HIGH CUT", "Reverb High Cutoff"); value("HIGH GAIN", "Reverb High Gain");
    row();
    knob("MIX", "Reverb Mix"); knob("SIZE", "Reverb Size"); knob("TIME", "Reverb Decay Time"); knob("DELAY", "Reverb Delay"); knob("CHORUS", "Reverb Chorus Amount"); knob("ITS SPEED", "Reverb Chorus Frequency");
    row();

    begin("COMPRESSOR");
    flip("ON", "Compressor Switch");
    row();
    list("BANDS", "Compressor Enabled Bands");
    tabs(&band_, {"Low", "Band", "High"}, {"LOW", "MIDDLE", "HIGH"});
    compressorGraph(330);
    row();
    value("GAIN", "Compressor # Gain"); value("ABOVE", "# Upper Threshold"); value("RATIO", "# Upper Ratio"); value("BELOW", "# Lower Threshold"); value("RATIO", "# Lower Ratio");
    row();
    knob("MIX", "Compressor Mix"); knob("ATTACK", "Compressor Attack"); knob("RELEASE", "Compressor Release");
    row();

    begin("EQUALIZER");
    flip("ON", "EQ Switch");
    row();
    {
        std::vector<Pull> all;
        for (const char* b : {"Low", "Band", "High"}) all.push_back(at("EQ " + string(b) + " Cutoff", 0, 1, "EQ " + string(b) + " Gain", .5f - 15 / 42.f, .5f + 15 / 42.f, "EQ " + string(b) + " Resonance"));
        graph(290, all, "EQ Switch").draw = [this](Trace& t) { t.line(response("EQ", .5f, 1 / 42.f)); };
        row();
    }
    for (const char* b : {"Low", "Band", "High"}) {
        head(*b == 'L' ? "LOW" : *b == 'B' ? "MIDDLE" : "HIGH");
        const string o = string("EQ ") + b + " ";
        list("KIND", o + "Mode");
        value("CUTOFF", o + "Cutoff"); value("GAIN", o + "Gain"); value("RESONANCE", o + "Resonance");
        row();
    }
    p_.page(0);
    sync();
}

void Pages::sync() {
    if (p_.shown() >= First && !within(p_.shown())) p_.show(first());
    if (const int v = e_.version(); v != version_) version_ = v, sound_ = e_.sound(), wireWas_ = -1, p_.invalidate();
    if (vital_ && (!asked_ || sound_.tables != tablesAre_)) {  // the probe plays the same ones
        asked_ = true;
        tablesAre_ = sound_.tables;
        e_.post([this, here = std::weak_ptr<bool>(here_), t = tablesAre_] {
            string e;
            if (!here.expired() && probe_->load(e_.plain(), t, e)) tables_++;
        }, true);
    }
    if ((editVersion_ != version_ || editIs_ != lfo_) && !edited_) editVersion_ = version_, editIs_ = lfo_, edit_ = sound_.line[lfo_], round_ = roundWas_ = edit_.smooth, p_.invalidate();
    if (round_ != roundWas_) {
        roundWas_ = edit_.smooth = round_;
        does([this, n = lfo_, l = edit_](string& e) { return e_.drawShape(n, l, e); });
    }
    if (const int w = e_.words(); w != words_) words_ = w, p_.invalidate();
    if (wire_ != wireWas_) {  // the ends of the chosen wire
        wireWas_ = wire_;
        source_ = sound_.wire[wire_].source;
        target_ = sound_.wire[wire_].target;
        const int t = e_.findSaved(target_);
        group_ = t < 0 ? "" : split(e_.options()[size_t(t)].shown).first;
        p_.invalidate();
    }
    for (Bind& b : binds_) {
        const int i = b.option();
        if (i < 0) continue;
        const float v = value(i);
        const auto step = [&](float x) { return int(std::lround(x * float(b.count - 1))); };
        if (i != b.was || v != b.seen) {   // Vital's side changed
            const bool first = b.was == -2;
            b.was = i; b.seen = v;
            b.f = v; b.i = step(v); b.b = v > .5f;
            if (!first) p_.invalidate();
        } else if (float n = b.kind == Bind::Knob ? b.f : b.kind == Bind::List ? (b.i == step(v) ? v : float(b.i) / float(b.count - 1)) : (b.b == (v > .5f) ? v : float(b.b)); n != v) {
            turn(i, n);
            b.seen = b.f = n;
            p_.invalidate();
        }
    }
    for (Snap& s : snaps_) {
        const int o = s.option();
        if (o < 0) continue;
        const float v = e_.value(o);
        if (v != s.seen || o != s.was) {
            s.seen = v; s.was = o;
            const int bits = int(std::lround(double(v) * 8191));
            for (int i = 0; i < 13; i++) s.note[i] = s.had[i] = bits >> i & 1;
            p_.invalidate();
        } else if (!std::equal(s.note, s.note + 13, s.had)) {
            int bits = 0;
            for (int i = 0; i < 13; i++) bits |= int(s.had[i] = s.note[i]) << i;
            e_.turn(o, s.seen = float(bits / 8191.));
        }
    }
}

std::vector<string> Pages::missing() const {
    std::vector<string> n;
    for (size_t i = 0; i < shown_.size(); i++) if (!shown_[i]) n.push_back(e_.options()[i].shown);
    return n;
}
