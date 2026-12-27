#include "wire.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <queue>
#include <tuple>

static float between(Dot a, Dot b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }

void Wire::set(const std::vector<Edge>& model) {
    points_.clear(); edges_.clear(); steps_.clear();
    routed_ = begun_ = false;
    start_ = -1;
    turn_ = carry_ = 0;
    std::map<std::tuple<float, float, float>, int> known;
    auto point = [&](Dot d) {
        auto [at, fresh] = known.try_emplace({d.x, d.y, d.z}, int(points_.size()));
        if (fresh) points_.push_back(d);
        return at->second;
    };
    float reach = .01f;
    for (const Edge& e : model) {
        Side s{{e.n[0], e.n[1]}, point(e.a), point(e.b), e.faces, std::max(.25f, e.weight), between(e.a, e.b)};
        if (s.a == s.b) continue;
        for (Dot d : {e.a, e.b}) reach = std::max(reach, between(d, {}));
        edges_.push_back(s);
    }
    thin();
    double total = 0;
    for (const Side& s : edges_) total += double(s.length * s.weight);
    first_.assign(points_.size() + 1, 0);
    for (const Side& s : edges_) first_[size_t(s.a) + 1]++, first_[size_t(s.b) + 1]++;
    for (size_t i = 1; i < first_.size(); i++) first_[i] += first_[i - 1];
    near_.resize(edges_.size() * 2);
    std::vector<int> fill(first_);
    for (size_t i = 0; i < edges_.size(); i++) near_[size_t(fill[size_t(edges_[i].a)]++)] = near_[size_t(fill[size_t(edges_[i].b)]++)] = int(i);
    passes_.assign(edges_.size(), 0);
    hidden_.assign(edges_.size(), 0);
    was_.clear();
    fit_ = .95f / std::max(.95f, 3.2f * reach / std::sqrt(10.24f - std::min(9.f, reach * reach)));
    flat_ = std::all_of(points_.begin(), points_.end(), [](Dot d) { return d.z == 0; });
    // The more there is to draw, the lower: about .04 of the way from middle to rim per sample at 48 kHz.
    natural_ = float(std::clamp(48000 * .04 / std::max(1., total * .7), 20., 80.));
}

// No beam gets around a model of a hundred thousand edges in time. Of those it keeps the lines that
// say most: long ones and sharp ones. Edges that carry on from one another count as one line.
void Wire::thin() {
    constexpr double Most = 260;          // length by weight; a cube has 14
    constexpr size_t Many = 24000;
    double total = 0;
    for (const Side& s : edges_) total += double(s.length * s.weight);
    if (total <= Most && edges_.size() <= Many) return;
    const size_t n = edges_.size();
    std::vector<std::vector<int>> at(points_.size());
    for (size_t i = 0; i < n; i++) at[size_t(edges_[i].a)].push_back(int(i)), at[size_t(edges_[i].b)].push_back(int(i));
    std::vector<int> line(n, -1), order(n);
    for (size_t i = 0; i < n; i++) order[i] = int(i);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return edges_[size_t(a)].weight > edges_[size_t(b)].weight; });
    std::vector<float> score;
    for (int first : order) {
        if (line[size_t(first)] >= 0) continue;
        const int name = int(score.size());
        float length = edges_[size_t(first)].length, much = length * edges_[size_t(first)].weight;
        line[size_t(first)] = name;
        for (int way = 0; way < 2; way++) {
            int e = first, p = way ? edges_[size_t(e)].a : edges_[size_t(e)].b;
            for (;;) {
                const int o = edges_[size_t(e)].a == p ? edges_[size_t(e)].b : edges_[size_t(e)].a;
                const Dot a = points_[size_t(o)], b = points_[size_t(p)];
                int next = -1;
                float best = .8f;
                for (int f : at[size_t(p)]) {
                    const Side& s = edges_[size_t(f)];
                    if (line[size_t(f)] >= 0 || s.weight < .5f * edges_[size_t(e)].weight) continue;
                    const Dot c = points_[size_t(s.a == p ? s.b : s.a)];
                    const float same = ((b.x - a.x) * (c.x - b.x) + (b.y - a.y) * (c.y - b.y) + (b.z - a.z) * (c.z - b.z)) /
                                       std::max(1e-12f, edges_[size_t(e)].length * s.length);
                    if (same > best) best = same, next = f;
                }
                if (next < 0) break;
                const Side& s = edges_[size_t(next)];
                line[size_t(next)] = name;
                length += s.length; much += s.length * s.weight;
                p = s.a == p ? s.b : s.a;
                e = next;
            }
        }
        score.push_back(much / length * std::sqrt(length));
    }
    std::vector<int> rank(n);
    for (size_t i = 0; i < n; i++) rank[i] = int(i);
    std::sort(rank.begin(), rank.end(), [&](int a, int b) {
        const float x = score[size_t(line[size_t(a)])], y = score[size_t(line[size_t(b)])];
        return x != y ? x > y : line[size_t(a)] != line[size_t(b)] ? line[size_t(a)] < line[size_t(b)] : a < b;
    });
    std::vector<Side> kept;
    double sum = 0;
    for (int i : rank) {
        const Side& s = edges_[size_t(i)];
        if (kept.size() >= Many || (sum += double(s.length * s.weight)) > Most) break;
        kept.push_back(s);
    }
    edges_.swap(kept);
    // Points that nothing leads to any more only cost time.
    std::vector<int> to(points_.size(), -1);
    std::vector<Dot> left;
    for (Side& s : edges_) for (int* p : {&s.a, &s.b}) {
        if (to[size_t(*p)] < 0) to[size_t(*p)] = int(left.size()), left.push_back(points_[size_t(*p)]);
        *p = to[size_t(*p)];
    }
    points_.swap(left);
}

