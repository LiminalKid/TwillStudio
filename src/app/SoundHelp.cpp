#include "app/SoundHelp.h"

namespace twill {

namespace {

// Each synth engine: what it is (the Engine row), then what Harmonics, Timbre and Morph do on it.
struct EngineHelp {
  const char* what;
  const char* harmonics;
  const char* timbre;
  const char* morph;
};

const EngineHelp kEngines[] = {
    {"An analog-style oscillator through a resonant filter.",
     "The filter's resonance and character.",
     "The filter's cutoff: higher is brighter.",
     "The waveform, from square to saw."},
    {"Phase distortion: a sine wave bent into brighter shapes, as on 80s Casio synths.",
     "The pitch of the distortion against the note, for different overtones.",
     "How much the wave is distorted: higher is brighter.",
     "The distortion's shape, from smooth to hollow."},
    {"A six-operator FM synth playing classic 80s patches (bank 1).",
     "Which patch of the bank plays.",
     "How hard the modulators drive: higher is brighter and harsher.",
     "Moves through the patch's envelopes: low and high hold parts of the sound still."},
    {"A six-operator FM synth playing classic 80s patches (bank 2).",
     "Which patch of the bank plays.",
     "How hard the modulators drive: higher is brighter and harsher.",
     "Moves through the patch's envelopes: low and high hold parts of the sound still."},
    {"A six-operator FM synth playing classic 80s patches (bank 3).",
     "Which patch of the bank plays.",
     "How hard the modulators drive: higher is brighter and harsher.",
     "Moves through the patch's envelopes: low and high hold parts of the sound still."},
    {"Wave terrain: the sound comes from tracing a path across a 3D surface.",
     "Which surface is traced.",
     "The size of the path: bigger is brighter.",
     "Moves the path across the surface."},
    {"A string machine: a chord of ensemble strings with chorus.",
     "Which chord plays.",
     "The chorus and filter: from dark and still to bright and swirling.",
     "The waveform, from organ-like to buzzy."},
    {"Chiptune: square-wave chords and arpeggios, like an old game console.",
     "Which chord plays.",
     "The arpeggio's direction (up, down, up-down or random) and its range in octaves.",
     "The square waves' pulse width, from full to thin and nasal."},
    {"Virtual analog: two classic oscillators, a variable square and a variable saw.",
     "How far apart the two oscillators are tuned.",
     "The square: from a narrow pulse to a full square, then to sync sweeps.",
     "The saw: from triangle to saw, then with a growing notch."},
    {"A waveshaper and wavefolder, for rich, buzzy, metallic tones.",
     "The waveshaper's curve.",
     "How much the wave is folded: higher is brighter and rougher.",
     "The wave's asymmetry."},
    {"Two-operator FM: one sine wave modulating another.",
     "The ratio between the two: whole ratios are musical, others clangorous.",
     "How much modulation: higher is brighter.",
     "Feedback: upward roughens the tone toward noise; downward chops it."},
    {"Formants: vowel-like, vocal and nasal tones.",
     "The spacing between the two formants.",
     "The formants' pitch: the vowel.",
     "The formants' width and shape."},
    {"Additive: tones built from many sine-wave harmonics, like an organ.",
     "How many groups of harmonics there are.",
     "Which harmonic is loudest: higher is brighter.",
     "The groups' shape, from wide and smooth to narrow and pure."},
    {"Wavetable: sweeps through sets of single-cycle waves.",
     "Which bank of waves.",
     "Moves through the bank one way.",
     "Moves through the bank the other way."},
    {"Chords: a whole chord from one note, organ or string-like.",
     "Which chord plays.",
     "The chord's inversion and spread.",
     "The waveform, from organ drawbars to wavetables."},
    {"Speech: synthetic voices, vowels and words.",
     "The kind of voice: vowels, then robotic speech, then word banks.",
     "The size of the speaker, from small to large.",
     "Which vowel or word."},
    {"Swarm: a cloud of detuned saw waves.",
     "How far apart the voices are tuned.",
     "How dense the cloud is.",
     "How long each grain lasts and how much they overlap."},
    {"Filtered noise: noise through a resonant filter.",
     "The filter's type, from low-pass through band-pass to high-pass.",
     "The filter's frequency: higher is brighter.",
     "The filter's resonance: higher sounds more pitched."},
    {"Particles: dust and crackle through resonant filters.",
     "How random the particles' pitches are.",
     "How dense the particles are.",
     "From reverberant blurs to ringing, pitched pings."},
    {"A plucked or struck string.",
     "The string's material: from pure to metallic and inharmonic.",
     "How bright the pluck is.",
     "How long the string rings."},
    {"A modal resonator: struck bells, bars, plates and tubes.",
     "The material: from pure to metallic and inharmonic.",
     "How bright the strike is.",
     "How long it rings."},
    {"An analog-style bass drum.",
     "The attack's punch and overdrive.",
     "How bright the drum is.",
     "How long it rings."},
    {"An analog-style snare drum.",
     "The balance between the drum's body and its noisy snares.",
     "The balance between the drum's tones.",
     "How long it rings."},
    {"An analog-style hi-hat.",
     "The balance between metallic tones and filtered noise.",
     "How high the sound is filtered: higher is thinner.",
     "How long it rings: closed to open."},
};
constexpr int kNumEngineHelp = int(sizeof kEngines / sizeof kEngines[0]);

std::string engine_text(const Track& t) {
  switch (t.instrument) {
    case InstrumentType::Macro:
      if (t.macro.engine >= 0 && t.macro.engine < kNumEngineHelp) return kEngines[t.macro.engine].what;
      return "";
    case InstrumentType::Sampler:
      switch (t.sampler.mode) {
        case SamplerMode::Single: return "Sampler: plays one sample, pitched by the note.";
        case SamplerMode::Slice: return "Slicer: cuts a sample into slices, one per note, for beats and chops.";
        case SamplerMode::Kit: return "Drum kit: a sample on each of 16 notes, each with its own settings.";
        case SamplerMode::Multi: return "Multisampler: plays a sample library preset, with samples across the keyboard.";
      }
      return "";
    case InstrumentType::MidiOut: return "MIDI out: plays an outside instrument over MIDI instead of a sound here.";
    default: return "";
  }
}

}  // namespace

std::string sound_help(const Track& t, const std::string& label_in, ParamId param) {
  const bool synth = t.instrument == InstrumentType::Macro;
  const bool slicer = t.instrument == InstrumentType::Sampler && t.sampler.mode == SamplerMode::Slice;
  const EngineHelp* eng =
      synth && t.macro.engine >= 0 && t.macro.engine < kNumEngineHelp ? &kEngines[t.macro.engine] : nullptr;

  switch (param) {
    case kParamHarmonics: return eng ? eng->harmonics : "";
    case kParamTimbre: return eng ? eng->timbre : "";
    case kParamMorph: return eng ? eng->morph : "";
    case kParamFmAmount:
      return "How much the note's envelope bends its pitch. Negative bends it down.";
    case kParamTimbreAmount:
      return "How much the note's envelope moves Timbre. Negative moves it down.";
    case kParamMorphAmount:
      return "How much the note's envelope moves Morph. Negative moves it down.";
    case kParamGlideTime:
      return "How long a gliding note takes to slide to its pitch. Notes glide when they touch and have Glide on.";
    case kParamAmpMode:
      return "Low-pass gate: each note dies away by itself, darkening like a struck sound. ADSR: notes sustain while held.";
    case kParamDecay:
      return "How long each note takes to die away.";
    case kParamLpgColour:
      return "How much the note darkens as it dies away, from a plain fade to a muffled pluck.";
    case kParamAttack:
      return "How long a note takes to rise to full level.";
    case kParamDecayTime:
      return "How long a note takes to fall from full level to the Sustain level.";
    case kParamSustain:
      return "The level a held note stays at after its decay.";
    case kParamRelease:
      return "How long a note takes to fade away after it ends.";
    case kParamRootNote:
      return slicer ? "The note that plays slice 1. Each note above plays the next slice."
                    : "The note at which the sample plays at its own pitch. Higher notes play it higher.";
    case kParamFineTune:
      return "Tunes the sample up or down by less than a semitone.";
    case kParamTranspose:
      return "Repitches every slice by semitones. R steps an octave.";
    case kParamSampleStart:
      return "Where in the sample each note starts playing.";
    case kParamSampleEnd:
      return "Where in the sample each note stops playing.";
    case kParamLoopMode:
      return "Off plays the sample once. Forward repeats the loop while the note is held. Ping-pong plays it back and forth.";
    case kParamLoopStart:
      return "Where the loop begins. Edit sample shows it and the loop's join.";
    case kParamLoopEnd:
      return "Where the loop ends and jumps back to Loop start.";
    case kParamLoopCrossfade:
      return "Blends the loop's end into its start, to smooth a click at the join.";
    case kParamReverse:
      return "Plays the sample backward.";
    case kParamSliceMode:
      return "Equal cuts the sample into equal slices. At transients cuts at each hit. By hand uses your own cuts from Edit slices.";
    case kParamSlices:
      return slicer && t.sampler.slice_transients ? "The most slices to cut at transients; the strongest hits are used."
                                                  : "How many equal slices to cut the sample into.";
    case kParamFilterType:
      return "The filter: low-pass darkens, band-pass thins, high-pass removes the low end. LP + HP does both.";
    case kParamCutoff:
      return "Where the filter cuts: lower is darker.";
    case kParamHpCutoff:
      return "Where the high-pass filter cuts: higher removes more of the low end.";
    case kParamResonance:
      return "Emphasis at the cutoff: higher rings and whistles.";
    case kParamDrive:
      return "Saturation: adds warmth, then grit, as it rises.";
    default: break;
  }

  // Rows that aren't one setting. Modulator rows are indented; their labels start with spaces.
  const bool mod_row = !label_in.empty() && label_in[0] == ' ';
  const std::string label = label_in.substr(label_in.find_first_not_of(' ') == std::string::npos ? 0 : label_in.find_first_not_of(' '));
  if (mod_row) {
    if (label == "to") return "The setting this modulator moves.";
    if (label == "depth") return "How far it moves the setting. Negative moves it the other way.";
    if (label == "shape") return "The LFO's waveform.";
    if (label == "rate") return "How fast the LFO cycles.";
    if (label == "sync to tempo") return "On: the rate is in bars and beats, following the tempo.";
    if (label == "phase") return "Each note: the LFO restarts with every note. Otherwise one LFO runs across all notes.";
    if (label == "attack") return "How long the modulator's envelope takes to rise.";
    if (label == "decay") return "How long the modulator's envelope takes to fall back.";
    return "";
  }
  if (label.compare(0, 10, "Modulator ") == 0)
    return "Moves another setting automatically: an envelope per note, an LFO, velocity, or the note's pitch.";
  if (label == "Engine") return engine_text(t);
  if (label == "Load a sound preset") return "Loads a saved sound onto this track. Its notes stay.";
  if (label == "Load a kit") return "Loads a saved drum kit onto this track. Its notes stay.";
  if (label == "Save as a sound preset" || label == "Save the kit") return "Saves this track's sound to use on other tracks and songs.";
  if (label == "Polyphony")
    return "How many notes can play at once. At 1, a new note cuts the last and can glide to it.";
  if (label == "Polyphony per drum") return "How many hits of the same drum can ring at once.";
  if (label == "Output") return "Main: the engine's sound. Aux: its second sound, a variant. Mix: both together.";
  if (label == "Arpeggio") return "How fast a held chord's arpeggio steps, in note lengths.";
  if (label == "Sample") return "The sample this track plays. Press A to choose one.";
  if (label == "Record") return "Records a new sample from an input.";
  if (label == "Edit sample")
    return "A full-screen editor: Start, End and loop points, Find a loop, normalize, crop and fades.";
  if (label == "Edit slices") return "A full-screen editor: see, move, add and remove the slices' cuts.";
  if (label == "Library preset") return "The sample library preset this track plays.";
  if (label == "Zones") return "How many samples the preset has, and which notes they cover.";
  if (label == "Slot") return "Which drum the Slot settings below change. Each slot plays on its own note.";
  if (label == "Slot sample") return "The sample this drum plays.";
  if (label == "Record into slot") return "Records a new sample for this drum.";
  if (label == "Slot tune") return "Repitches this drum by semitones.";
  if (label == "Slot level") return "This drum's volume.";
  if (label == "Slot pan") return "Where this drum sits, left to right.";
  if (label == "Choke group") return "Drums in the same group cut each other off, like an open and closed hi-hat.";
  if (label == "Slot attack") return "Fades this drum in, softening its hit.";
  if (label == "Slot decay") return "Cuts this drum short. Full lets the whole sample play.";
  if (label == "Slot reverb" || label == "Slot delay" || label == "Slot chorus")
    return "Sends this drum to the effect, on top of the track's own send.";
  if (label == "Timing") return "Plays this track's notes early or late. Early helps a sound that's slow to start.";
  if (label == "Swing") return "Delays every other step for a shuffle. Song's follows the song's swing.";
  if (label == "MIDI channel") return "The channel this track's notes are sent on.";
  if (label == "CC A" || label == "CC B") return "A MIDI controller this track can send, from lanes and modulators.";
  if (label == "Devices") return "The MIDI devices connected.";
  return "";
}

}  // namespace twill
