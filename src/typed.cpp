#include "typed.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

static constexpr double None = 1e300;

static std::string plain(const std::string& s) {
    std::string o;
    for (char c : s) if (c != ' ') o += c >= 'A' && c <= 'Z' ? char(c + 32) : c;
    return o;
}

struct Number { double n = None, unit = 1; bool exact = false; };  // exact: says in what

// "+0.25 ms/div", "x1.5", "1/4", "3 x 2" and the like.
static Number read(const std::string& text) {
    std::string s = plain(text);
    Number v;
    if (s == "one") { v.n = 1; return v; }
    auto digit = [&](size_t i) { return i < s.size() && s[i] >= '0' && s[i] <= '9'; };
    size_t i = 0;
    const auto number = [&](double& to) {
        const size_t from = i;
        double whole = 0, part = 1;
        bool point = false;
        for (; digit(i) || (!point && i < s.size() && (s[i] == '.' || s[i] == ',') && (digit(i + 1) || i > from)); i++) {
            if (!digit(i)) point = true;
            else if (point) whole += (s[i] - '0') * (part /= 10);
            else whole = whole * 10 + (s[i] - '0');
        }
        if (i > from && i + 2 < s.size() && s[i] == 'e' && (s[i + 1] == '-' || s[i + 1] == '+') && digit(i + 2)) {  // 2.1e-07
            const bool down = s[i + 1] == '-';
            int e = 0;
            for (i += 2; digit(i); i++) e = std::min(99, e * 10 + (s[i] - '0'));
            whole *= std::pow(10., down ? -e : e);
        }
        to = whole;
        return i > from;
    };
    while (i < s.size() && !digit(i) && !((s[i] == '.' || s[i] == ',') && digit(i + 1))) i++;
    const bool minus = i > 0 && s[i - 1] == '-';
    double a = 0, b = 0;
    if (!number(a)) return v;
    if (i + 1 < s.size() && (s[i] == '/' || s[i] == 'x') && digit(i + 1)) {
        const bool over = s[i++] == '/';
        number(b);
        if (over && b == 0) return v;
        a = over ? a / b : a * b;
    }
    v.n = minus ? -a : a;
    const std::string u = s.substr(i);
    if (u.rfind("ms", 0) == 0) v.unit = 1e-3;
    else if (u.rfind("us", 0) == 0 || u.rfind("\xC2\xB5s", 0) == 0 || u.rfind("\xCE\xBCs", 0) == 0) v.unit = 1e-6;  // both signs for micro
    else if (u == "k" || u.rfind("khz", 0) == 0) v.unit = 1e3;
    v.exact = v.unit != 1 || u.rfind("hz", 0) == 0 || u == "s" || u.rfind("s/", 0) == 0;
    return v;
}

bool findTyped(const std::function<std::string(float)>& shows, std::string typed, float now, float usual, float& at) {
    typed = plain(typed);
    if (typed.empty()) return false;
    constexpr int N = 400;
    std::vector<double> value(N + 1);
    std::vector<double> units;
    std::vector<int> same;  // where the knob says just that
    if (const Number k = read(shows(now)); k.n != None) units.push_back(k.unit);
    for (int i = 0; i <= N; i++) {
        const std::string s = shows(float(i) / N);
        const Number k = read(s);
        value[size_t(i)] = k.n == None ? None : k.n * k.unit;
        if (k.n != None && std::find(units.begin(), units.end(), k.unit) == units.end()) units.push_back(k.unit);
        if (plain(s) == typed) same.push_back(i);
    }
    const Number want = read(typed);
    if (want.n == None) {  // a word
        if (plain(shows(usual)) == typed) return at = usual, true;
        if (same.empty()) return false;
        at = !same.front() ? 0 : same.back() == N ? 1 : float(same[same.size() / 2]) / N;
        return true;
    }
    // Words in place of a number stand for the one next to them, if that is 0 or the highest.
    const std::vector<double> given = value;
    for (int i = 0; i <= N; i++) {
        if (given[size_t(i)] != None) continue;
        for (int d = 1; d <= N; d++) {
            const double before = i - d >= 0 ? given[size_t(i - d)] : None, after = i + d <= N ? given[size_t(i + d)] : None;
            if (before == None && after == None) continue;
            if (before != None) value[size_t(i)] = before;
            else if (after == 0) value[size_t(i)] = 0;
            break;
        }
    }
    int first = 0, last = N;
    while (first <= N && value[size_t(first)] == None) first++;
    while (last > first && value[size_t(last)] == None) last--;
    if (first >= last) return false;
    const double up = value[size_t(last)] >= value[size_t(first)] ? 1 : -1;
    // The value anywhere, growing.
    const auto of = [&](double x) {
        const Number k = read(shows(float(x)));
        return up * (k.n != None ? k.n * k.unit : value[size_t(std::clamp(std::lround(x * N), long(first), long(last)))]);
    };
    // Where it gets to y, or past it.
    const auto reach = [&](double y, bool past) {
        double lo = double(first) / N, hi = double(last) / N;
        for (int i = first; i < last; i++) {
            if (value[size_t(i + 1)] == None) continue;
            const double v = up * value[size_t(i + 1)];
            if (past ? v > y : v >= y) { lo = double(i) / N, hi = double(i + 1) / N; break; }
            if (i + 1 == last) return hi;
        }
        if (const double v = of(lo); past ? v > y : v >= y) return lo;
        for (int i = 0; i < 24; i++) {
            const double m = (lo + hi) / 2, v = of(m);
            (past ? v > y : v >= y) ? hi = m : lo = m;
        }
        return hi;
    };
    // The knob shows rounded numbers: the middle of where it shows this one comes closest.
    const auto middle = [&](double y) {
        const double lo = reach(y, false), hi = reach(y, true);
        return lo <= double(first) / N ? lo : hi >= double(last) / N ? hi : (lo + hi) / 2;
    };
    std::vector<double> targets;
    if (!want.exact) for (double u : units) targets.push_back(want.n * u);  // what it shows now goes first
    targets.push_back(want.n * want.unit);
    for (double t : targets) {
        const double y = up * t, a = up * value[size_t(first)], b = up * value[size_t(last)], close = 1e-9 * (std::abs(a) + std::abs(b));
        if (y < a - close || y > b + close) continue;
        const double lo = reach(y - close, false), hi = reach(y + close, true);
        if (hi - lo > 1e-6) {
            if (usual >= lo && usual <= hi && std::abs(of(double(usual)) - y) <= close) at = usual;
            else if (lo <= double(first) / N) at = float(first) / N;
            else if (hi >= double(last) / N) at = float(last) / N;
            else at = float((lo + hi) / 2);
        } else {  // between two numbers it can show
            const double under = of(std::max(0., lo - 1e-6)), over = of(std::min(1., hi + 1e-6));
            const double p = middle(under), q = middle(over);
            at = float(over > under ? p + (q - p) * std::clamp((y - under) / (over - under), 0., 1.) : lo);
        }
        return true;
    }
    return false;
}
