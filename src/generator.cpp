#include "generator.h"
#include <algorithm>
#include <cmath>

static constexpr double Pi = M_PI, Tau = 2 * M_PI;

const char* const Generator::Names[] = {"LISSAJOUS 3:2", "ROSE", "CUBE", "OSCI", "SPOT GRID", "DRAW", "PONG", "3D MODEL"};
const int Generator::Count = 8;

namespace {
struct P { double x, y; };

P polyline(const P* p, int n, double u) {  // constant-speed walk along a polyline
    double total = 0;
    for (int i = 1; i < n; i++) total += std::hypot(p[i].x - p[i - 1].x, p[i].y - p[i - 1].y);
    double d = u * total;
    for (int i = 1; i < n; i++) {
        double s = std::hypot(p[i].x - p[i - 1].x, p[i].y - p[i - 1].y);
        if (d <= s || i == n - 1) {
            double k = s > 0 ? std::min(d / s, 1.0) : 0;
            return {p[i - 1].x + (p[i].x - p[i - 1].x) * k, p[i - 1].y + (p[i].y - p[i - 1].y) * k};
        }
        d -= s;
    }
    return p[n - 1];
}

P cube(double t) {
    // An edge walk that visits all 12 edges (some twice), so nothing needs blanking.
    static const int walk[] = {0, 1, 3, 2, 0, 4, 5, 1, 5, 7, 3, 7, 6, 2, 6, 4, 0};
    constexpr int N = sizeof walk / sizeof *walk;
    double a = t * 0.7, b = t * 0.43;
    P p[N];
    for (int i = 0; i < N; i++) {
        double x = walk[i] & 1 ? 1 : -1, y = walk[i] & 2 ? 1 : -1, z = walk[i] & 4 ? 1 : -1;
        double x1 = x * cos(a) + z * sin(a), z1 = z * cos(a) - x * sin(a);
        double y1 = y * cos(b) - z1 * sin(b), z2 = z1 * cos(b) + y * sin(b);
        double s = 1.75 / (z2 + 4.2);
        p[i] = {x1 * s, y1 * s};
    }
    return polyline(p, N, std::fmod(t * 60, 1.0));
}

P word(double t) {
    // "osci" as one continuous stroke set; the beam really does fly between letters.
    double u = std::fmod(t * 60, 1.0) * 4;
    int letter = int(u);
    double k = u - letter;
    const double r = 0.21;
    switch (letter) {
    case 0: return {-0.70 + r * cos(Tau * k), r * sin(Tau * k)};
    case 1: {  // two opposing arcs
        double h = r / 2;
        k = k < .5 ? 2 * k : 2 - 2 * k;  // there and back
        if (k < .5) { double a = Pi * .25 + Pi * 1.25 * (k * 2); return {-0.21 + 1.3 * h * cos(a), h + h * sin(a)}; }
        double a = Pi * .5 - Pi * 1.25 * (k * 2 - 1);
        return {-0.21 + 1.3 * h * cos(a), -h + h * sin(a)};
    }
    case 2: {
        k = k < .5 ? 2 * k : 2 - 2 * k;
        double a = Pi * .28 + Pi * 1.44 * k;
        return {0.28 + r * cos(a), r * sin(a)};
    }
    default:
        if (k < .7) { k = k < .35 ? k / .35 : (.7 - k) / .35; return {0.66, r - 2 * r * k}; }
        return {0.66 + .016 * cos(Tau * k * 10), 0.36 + .016 * sin(Tau * k * 10)};
    }
}
}  // namespace

static std::vector<Frame> trace(const std::vector<std::vector<Frame>>& strokes, double length, bool pure);

