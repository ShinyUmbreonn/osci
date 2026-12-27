#include "morph.h"
#include "glb.h"
#include "wire.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <locale>
#include <map>
#include <random>
#include <sndfile.h>
#include <sstream>
#include <thread>
#include <tuple>

static Dot operator-(Dot a, Dot b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static Dot mix(Dot a, Dot b, float u) { return {a.x + (b.x - a.x) * u, a.y + (b.y - a.y) * u, a.z + (b.z - a.z) * u}; }
static float dot(Dot a, Dot b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static float size(Dot a) { return std::sqrt(dot(a, a)); }
static float dist(Dot a, Dot b) { return size(a - b); }

// ---------------------------------------------------------------------------
std::vector<Edge> loadModel(const std::string& path, std::string& error) {
    std::ifstream f(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
    std::string all(std::istreambuf_iterator<char>(f), {});
    if (all.empty()) { error = "can't read that file"; return {}; }
    if (all.size() > (300u << 20)) { error = "that model is too big"; return {}; }
    std::vector<Dot> raw;
    std::vector<std::vector<size_t>> faces;
    std::vector<std::pair<size_t, size_t>> loose;  // OBJ lines
    std::string end = path.size() > 4 ? path.substr(path.size() - 4) : "";
    for (char& c : end) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (end == ".stl") {
        uint32_t n = 0;
        if (all.size() >= 84) memcpy(&n, &all[80], 4);
        if (all.size() >= 84 && all.size() == 84 + size_t(n) * 50)
            for (size_t i = 0; i < n; i++) {
                for (size_t k = 0; k < 3; k++) {
                    float v[3];
                    memcpy(v, &all[84 + i * 50 + 12 + k * 12], 12);
                    raw.push_back({v[0], v[2], -v[1]});  // STL files mostly have z up
                }
                faces.push_back({i * 3, i * 3 + 1, i * 3 + 2});
            }
        else {
            std::istringstream s(all);
            s.imbue(std::locale::classic());
            for (std::string w; s >> w;)
                if (w == "vertex") {
                    float v[3];
                    if (!(s >> v[0] >> v[1] >> v[2])) break;
                    raw.push_back({v[0], v[2], -v[1]});
                    if (raw.size() % 3 == 0) faces.push_back({raw.size() - 3, raw.size() - 2, raw.size() - 1});
                }
        }
    } else if (end == ".glb") {
        if (!readGlb(all, raw, faces, loose, error)) return {};
    } else {
        std::istringstream s(all);
        for (std::string line, w; std::getline(s, line);) {
            std::istringstream t(line);
            t.imbue(std::locale::classic());
            if (!(t >> w)) continue;
            if (w == "v") {
                Dot d;
                if (t >> d.x >> d.y >> d.z) raw.push_back(d);
            } else if (w == "f" || w == "l") {
                std::vector<size_t> face;
                while (t >> w) {
                    const long i = strtol(w.c_str(), nullptr, 10), k = i < 0 ? long(raw.size()) + i : i - 1;
                    if (k >= 0 && k < long(raw.size())) face.push_back(size_t(k));
                }
                if (line[line.find_first_not_of(" \t")] == 'f') { if (face.size() > 2) faces.push_back(face); }
                else for (size_t i = 1; i < face.size(); i++) loose.push_back({face[i - 1], face[i]});
            }
        }
    }
    std::erase_if(faces, [&](auto& a) { return std::any_of(a.begin(), a.end(), [&](size_t i) { return !std::isfinite(raw[i].x + raw[i].y + raw[i].z); }); });
    if (faces.empty() && loose.empty()) { error = "no model in that file (osci takes glb, obj and stl)"; return {}; }

    Dot lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    auto grow = [&](size_t i) {
        const Dot d = raw[i];
        lo = {std::min(lo.x, d.x), std::min(lo.y, d.y), std::min(lo.z, d.z)};
        hi = {std::max(hi.x, d.x), std::max(hi.y, d.y), std::max(hi.z, d.z)};
    };
    for (auto& a : faces) for (size_t i : a) grow(i);
    for (auto& [a, b] : loose) grow(a), grow(b);
    const Dot mid = mix(lo, hi, .5f);
    float reach = 1e-20f;  // fits however it turns
    for (auto& a : faces) for (size_t i : a) reach = std::max(reach, dist(raw[i], mid));
    for (auto& [a, b] : loose) reach = std::max({reach, dist(raw[a], mid), dist(raw[b], mid)});

    // Points at the same place are one.
    std::map<std::tuple<int, int, int>, size_t> known;
    std::vector<Dot> v;
    std::vector<size_t> to(raw.size());
    for (size_t i = 0; i < raw.size(); i++) {
        Dot d = raw[i] - mid;
        d = {d.x / reach, d.y / reach, d.z / reach};
        if (!(size(d) < 1.01f)) continue;
        auto [at, fresh] = known.try_emplace({int(std::lround(d.x * 2e4f)), int(std::lround(d.y * 2e4f)), int(std::lround(d.z * 2e4f))}, v.size());
        if (fresh) v.push_back(d);
        to[i] = at->second;
    }
    // Every edge once. Only cuts through flat areas are left out: an STL or GLB is all triangles, and in
    // an OBJ it's the diagonal of a four-sided face. Those aren't part of the model.
    struct Seen { Edge e; bool cut = false; };
    std::map<std::pair<size_t, size_t>, Seen> edges;
    const bool stl = end == ".stl" || end == ".glb";
    for (auto& a : faces) {
        Dot n;
        float longest = 0;
        for (size_t i = 0; i < a.size(); i++) {
            const Dot p = v[to[a[i]]], q = v[to[a[(i + 1) % a.size()]]];
            n.x += (p.y - q.y) * (p.z + q.z); n.y += (p.z - q.z) * (p.x + q.x); n.z += (p.x - q.x) * (p.y + q.y);
            longest = std::max(longest, dist(p, q));
        }
        const float k = size(n);
        if (!(k > 1e-12f)) continue;
        n = {n.x / k, n.y / k, n.z / k};
        for (size_t i = 0; i < a.size(); i++) {
            size_t p = to[a[i]], q = to[a[(i + 1) % a.size()]];
            if (p == q) continue;
            auto [at, fresh] = edges.try_emplace({std::min(p, q), std::max(p, q)});
            Seen& s = at->second;
            const bool diagonal = stl || (a.size() == 3 && dist(v[p], v[q]) > .9999f * longest);
            if (fresh) s.e.a = v[p], s.e.b = v[q], s.cut = diagonal;
            if (s.e.faces < 2) s.e.n[s.e.faces] = n;
            if (++s.e.faces == 2) {
                const float c = std::clamp(dot(s.e.n[0], n), -1.f, 1.f);
                s.cut = s.cut && diagonal && c > .9999f;
                s.e.weight = std::clamp(std::acos(c) / .6f, .12f, 1.f);  // sharp ones are bright, round areas dim
            } else if (s.e.faces > 2) s.e.weight = 1, s.cut = false;
        }
    }
    std::vector<Edge> out;
    for (auto& [k, s] : edges) if (!s.cut || s.e.faces != 2) out.push_back(s.e);
    for (auto [a, b] : loose) if (to[a] != to[b]) { Edge e; e.a = v[to[a]]; e.b = v[to[b]]; out.push_back(e); }
    if (out.empty()) error = "that model has no edges";
    return out;
}

// ---------------------------------------------------------------------------
struct Chain {                            // a line in one stroke
    std::vector<Dot> p;
    std::vector<float> weight;            // of each piece, and the edge it is
    std::vector<uint32_t> edge;
};

// Points along the chains, each the middle of a dash that follows the line. Dashes overlap by
// half, so that there are no gaps.
void Path::lay(const std::vector<Chain>& chains, double step) {
    struct Point { Dash d; Dot mid; uint32_t edge; };
    std::vector<Point> all;
    float tiny = 0;                       // details of a model that a small copy has no room for
    if (copies() > 1 && !edges.empty()) {
        for (const Chain& c : chains) {
            float whole = 0;
            for (size_t i = 1; i < c.p.size(); i++) whole += dist(c.p[i - 1], c.p[i]);
            tiny = std::max(tiny, whole / 2);
        }
        tiny = std::min(tiny, .04f * float(std::max(cols, rows)));
    }
    double next = step / 2;               // carried on from chain to chain: short ones get their share
    for (const Chain& c : chains) {
        std::vector<float> at{0};
        for (size_t i = 1; i < c.p.size(); i++) at.push_back(at.back() + dist(c.p[i - 1], c.p[i]));
        const float whole = at.back();
        if (whole < tiny) continue;
        auto spot = [&](float s) {
            size_t i = size_t(std::upper_bound(at.begin(), at.end(), s) - at.begin());
            i = std::clamp<size_t>(i, 1, at.size() - 1);
            return mix(c.p[i - 1], c.p[i], std::clamp((s - at[i - 1]) / std::max(1e-9f, at[i] - at[i - 1]), 0.f, 1.f));
        };
        for (size_t i = 1; i < at.size(); i++) {
            const float d = at[i] - at[i - 1], w = c.weight[i - 1];
            const double len = double(d * w);
            for (; next < len; next += step) {
                const float half = std::min({float(step) / w, .06f * float(std::max(cols, rows)), whole / 2});
                const float s = std::clamp(at[i - 1] + float(next / len) * d, half, whole - half);
                Point q;
                for (int j = 0; j < 4; j++) {
                    q.d[size_t(j)] = spot(s + half * (float(j) * 2 / 3 - 1));
                    q.mid = {q.mid.x + q.d[size_t(j)].x / 4, q.mid.y + q.d[size_t(j)].y / 4, q.mid.z + q.d[size_t(j)].z / 4};
                }
                q.edge = c.edge.empty() ? 0 : c.edge[i - 1];
                all.push_back(q);
            }
            next -= len;
        }
    }
    std::shuffle(all.begin(), all.end(), std::minstd_rand(1));
    for (const Point& q : all) {
        x.push_back(q.mid.x); y.push_back(q.mid.y); z.push_back(q.mid.z);
        dash.push_back(q.d);
        edge.push_back(q.edge);
        radius = std::max(radius, ::size(q.mid));
    }
}

Path::Path(const std::vector<Line>& in, int c, int r) : cols(c), rows(r) {
    std::vector<Chain> chains;
    double total = 0;
    for (const Line& l : in) {
        if (l.empty()) continue;
        Chain c;
        c.p = l;
        float len = 0;
        for (size_t i = 1; i < l.size(); i++) len += dist(l[i - 1], l[i]);
        if (len < .004f) {  // a dot
            c.p.clear();
            for (int i = 0; i <= 16; i++) c.p.push_back({l[0].x + .012f * std::cos(float(i % 16) * .3926991f), l[0].y + .012f * std::sin(float(i % 16) * .3926991f), l[0].z});
            len = .075f;
        }
        c.weight.assign(c.p.size() - 1, 1.f);
        total += len;
        chains.push_back(std::move(c));
    }
    lay(chains, std::max(.016, total / 4000) * std::max(cols, rows));
}

Path::Path(std::vector<Edge> model, int c, int r) : edges(std::move(model)), cols(c), rows(r) {
    // Edges that carry on from one another, as around a circle, become one line.
    std::map<std::tuple<float, float, float>, std::vector<uint32_t>> at;
    auto key = [](Dot d) { return std::tuple(d.x, d.y, d.z); };
    double total = 0;
    float faint = 0;                      // small copies do without
    for (const Edge& e : edges) faint = std::max(faint, e.weight / 2);
    faint = c * r == 1 ? 0 : std::min(faint, .08f * float(std::max(c, r)));
    for (size_t i = 0; i < edges.size(); i++) {
        at[key(edges[i].a)].push_back(uint32_t(i));
        at[key(edges[i].b)].push_back(uint32_t(i));
        if (edges[i].weight < faint) edges[i].weight = 1e-6f;
        total += double(dist(edges[i].a, edges[i].b) * edges[i].weight);
    }
    std::vector<bool> used(edges.size());
    std::vector<Chain> chains;
    for (size_t i = 0; i < edges.size(); i++) {
        if (used[i]) continue;
        used[i] = true;
        Chain c{{edges[i].a, edges[i].b}, {edges[i].weight}, {uint32_t(i)}};
        for (int side = 0; side < 2; side++) {
            for (;;) {
                const Dot here = c.p.back(), way = here - c.p[c.p.size() - 2];
                float best = .7f;
                uint32_t to = 0;
                for (uint32_t e : at[key(here)]) {
                    if (used[e]) continue;
                    const Dot on = (key(edges[e].a) == key(here) ? edges[e].b : edges[e].a) - here;
                    const float turn = dot(on, way) / (::size(on) * ::size(way) + 1e-12f) - .3f * std::abs(edges[e].weight - c.weight.back());
                    if (turn > best) best = turn, to = e + 1;
                }
                if (!to) break;
                const Edge& e = edges[to - 1];
                used[to - 1] = true;
                c.p.push_back(key(e.a) == key(here) ? e.b : e.a);
                c.weight.push_back(e.weight);
                c.edge.push_back(to - 1);
            }
            std::reverse(c.p.begin(), c.p.end());
            std::reverse(c.weight.begin(), c.weight.end());
            std::reverse(c.edge.begin(), c.edge.end());
        }
        chains.push_back(std::move(c));
    }
    lay(chains, std::clamp(total / 4000, .02, .12) * std::max(cols, rows));  // small ones need fewer, but as long
}

int Morph::factor(int rate, bool file) {
    int k = 4;
    while (int64_t(rate) * k * 2 <= (file ? 400000 : 800000)) k *= 2;
    return k;
}

void Morph::start(int rate, bool file) {
    rate_ = rate;
    hold_ = file ? 2 : 4;
    hops_ = factor(rate, file) / hold_;
    const double fs = double(rate) * hops_;
    // How the misses are spread over the frequencies: least where ears are keenest (A-weighting),
    // most where they hear nothing. The filter with that response reacts to the past only.
    constexpr int N = 2048;
    std::vector<double> want(N);
    double mean = 0;
    for (int i = 0; i < N; i++) {
        const double f = std::min(i, N - i) * fs / N, q = f * f, a = 12194. * 12194;
        double db = 20 * std::log10(1.26 * a * q * q / ((q + 424.4) * std::sqrt((q + 11599.3) * (q + 544496.4)) * (q + a)) + 1e-9);
        if (f > 5000) db = f < 14000 ? std::max(db, -2.) : std::min(db, -2 - (f - 14000) / 4000 * 30);
        want[size_t(i)] = -std::max(db, -30.);
        mean += want[size_t(i)] / N;
    }
    double c[Taps + 1]{}, h[Taps + 1]{1};
    for (int n = 1; n <= Taps; n++) {
        for (int i = 0; i < N; i++) c[n] += (want[size_t(i)] - mean) * std::cos(2 * M_PI * i * n / N) * 2 / N;
        c[n] *= std::log(10.) / 20 * .85;
        for (int k = 1; k <= n; k++) h[n] += k * c[k] * h[n - k] / n;
    }
    for (int n = 0; n <= Taps; n++) shape_[n] = float(h[n]);
    // What ears hear of it.
    const double cut = std::min(14500., .42 * rate) / fs;
    double sum = 0;
    for (int i = 0; i < Low; i++) {
        const double t = i - (Low - 1) / 2., w = .42 + .5 * std::cos(2 * M_PI * t / Low) + .08 * std::cos(4 * M_PI * t / Low);
        sum += low_[i] = float(std::sin(2 * M_PI * cut * t) / (M_PI * t) * w);
    }
    for (float& v : low_) v /= float(sum);
    std::fill(std::begin(ex_), std::end(ex_), 0.f);
    std::fill(std::begin(ey_), std::end(ey_), 0.f);
    std::fill(std::begin(px_), std::end(px_), 0.f);
    std::fill(std::begin(py_), std::end(py_), 0.f);
    for (Frame& f : past_) f = {0, 0};
    env_ = dcx_ = dcy_ = 0;
    path_ = nullptr;
}

Dot Morph::show(Dot d) const {
    if (flat_ && d.z == 0) return {d.x * Scale, d.y * Scale};
    const float a = d.x * ca_ + d.z * sa_, b = d.z * ca_ - d.x * sa_;
    const float k = 3.2f / (3.2f - d.y * st_ - b * ct_) * fit_ * Scale;  // perspective
    return {a * k, (d.y * ct_ - b * st_) * k};
}

Dot Morph::place(Dot d, size_t copy) const {
    const int c = path_->cols, r = path_->rows;
    if (c * r == 1) return d;
    const float half = std::min(1.f / float(c), .8f / float(r));  // the screen is 10 by 8
    d = {d.x * fill_, d.y * fill_};
    const int x = int(copy) % c, y = int(copy) / c;
    return {d.x * half + float(2 * x + 1 - c) * half, d.y * half + float(r - 1 - 2 * y) * half};
}

// Edges whose faces all look away are behind the model.
void Morph::cull() {
    const Path& p = *path_;
    culled_ = solid && !p.edges.empty();
    if (!culled_) return;
    hidden_.resize(p.edges.size());
    for (size_t i = 0; i < p.edges.size(); i++) {
        const Edge& e = p.edges[i];
        // The eye is at 3.2 in front. Seen from the model:
        const Dot eye{-3.2f * ct_ * sa_, 3.2f * st_, 3.2f * ct_ * ca_};
        const Dot d = eye - e.a;
        hidden_[i] = e.faces == 2 && dot(d, e.n[0]) < 0 && dot(d, e.n[1]) < 0;
    }
}

static constexpr float Gone = 1e6f;       // points that can't be seen
void Morph::project(size_t b) {
    const Path& p = *path_;
    const size_t all = sx_.size(), from = all * b / drawn_.size(), to = all * (b + 1) / drawn_.size(), copies = p.copies();
    Dot at[64];
    for (size_t c = 0; c < copies; c++) at[c] = place({0, 0}, c);
    const float small = copies == 1 ? 1 : place({1, 0}, 0).x - at[0].x;
    for (size_t v = from; v < to;) {
        const size_t i = v / copies, end = std::min(to, (i + 1) * copies);
        Dot d = show({p.x[i], p.y[i], p.z[i]});
        if (culled_ && hidden_[p.edge[i]]) for (; v < end; v++) sx_[v] = Gone;
        else for (size_t c = v % copies; v < end; v++, c++) sx_[v] = d.x * small + at[c].x, sy_[v] = d.y * small + at[c].y;
    }
    drawn_[b] = hop_;
}

// Where the picture is, and how far the average may stray before no points are left beyond it.
void Morph::measure() {
    const size_t n = path_->size(), step = std::max<size_t>(1, n / 1500);
    double mx = 0, my = 0, xx = 0, yy = 0, xy = 0, c = 0;
    std::vector<Dot> d;
    for (size_t i = 0; i < n; i += step) {
        if (culled_ && hidden_[path_->edge[i]]) continue;
        const Dot q = place(show({path_->x[i], path_->y[i], path_->z[i]}), d.size() % path_->copies());
        d.push_back(q);
        mx += q.x; my += q.y; c++;
    }
    c = std::max(c, 1.); mx /= c; my /= c;
    for (Dot q : d) xx += (q.x - mx) * (q.x - mx), yy += (q.y - my) * (q.y - my), xy += (q.x - mx) * (q.y - my);
    const double t = .5 * std::atan2(2 * xy, xx - yy);
    ux_ = float(std::cos(t)); uy_ = float(std::sin(t));
    if (ux_ + uy_ < 0) ux_ = -ux_, uy_ = -uy_;
    cx_ = float(mx); cy_ = float(my);
    float lo1 = 0, hi1 = 0, lo2 = 0, hi2 = 0;
    for (Dot q : d) {
        const float a = (q.x - cx_) * ux_ + (q.y - cy_) * uy_, b = (q.y - cy_) * ux_ - (q.x - cx_) * uy_;
        lo1 = std::min(lo1, a); hi1 = std::max(hi1, a); lo2 = std::min(lo2, b); hi2 = std::max(hi2, b);
    }
    a1_ = std::min(hi1, -lo1); a2_ = std::min({hi2, -lo2, a1_ * 1.2f});
    // The song gets as much room along both axes of the picture as there is. In one that is just
    // a line there is only one, which then has to carry all of it.
    const float thin = 1 - std::min(1.f, a2_ / (a1_ + 1e-6f)), lost = 1 - std::min(1.f, (ux_ + uy_) * .7072f);
    const float room = .5f, g1 = room * a1_, g2 = room * a2_, both = thin * lost * .7f * g1;
    aim_[0] = cx_; aim_[1] = cy_;
    aim_[2] = g1 * ux_ * ux_ + g2 * uy_ * uy_ + both * ux_;
    aim_[3] = (g1 - g2) * ux_ * uy_ + both * ux_;
    aim_[4] = (g1 - g2) * ux_ * uy_ + both * uy_;
    aim_[5] = g1 * uy_ * uy_ + g2 * ux_ * ux_ + both * uy_;
}

// The inverse of the matrix, short of blowing up noise where the picture is too thin to carry anything.
void Morph::undo() {
    const float a = fitNow_[2], b = fitNow_[3], c = fitNow_[4], d = fitNow_[5];
    const float least = .02f * (a * a + b * b + c * c + d * d) + 1e-5f;
    const float p = a * a + c * c + least, q = a * b + c * d, r = b * b + d * d + least, det = p * r - q * q;
    back_[0] = (r * a - q * b) / det; back_[1] = (r * c - q * d) / det;
    back_[2] = (p * b - q * a) / det; back_[3] = (p * d - q * c) / det;
}

void Morph::run(const Frame* song, size_t n, Frame* beam, Frame* heard) {
    const int k = hops_ * hold_;
    {
        std::lock_guard g(lock_);
        if (path_ != next_) {
            path_ = next_;
            const size_t c = path_ ? path_->size() * path_->copies() : 0;
            sx_.assign(c, 0); sy_.assign(c, 0);
            seen_.assign(c, 0);
            drawn_.assign((c + Block - 1) / Block, 0);
            block_ = 0; hop_ = 0; ago_ = 0;
            fitted_ = nullptr;
            snap_ = true;
            if (c) { flat_ = false; ca_ = 1; sa_ = 0; }
        }
    }
    if (!path_ || !path_->size()) {
        for (size_t i = 0; i < n; i++) { heard[i] = song[i]; for (int j = 0; j < k; j++) beam[i * size_t(k) + size_t(j)] = song[i]; }
        return;
    }
    const Path& p = *path_;
    const size_t blocks = drawn_.size(), all = sx_.size(), copies = p.copies();
    const float fs = float(rate_) * float(hops_), m = std::clamp(amount.load(), 0.f, 1.f);
    // Points gain appeal the longer they were not drawn, in turns of all of them.
    const float wait = (.3f * (1 - m) + .02f) * (copies > 1 ? 3.f : 1.f), turnOf = 1 / float(all);
    const float patience = copies > 1 ? 12.f : 4.f;
    const float slow = 1 - std::exp(-6.2832f * 12 / float(rate_)), follow = 1 - std::exp(-1 / (.025f * fs));
    const float spinning = spin.load(), tilted = tilt.load();
    fit_ = .95f / std::max(.95f, 3.2f * p.radius / std::sqrt(10.24f - std::min(9.f, p.radius * p.radius)));
    if (copies == 1) fill_ = 1;
    else if (fitted_ != path_.get() || fitTilt_ != tilted || fitSpins_ != (spinning != 0)) {
        // As big as they can be without touching, however far they turn.
        fitted_ = path_.get(); fitTilt_ = tilted; fitSpins_ = spinning != 0;
        float most = .01f;
        ct_ = std::cos(tilted); st_ = std::sin(tilted);
        const size_t step = std::max<size_t>(1, p.size() / 400);
        for (int turn = 0; turn < (spinning == 0 ? 1 : 32); turn++) {
            ca_ = std::cos(float(turn) * .19634954f); sa_ = std::sin(float(turn) * .19634954f);
            for (size_t i = 0; i < p.size(); i += step) { const Dot d = show({p.x[i], p.y[i], p.z[i]}); most = std::max({most, std::abs(d.x), std::abs(d.y)}); }
        }
        fill_ = .97f / most;
        ca_ = std::cos(float(turn_) * 6.2831853f); sa_ = std::sin(float(turn_) * 6.2831853f);
    }
    for (size_t i = 0; i < n; i++) {
        past_[0] = past_[1]; past_[1] = past_[2]; past_[2] = past_[3]; past_[3] = song[i];
        env_ = loudness(env_, song[i], rate_);
        const float even = 1 / env_;
        for (int h = 0; h < hops_; h++, hop_++) {
            if (hop_ % 256 == 0) {
                turn_ = spinning == 0 ? 0 : std::fmod(turn_ + 256. * spinning / double(fs), 1.);
                angle_ = turn_;
                ca_ = std::cos(float(turn_) * 6.2831853f); sa_ = std::sin(float(turn_) * 6.2831853f);
                ct_ = std::cos(tilted); st_ = std::sin(tilted);
                const bool was = flat_;
                flat_ = spinning == 0 && std::abs(tilted) < 1e-4f && p.radius < 1.5f && std::all_of(p.z.begin(), p.z.begin() + long(std::min<size_t>(64, p.size())), [](float z) { return z == 0; });
                if (hop_ % 1024 == 0) cull();
                if (!flat_ || !was || hop_ == 0) measure();
                if (snap_) std::copy_n(aim_, Fits, glide_), std::copy_n(aim_, Fits, fitNow_), snap_ = false;
                if (flat_ != was || hop_ == 0) for (size_t b = 0; b < blocks; b++) project(b);
            }
            // The song between its samples (Catmull and Rom).
            const float t = float(h) / float(hops_);
            auto between = [&](float a, float b, float c, float d) { return b + .5f * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a))); };
            const float l = between(past_[0].l, past_[1].l, past_[2].l, past_[3].l) * even, r = between(past_[0].r, past_[1].r, past_[2].r, past_[3].r) * even;
            for (int j = 0; j < Fits; j++) glide_[j] += follow * (aim_[j] - glide_[j]), fitNow_[j] += follow * (glide_[j] - fitNow_[j]);
            if (hop_ % 16 == 0) undo();
            const float x = fitNow_[0] + fitNow_[2] * l + fitNow_[3] * r, y = fitNow_[1] + fitNow_[4] * l + fitNow_[5] * r;
            float vx = x, vy = y;
            for (int j = 1; j <= Taps; j++) {
                const unsigned q = (ago_ - unsigned(j)) % unsigned(Taps);
                vx += shape_[j] * ex_[q]; vy += shape_[j] * ey_[q];
            }
            if (++block_ >= blocks) block_ = 0;
            if (!flat_ && hop_ - drawn_[block_] >= 64) project(block_);
            const size_t from = all * block_ / blocks, c = all * (block_ + 1) / blocks - from;
            const float *sx = &sx_[from], *sy = &sy_[from], *seen = &seen_[from];
            const float now = float(hop_ % 16777216u) * turnOf;
            if (hop_ % 16777216u == 0) std::fill(seen_.begin(), seen_.end(), 0.f);
            for (size_t j = 0; j < c; j++) {
                const float ax = sx[j] - vx, ay = sy[j] - vy;
                cost_[j] = ax * ax + ay * ay - wait * std::min(patience, now - seen[j]);
            }
            size_t best = 0;
            float least = cost_[0];
            for (size_t j = 1; j < c; j++) if (cost_[j] < least) least = cost_[j], best = j;
            best += from;
            seen_[best] = now;
            const float qx = sx_[best], qy = sy_[best];
            float mx = qx - vx, my = qy - vy;
            if (const float e = std::hypot(mx, my); e > 1) {  // running away: forget some of it
                mx /= e; my /= e;
                for (float& v : ex_) v *= .6f;
                for (float& v : ey_) v *= .6f;
            }
            ex_[ago_ % unsigned(Taps)] = mx; ey_[ago_ % unsigned(Taps)] = my;
            ago_++;
            for (int j = 0; j < hold_; j++) {
                const Dot d = place(show(p.dash[best / copies][size_t(hold_ == 4 ? j : j * 3)]), best % copies);
                beam[(i * size_t(hops_) + size_t(h)) * size_t(hold_) + size_t(j)] = {std::clamp(d.x, -1.f, 1.f), std::clamp(d.y, -1.f, 1.f)};
            }
            // For the ears it is put back to where the song was, and as loud as the song was.
            const float ox = (qx - fitNow_[0]) * env_, oy = (qy - fitNow_[1]) * env_;
            px_[at_] = back_[0] * ox + back_[1] * oy; py_[at_] = back_[2] * ox + back_[3] * oy;
            at_ = (at_ + 1) % Low;
        }
        float l = 0, r = 0;
        for (unsigned j = 0; j < Low; j++) l += low_[j] * px_[(at_ + j) % Low], r += low_[j] * py_[(at_ + j) % Low];
        dcx_ += slow * (l - dcx_); dcy_ += slow * (r - dcy_);
        heard[i] = {std::clamp(l - dcx_, -1.f, 1.f), std::clamp(r - dcy_, -1.f, 1.f)};
    }
}

