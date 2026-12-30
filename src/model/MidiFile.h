// Standard MIDI files (.mid), read into notes for a clip: types 0 and 1, every track and channel
// merged, timing and velocities as in the file (design §6, "Importing MIDI files").
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "model/Project.h"

namespace twill {

struct MidiFileNotes {
  std::vector<Note> notes;  // start and length in Twill's ticks; ids not set; sorted by start, then pitch
  Tick end = 0;             // where the file ends (its last end-of-track, or last note off), in ticks
};

// False with `error` set if the data isn't a MIDI file Twill can read (SMPTE timing, say).
bool read_midi_file(const uint8_t* data, size_t size, MidiFileNotes& out, std::string& error);

// A General MIDI drum note on the factory kit's pads (36-51, which follow the General MIDI layout),
// or the nearest pad of the same kind for common notes outside them; -1 for none.
int gm_drum_pad_note(int note);

// A clip's notes as a type 0 MIDI file at Twill's 960 ticks a quarter note: tempo, time signature
// and name first, then the notes on one channel (10 for drums), ending at `length`. Notes starting
// at or after `length` are left out, and the rest are cut off there, as the clip's loop plays them.
struct MidiFileOut {
  std::string name;
  float tempo = 120;
  int time_sig_num = 4, time_sig_den = 4;
  bool drums = false;
  Tick length = 0;
};
std::vector<uint8_t> write_midi_file(const std::vector<Note>& notes, const MidiFileOut& info);

}  // namespace twill
