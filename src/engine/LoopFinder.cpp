#include "engine/LoopFinder.h"

#include <algorithm>
#include <cmath>

#include "engine/Sample.h"

namespace twill {

namespace {

constexpr int kRate = 48000;
// A loop is kept when the waveform at its two ends has the same shape (1 - correlation, at most
// this) and much the same level (the whole difference, at most kLevelEnough). A sound that fades
// differs a little in level between the ends of a long loop, which a crossfade smooths.
constexpr double kShapeEnough = 0.06, kLevelEnough = 0.25;

float mono(const SampleData& s, int f) {
  f = std::max(0, std::min(s.frames - 1, f));
  return s.channels > 1 ? 0.5f * (s.at(f, 0) + s.at(f, 1)) : s.at(f, 0);
}

}  // namespace

double period_at(const SampleData& s, int at, int window) {
  const int lo = 24, hi = std::min(1600, window / 2);  // 2 kHz down to 30 Hz
  if (hi <= lo) return 0;
  const int a = std::max(0, std::min(s.frames - window, at - window / 2));
  if (a < 0) return 0;
  std::vector<float> x(static_cast<size_t>(window));
  for (int i = 0; i < window; ++i) x[size_t(i)] = mono(s, a + i);
  // Normalized autocorrelation at each lag.
  std::vector<double> r(size_t(hi + 2), 0.0);
  for (int lag = lo - 1; lag <= hi + 1; ++lag) {
    double xy = 0, xx = 0, yy = 0;
    for (int i = 0; i + lag < window; ++i) {
      const double p = x[size_t(i)], q = x[size_t(i + lag)];
      xy += p * q, xx += p * p, yy += q * q;
    }
    r[size_t(lag)] = xx > 1e-9 && yy > 1e-9 ? xy / std::sqrt(xx * yy) : 0;
  }
  double best = 0;
  for (int lag = lo; lag <= hi; ++lag) best = std::max(best, r[size_t(lag)]);
  if (best < 0.6) return 0;  // no clear pitch
  // The shortest lag nearly as good as the best: the period, not a multiple of it.
  for (int lag = lo; lag <= hi; ++lag) {
    const double v = r[size_t(lag)];
    if (v >= 0.92 * best && v >= r[size_t(lag - 1)] && v >= r[size_t(lag + 1)]) {
      // Between frames: the top of a parabola through the peak and its neighbours.
      const double y0 = r[size_t(lag - 1)], y1 = v, y2 = r[size_t(lag + 1)];
      const double d = y0 - 2 * y1 + y2;
      return lag + (std::fabs(d) > 1e-12 ? 0.5 * (y0 - y2) / d : 0);
    }
  }
  return 0;
}

std::vector<LoopCandidate> find_loops(const SampleData& s, int from, int to, int most) {
  from = std::max(0, from), to = std::min(s.frames, to);
  const int len = to - from;
  if (len < kRate / 5 || most < 1) return {};
  const double period = period_at(s, from + len / 2, std::min(4096, len / 4));
  const int w = period > 0 ? std::max(240, std::min(2400, int(2 * period + 0.5))) : 480;  // the compared stretch

  // How unlike the stretches going into `la` and into `lb` are: `whole` 0 the same, about 1
  // unrelated; `shape` the same ignoring level (1 - their correlation). Near silence: no match.
  struct Unlike {
    double whole = 1e9, shape = 1e9;
  };
  auto unlike = [&](int la, int lb, int stride) {
    double pp = 0, qq = 0, pq = 0;
    int count = 0;
    for (int k = 1; k <= w; k += stride, ++count) {
      const double p = mono(s, lb - k), q = mono(s, la - k);
      pp += p * p, qq += q * q, pq += p * q;
    }
    Unlike u;
    if ((pp + qq) / std::max(1, count) < 1e-6) return u;  // below -60 dB
    u.whole = (pp + qq - 2 * pq) / (pp + qq);
    u.shape = pp > 0 && qq > 0 ? 1 - pq / std::sqrt(pp * qq) : 1;
    return u;
  };
  // Shape counts most, level some, and a longer loop is better: it sounds less like a buzz.
  auto score = [&](const Unlike& u, int la, int lb) { return u.shape + 0.3 * u.whole + 0.08 * (1.0 - double(lb - la) / len); };

  // Loops start after the attack (a tenth of the way in, and a stretch to compare), end before the
  // last bit, and last a quarter of a second at least (a twentieth in a short sample; four periods
  // at least, if there's a pitch).
  const int la_min = from + std::max(w, len / 10);
  const int lb_min = from + len * 2 / 5, lb_max = to - std::max(1, len / 50);
  const int min_len = std::max({len >= kRate ? kRate / 4 : kRate / 20, w, period > 0 ? int(4 * period) : 0});
  if (lb_max <= lb_min || lb_max - la_min < min_len) return {};

  struct Try {
    double score;
    int la, lb;
    double whole;
  };
  std::vector<Try> coarse;
  const int ends = 60, lengths = 40;
  for (int e = 0; e < ends; ++e) {
    const int lb = lb_min + int(int64_t(lb_max - lb_min) * e / (ends - 1));
    const int max_len = lb - la_min;
    if (max_len < min_len) continue;
    for (int k = 0; k < lengths; ++k) {
      int L;
      if (period > 0) {
        // Whole periods only: the waveform's phase is the same at both ends.
        const int p_lo = int(std::ceil(min_len / period)), p_hi = int(std::floor(max_len / period));
        if (p_hi < p_lo) break;
        const int periods = p_lo + int(int64_t(p_hi - p_lo) * k / std::max(1, lengths - 1));
        if (k > 0 && p_hi - p_lo < lengths && periods == p_lo + int(int64_t(p_hi - p_lo) * (k - 1) / std::max(1, lengths - 1)))
          continue;  // fewer lengths than tries: each once
        L = int(std::lround(periods * period));
      } else {
        L = int(min_len * std::pow(double(max_len) / min_len, double(k) / (lengths - 1)));
      }
      const int la = lb - L;
      if (la < la_min) continue;
      coarse.push_back({score(unlike(la, lb, 4), la, lb), la, lb, 0});
    }
  }
  if (coarse.empty()) return {};
  std::sort(coarse.begin(), coarse.end(), [](const Try& a, const Try& b) { return a.score < b.score; });
  coarse.resize(std::min<size_t>(coarse.size(), 40));

  // The best few, each nudged to its best start nearby.
  const int reach = period > 0 ? std::max(2, int(period / 8)) : 24;
  std::vector<Try> fine;
  for (const Try& t : coarse) {
    Unlike bu = unlike(t.la, t.lb, 1);
    Try best{score(bu, t.la, t.lb), t.la, t.lb, bu.whole};
    for (int d = -reach; d <= reach; ++d) {
      const int la = t.la + d;
      if (d == 0 || la < la_min || t.lb - la < min_len) continue;
      const Unlike u = unlike(la, t.lb, 1);
      const double sc = score(u, la, t.lb);
      if (sc < best.score) best = {sc, la, t.lb, u.whole}, bu = u;
    }
    if (bu.shape <= kShapeEnough && bu.whole <= kLevelEnough) fine.push_back(best);
  }
  std::sort(fine.begin(), fine.end(), [](const Try& a, const Try& b) { return a.score < b.score; });
  std::vector<LoopCandidate> out;
  const int apart = std::max(w, period > 0 ? int(4 * period) : 0);
  for (const Try& t : fine) {
    bool near = false;
    for (const LoopCandidate& c : out) near = near || (std::abs(c.start - t.la) <= apart && std::abs(c.end - t.lb) <= apart);
    if (near) continue;
    out.push_back({t.la, t.lb, float(t.whole)});
    if (int(out.size()) >= most) break;
  }
  return out;
}

}  // namespace twill