void Wire::like(const Wire& o) {
    pitch = o.pitch.load(); spin = o.spin.load(); tilt = o.tilt.load(); solid = o.solid.load();
    points_ = o.points_; edges_ = o.edges_; first_ = o.first_; near_ = o.near_;
    passes_ = o.passes_; hidden_ = o.hidden_;
    was_.clear(); steps_.clear();
    natural_ = o.natural_.load();
    fit_ = o.fit_;
    flat_ = o.flat_;
    start_ = -1;
    routed_ = begun_ = false;
    turn_ = carry_ = 0;
}

float Wire::hertz(float knob) const { return std::clamp(natural_ * std::exp2((knob - .5f) * 4), 8.f, 400.f); }

Dot Wire::show(Dot d, float ca, float sa, float ct, float st) const {
    const float a = d.x * ca + d.z * sa, b = d.z * ca - d.x * sa;
    if (flat_ && sa == 0 && st == 0 && ca > 0) return {d.x * Morph::Scale, d.y * Morph::Scale};
    const float k = 3.2f / (3.2f - d.y * st - b * ct) * fit_ * Morph::Scale;
    return {a * k, (d.y * ct - b * st) * k};
}

// Edges whose faces all look away are behind the model.
void Wire::look(float ca, float sa, float ct, float st) {
    const bool cull = solid;
    const Dot eye{-3.2f * ct * sa, 3.2f * st, 3.2f * ct * ca};
    auto away = [&](const Side& s, Dot n) {
        const Dot p = points_[size_t(s.a)];
        return (eye.x - p.x) * n.x + (eye.y - p.y) * n.y + (eye.z - p.z) * n.z < 0;
    };
    for (size_t i = 0; i < edges_.size(); i++) {
        const Side& s = edges_[i];
        hidden_[i] = cull && s.faces == 2 && away(s, s.n[0]) && away(s, s.n[1]);
    }
}