void Generator::render(int which, double dt, std::vector<Frame>& out) {
    double want = dt * rate(which) + carry_;
    size_t n = size_t(want);
    carry_ = want - double(n);
    out.resize(n);
    if (which == Draw) {
        std::lock_guard g(lock_);
        for (Frame& f : out) {
            if (++at_ >= loop_.size()) at_ = 0;
            f = loop_.empty() ? Frame{0, 0, -1} : loop_[at_];
        }
        return;
    }
    if (which == Game) {
        std::lock_guard g(lock_);
        for (Frame& f : out) {
            if (gameAt_ >= game_.size()) {
                gameAt_ = 0;
                if (--passes_ <= 0) {
                    pong_.step(1 / 60.f, paddle);
                    pong_.strokes(lines_);
                    passes_ = pong_.pitch();
                    game_ = trace(lines_, Rate / 60. / passes_, true);
                }
            }
            f = game_[gameAt_++];
        }
        return;
    }
    if (which == Model) {
        std::lock_guard g(lock_);
        for (Frame& f : out) {
            if (aroundAt_ >= around_.size()) {
                around_.clear();
                aroundAt_ = 0;
                wire.loop(rate(which), around_);
            }
            f = around_[aroundAt_++];
        }
        return;
    }
    for (size_t i = 0; i < n; i++) {
        t_ += 1.0 / Rate;
        double t = t_;
        P p{};
        switch (which) {
        case 0: p = {.8 * sin(Tau * 180 * t + t * 0.35), .8 * sin(Tau * 120 * t)}; break;
        case 1: {
            double a = Tau * 60 * t, r = .8 * cos(a * 2.5) * (0.85 + 0.15 * sin(t * .9));
            p = {r * cos(a * .5 + t * .1), r * sin(a * .5 + t * .1)};
            break;
        }
        case 2: p = cube(t); break;
        case 3: p = word(t); break;
        default: {  // 9x7 dots: compare the deflection systems with this one
            int k = int(t * 60 * 63) % 63;
            p = {(k % 9 - 4) * 0.28, (k / 9 - 3) * 0.3};
        }
        }
        out[i] = {float(p.x), float(p.y)};
    }
}

void Generator::setDrawing(const std::vector<std::vector<Frame>>& strokes) {
    std::vector<Frame> loop = trace(strokes, Rate / 60., false);
    std::lock_guard g(lock_);
    loop_.swap(loop);
}

// One pass over the strokes, about this many samples long. pure: nothing but the two audio
// channels, so the beam stays on while it hurries from stroke to stroke, and each stroke is
// walked once, to end near the next.
static std::vector<Frame> trace(const std::vector<std::vector<Frame>>& strokes, double length, bool pure) {
    const int Glide = pure ? 8 : 12;  // samples
    constexpr double MinLen = .03;  // so a single dot still gets some beam time
    std::vector<double> len;
    double total = 0;
    for (auto& s : strokes) {
        double l = 0;
        for (size_t i = 1; i < s.size(); i++) l += std::hypot(s[i].l - s[i - 1].l, s[i].r - s[i - 1].r);
        len.push_back(l);
        total += std::max(l, MinLen);
    }
    // Each stroke is walked there and back at one speed for the whole drawing, so the
    // only stray light is the jump from stroke to stroke.
    std::vector<Frame> loop;
    std::vector<size_t> starts;
    const double budget = std::max(length / 2, length - double(Glide * strokes.size()));
    double end = 0;
    for (size_t k = 0; k < strokes.size(); k++) {
        auto& s = strokes[k];
        if (s.empty()) continue;
        end += std::max(len[k], MinLen) / total * budget;
        size_t n = std::max<size_t>(2, size_t(std::max(0., end - double(loop.size()))));
        starts.push_back(loop.size());
        std::vector<double> d{0};
        for (size_t i = 1; i < s.size(); i++) d.push_back(d.back() + std::hypot(s[i].l - s[i - 1].l, s[i].r - s[i - 1].r));
        for (size_t i = 0; i < n; i++) {
            double u = (pure ? double(i) / double(n - 1) : 1 - std::abs(2. * double(i) / double(n) - 1)) * len[k];
            size_t j = size_t(std::upper_bound(d.begin(), d.end(), u) - d.begin());
            if (j >= s.size()) { loop.push_back(s.back()); continue; }
            float f = float((u - d[j - 1]) / (d[j] - d[j - 1]));
            loop.push_back({s[j - 1].l + (s[j].l - s[j - 1].l) * f, s[j - 1].r + (s[j].r - s[j - 1].r) * f});
        }
    }
    // Glide from stroke to stroke: an instant jump makes the band-limited signal ring,
    // which shows as zigzags on the ends of the lines it joins.
    std::vector<Frame> smooth;
    smooth.reserve(loop.size() + starts.size() * Glide);
    for (size_t k = 0; k < starts.size(); k++) {
        size_t end = k + 1 < starts.size() ? starts[k + 1] : loop.size();
        smooth.insert(smooth.end(), loop.begin() + long(starts[k]), loop.begin() + long(end));
        if (starts.size() < 2) break;
        Frame p = loop[end - 1], q = loop[end % loop.size()];
        for (int i = 1; i <= Glide; i++) {
            double u = double(i) / (Glide + 1);
            float e = float(u - sin(Tau * u) / Tau);
            smooth.push_back({p.l + (q.l - p.l) * e, p.r + (q.r - p.r) * e, pure ? 1.f : 0.f});  // beam off
        }
    }
    return smooth;
}

