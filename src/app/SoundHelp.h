#pragma once

#include <string>

#include "model/Project.h"

namespace twill {

// One or two sentences on what a Sound page row does, for the track as it is (a synth's Harmonics,
// Timbre and Morph mean something different on each engine). Empty if there's nothing to say.
// `label` is the row's label as shown; `param` the setting it changes, if it's one.
std::string sound_help(const Track& t, const std::string& label, ParamId param);

}  // namespace twill