// A way along every edge in sight, ending where it began. Where all edges at a point are done it goes
// back over some to the nearest one that isn't, and only leaves the lines if none lead there.
void Wire::route() {
    const size_t n = points_.size();
    steps_.clear();
    std::fill(passes_.begin(), passes_.end(), 0);
    std::vector<int> left(n, 0), island(n, -1), todo;
    int start = -1;
    auto other = [&](int e, int p) { const Side& s = edges_[size_t(e)]; return s.a == p ? s.b : s.a; };
    auto around = [&](int p) { return std::pair(near_.data() + first_[size_t(p)], near_.data() + first_[size_t(p) + 1]); };
    for (size_t i = 0; i < edges_.size(); i++) if (!hidden_[i]) for (int p : {edges_[i].a, edges_[i].b}) left[size_t(p)]++;
    for (size_t p = 0; p < n; p++) if (left[p]) {
        if (start < 0) start = int(p);
        if (island[p] >= 0) continue;
        const int name = int(todo.size());
        int count = 0;
        std::vector<int> stack{int(p)};
        island[p] = name;
        while (!stack.empty()) {
            const int q = stack.back();
            stack.pop_back();
            for (auto [e, end] = around(q); e != end; e++) {
                if (hidden_[size_t(*e)]) continue;
                count++;
                const int r = other(*e, q);
                if (island[size_t(r)] < 0) island[size_t(r)] = name, stack.push_back(r);
            }
        }
        todo.push_back(count / 2);
    }
    if (start < 0) { start_ = -1; return; }
    if (start_ >= 0 && left[size_t(start_)]) start = start_;  // as before, for a steadier sound
    start_ = start;

    // The shortest way over edges to a point that will do, in reverse.
    std::vector<float> far(n, std::numeric_limits<float>::max());
    std::vector<int> by(n, -1), touched, way;
    auto find = [&](int from, float most, auto&& good) {
        std::priority_queue<std::pair<float, int>, std::vector<std::pair<float, int>>, std::greater<>> q;
        q.push({0.f, from});
        far[size_t(from)] = 0;
        touched.assign(1, from);
        int found = -1;
        while (!q.empty() && found < 0) {
            auto [d, p] = q.top();
            q.pop();
            if (d > far[size_t(p)]) continue;
            if (d > most) break;
            if (good(p)) { found = p; break; }
            for (auto [e, end] = around(p); e != end; e++) {
                if (hidden_[size_t(*e)]) continue;
                const int r = other(*e, p);
                const float to = d + edges_[size_t(*e)].length;
                if (to < far[size_t(r)]) far[size_t(r)] = to, by[size_t(r)] = *e, touched.push_back(r), q.push({to, r});
            }
        }
        way.clear();
        for (int p = found; p >= 0 && p != from; p = other(way.back(), p)) way.push_back(by[size_t(p)]);
        for (int p : touched) far[size_t(p)] = std::numeric_limits<float>::max(), by[size_t(p)] = -1;
        return found >= 0;
    };
    auto retrace = [&](int& at) {
        for (size_t i = way.size(); i-- > 0;) at = other(way[i], at), passes_[size_t(way[i])]++, steps_.push_back({at, way[i]});
    };

    int at = start, came = -1;
    size_t open = 0;
    for (int c : todo) open += size_t(c);
    while (open) {
        if (left[size_t(at)]) {           // straight on, if possible
            int best = -1;
            float most = -2;
            const Dot p = points_[size_t(at)];
            for (auto [e, end] = around(at); e != end; e++) {
                if (hidden_[size_t(*e)] || passes_[size_t(*e)]) continue;
                const int r = other(*e, at);
                float same = 0;
                if (came >= 0) {
                    const Dot o = points_[size_t(came)], q = points_[size_t(r)];
                    const float l = between(o, p) * between(p, q);
                    same = l > 0 ? ((p.x - o.x) * (q.x - p.x) + (p.y - o.y) * (q.y - p.y) + (p.z - o.z) * (q.z - p.z)) / l : 0;
                }
                if (same > most) most = same, best = *e;
            }
            const int r = other(best, at);
            passes_[size_t(best)]++;
            left[size_t(at)]--; left[size_t(r)]--;
            todo[size_t(island[size_t(at)])]--;
            open--;
            steps_.push_back({r, best});
            came = at; at = r;
            continue;
        }
        came = -1;
        if (todo[size_t(island[size_t(at)])] && find(at, 4, [&](int p) { return left[size_t(p)] > 0; })) { retrace(at); continue; }
        float least = std::numeric_limits<float>::max();
        int to = at;
        for (size_t p = 0; p < n; p++) if (left[p])
            if (const float d = between(points_[p], points_[size_t(at)]); d < least) least = d, to = int(p);
        steps_.push_back({to, -1});
        at = to;
    }
    if (at != start) {
        if (island[size_t(at)] == island[size_t(start)] && find(at, 4, [&](int p) { return p == start; })) retrace(at);
        else steps_.push_back({start, -1});
    }
}

