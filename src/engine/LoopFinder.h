// Finding sustain loops in a sample: pairs of loop start and end where the sound going into the
// end matches the sound going into the start, so that jumping from one to the other (with a
// crossfade, which blends exactly those two stretches) is heard as little as possible.
#pragma once

#include <vector>

namespace twill {

struct SampleData;

struct LoopCandidate {
  int start = 0, end = 0;  // frames; the loop plays start..end-1, then start again
  float error = 0;         // 0: the two stretches are the same; 1: no likeness at all (level included)
};

// Loops between frames `from` and `to`, best first, at most `most` of them, none much alike. Empty
// when nothing is good enough (noise, or a sound that changes all the way through): better no
// loop than a bad one.
std::vector<LoopCandidate> find_loops(const SampleData& s, int from, int to, int most = 8);

// The pitch period at frames around `at`, in frames (fractional), or 0 when there's no clear one.
double period_at(const SampleData& s, int at, int window);

}  // namespace twill