float Morph::loudness(float before, Frame f, int rate) {
    static thread_local int was = 0;
    static thread_local float fall = 0;
    if (was != rate) was = rate, fall = std::exp(-1.f / (4 * float(rate)));
    return std::max({before * fall, std::abs(f.l), std::abs(f.r), .02f});
}

void Morph::jump(double seconds, float loudness) {
    env_ = loudness;
    turn_ = std::fmod(seconds * double(spin.load()), 1.);
}

std::vector<Frame> stillOf(Morph& like, const std::vector<Edge>& edges, int rate, double angle) {
    Morph m;
    m.like(like);
    const auto p = m.path();
    if (!p || edges.empty()) return {};
    if (m.spin != 0) m.spin = 1e-9f;      // turned as it is, but not turning
    m.start(rate);
    const Frame none[16]{};
    std::vector<Frame> heard(16), out(16 * size_t(Morph::factor(rate)));
    m.run(none, 16, out.data(), heard.data());  // finds out where the copies go
    out.clear();
    Wire w;
    w.set(edges);
    w.tilt = m.tilt.load(); w.solid = m.solid.load();
    w.turn(m.spin == 0 ? 0 : angle);
    const size_t copies = p->copies();
    const double fast = double(rate) * Morph::factor(rate);
    // Often enough not to flicker, if that leaves time for the details.
    const double rounds = std::clamp(fast / double(copies) / (fast / double(w.hertz()) / 24), 24., 75.);
    if (copies == 1) { w.loop(fast, out); return out; }
    std::vector<Frame> one;
    w.loop(fast, one, rounds * double(copies));
    for (size_t c = 0; c < copies; c++)
        for (const Frame& f : one) {
            const Dot d = m.place({f.l, f.r}, c);
            out.push_back({d.x, d.y});
        }
    return out;
}

void Morph::like(Morph& o) {
    amount = o.amount.load(); spin = o.spin.load(); tilt = o.tilt.load(); solid = o.solid.load();
    set(o.path());
}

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