Frame inputFor(float x, float y, const AmpSettings& s) {
    x = (x - s.posX) / s.divPerUnit * (s.invX ? -1.f : 1.f);
    y = (y - s.posY) / s.divPerUnit * (s.invY ? -1.f : 1.f);
    if (s.midSide) { float l = (y + x) * float(M_SQRT1_2), r = (y - x) * float(M_SQRT1_2); x = l; y = r; }
    return s.swap ? Frame{y, x} : Frame{x, y};
}

Amplifier::Amplifier() { design(4); }

static double bessel0(double x) {
    double s = 1, t = 1;
    for (int k = 1; k < 32; k++) { t *= (x / 2 / k) * (x / 2 / k); s += t; }
    return s;
}

void Amplifier::design(int factor) {  // Kaiser-windowed sinc, polyphase
    if (factor == factor_) return;
    factor_ = factor;
    kernel_.assign(size_t(factor * Taps), 0.f);
    for (int p = 0; p < factor; p++) {
        double frac = double(p + 1) / factor, sum = 0;
        for (int k = 0; k < Taps; k++) {
            double x = k - (Taps / 2 - 1) - frac;
            double w = x / (Taps / 2);
            double v = std::abs(x) < 1e-9 ? 1 : sin(Pi * x) / (Pi * x);
            v *= std::abs(w) < 1 ? bessel0(7 * sqrt(1 - w * w)) / bessel0(7) : 0;
            kernel_[size_t(p * Taps + k)] = float(v);
            sum += v;
        }
        for (int k = 0; k < Taps; k++) kernel_[size_t(p * Taps + k)] /= float(sum);
    }
}

void Amplifier::run(const std::vector<Frame>& in, int rate, double T, const AmpSettings& s, std::vector<Beam>& out) {
    if (in.empty()) return;
    // At rates far beyond hearing samples are joined by straight lines, as converters with a slow
    // filter do: a sharp one would overshoot at every jump.
    const bool straight = rate > 300000;
    design(straight ? 1 : std::clamp(int(std::ceil(768000.0 / rate)), 2, 16));
    const double hp = 1 - exp(-Tau * 2.0 / rate);  // AC coupling corner, 2 Hz
    const float lp = float(1 - exp(-Tau * s.bandwidth / (double(rate) * factor_)));
    const double total = double(in.size()) * factor_;
    size_t idx = 0;
    out.reserve(out.size() + size_t(total));
    for (const Frame& f : in) {
        double x = s.swap ? f.r : f.l, y = s.swap ? f.l : f.r;
        if (s.midSide) { double m = (x + y) * M_SQRT1_2, d = (x - y) * M_SQRT1_2; x = d; y = m; }
        dcX_ += (x - dcX_) * hp;
        dcY_ += (y - dcY_) * hp;
        if (s.ac) { x -= dcX_; y -= dcY_; }
        hx_[pos_] = hx_[pos_ + Hist] = float(x);
        hy_[pos_] = hy_[pos_ + Hist] = float(y);
        hz_[pos_] = hz_[pos_ + Hist] = f.z;
        pos_ = (pos_ + 1) % Hist;
        const float* hx = hx_ + pos_ + Hist - Taps;
        const float* hy = hy_ + pos_ + Hist - Taps;
        const float* hz = hz_ + pos_ + Hist - Taps + Taps / 2 - 1;  // the two samples being interpolated
        const float zmin = std::min(hz[0], hz[1]), z = zmin < 0 ? 0.f : s.joins ? 1.f : zmin;
        for (int p = 0; p < factor_; p++) {
            const float* k = &kernel_[size_t(p * Taps)];
            float ax = 0, ay = 0;
            if (straight) ax = hx[Taps / 2], ay = hy[Taps / 2];
            else for (int i = 0; i < Taps; i++) { ax += hx[i] * k[i]; ay += hy[i] * k[i]; }
            lx_ += (ax - lx_) * lp;
            ly_ += (ay - ly_) * lp;
            idx++;
            // the output stage saturates well off-screen, like a real deflection amplifier
            float dx = std::clamp((s.invX ? -lx_ : lx_) * s.divPerUnit + s.posX, -30.f, 30.f);
            float dy = std::clamp((s.invY ? -ly_ : ly_) * s.divPerUnit + s.posY, -30.f, 30.f);
            out.push_back({dx, dy, float(T * (1 - double(idx) / total)), z});
        }
    }
}