void Wire::loop(double rate, std::vector<Frame>& out, double hz) {
    const double want = rate / (hz > 0 ? hz : double(hertz())) + carry_;
    const size_t n = size_t(want);
    carry_ = want - double(n);
    if (edges_.empty()) { out.insert(out.end(), n, Frame{0, 0, -1}); return; }
    const float ct = std::cos(tilt), st = std::sin(tilt);
    const double each = double(spin) / rate;  // turns per sample
    auto place = [&](int p, double after) {
        const double a = (turn_ + after * each) * 6.283185307179586;
        return show(points_[size_t(p)], float(std::cos(a)), float(std::sin(a)), ct, st);
    };
    const double a = turn_ * 6.283185307179586;
    const float ca = float(std::cos(a)), sa = float(std::sin(a));
    look(ca, sa, ct, st);
    if (!routed_ || hidden_ != was_) route(), was_ = hidden_, routed_ = true;
    if (steps_.empty()) { out.insert(out.end(), n, Frame{0, 0, -1}); return; }

    // Every edge gets time for its length as seen now, shared by all walks along it.
    std::vector<Dot> seen(points_.size());
    for (size_t i = 0; i < seen.size(); i++) seen[i] = show(points_[i], ca, sa, ct, st);
    std::vector<double> time;
    time.reserve(steps_.size() + 1);
    double lines = 0;
    size_t hops = 0;
    const Dot home = seen[size_t(start_)];
    const bool lead = begun_ && std::hypot(home.x - last_.l, home.y - last_.r) > .003f;  // it starts somewhere else now
    if (lead) hops++, time.push_back(-1);
    int from = start_;
    for (const Step& s : steps_) {
        if (s.edge < 0) time.push_back(-1), hops++;
        else {
            const Dot p = seen[size_t(from)], q = seen[size_t(s.to)];
            time.push_back(double(std::max(.002f, std::hypot(q.x - p.x, q.y - p.y)) * edges_[size_t(s.edge)].weight) / passes_[size_t(s.edge)]);
            lines += time.back();
        }
        from = s.to;
    }
    // Jumps are quick, so they hardly show, but no quicker than ordinary audio can follow.
    const double hop = hops ? std::min(rate / 12000, .4 * double(n) / double(hops)) : 0;
    const double unit = (double(n) - hop * double(hops)) / std::max(1e-9, lines);

    double end = 0;
    size_t i = 0;
    Dot p = begun_ ? Dot{last_.l, last_.r} : home;
    for (size_t k = 0; k < time.size(); k++) {
        const bool jump = time[k] < 0;
        const double began = end;
        end += jump ? hop : time[k] * unit;
        const int to = lead ? k ? steps_[k - 1].to : start_ : steps_[k].to;
        const Dot q = place(to, end);
        for (; i < n && double(i) < end; i++) {
            const double u = std::clamp((double(i) - began) / std::max(1e-9, end - began), 0., 1.);
            const float e = float(jump ? u - std::sin(6.283185307179586 * u) / 6.283185307179586 : u);
            out.push_back({p.x + (q.x - p.x) * e, p.y + (q.y - p.y) * e});
        }
        p = q;
    }
    for (; i < n; i++) out.push_back({p.x, p.y});
    last_ = {p.x, p.y};
    begun_ = true;
    turn_ = std::fmod(turn_ + double(n) * each, 1.);
}
