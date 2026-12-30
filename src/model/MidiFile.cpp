#include "model/MidiFile.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>

namespace twill {

namespace {

struct Reader {
  const uint8_t* p;
  const uint8_t* end;
  bool ok = true;
  bool more() const { return ok && p < end; }
  uint8_t u8() {
    if (p >= end) {
      ok = false;
      return 0;
    }
    return *p++;
  }
  uint32_t be(int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; ++i) v = (v << 8) | u8();
    return v;
  }
  uint32_t var() {  // a variable-length quantity, at most four bytes
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
      const uint8_t b = u8();
      v = (v << 7) | (b & 0x7F);
      if (!(b & 0x80)) return v;
    }
    ok = false;
    return v;
  }
  void skip(uint32_t n) {
    if (uint32_t(end - p) < n) {
      ok = false;
      p = end;
    } else {
      p += n;
    }
  }
};

}  // namespace

bool read_midi_file(const uint8_t* data, size_t size, MidiFileNotes& out, std::string& error) {
  out = MidiFileNotes{};
  Reader r{data, data + size};
  if (size < 14 || r.be(4) != 0x4D546864) {  // "MThd"
    error = "Not a MIDI file";
    return false;
  }
  const uint32_t hlen = r.be(4);
  const int format = int(r.be(2));
  const int tracks = int(r.be(2));
  const int division = int(r.be(2));
  if (hlen > 6) r.skip(hlen - 6);
  if (!r.ok || format > 1) {
    error = format > 1 ? "MIDI file type 2 isn't supported" : "Not a MIDI file";
    return false;
  }
  if (division & 0x8000 || division == 0) {
    error = "This MIDI file's timing (SMPTE) isn't supported";
    return false;
  }
  const double scale = double(kTicksPerQuarter) / division;
  auto ticks = [&](uint64_t t) { return Tick(std::llround(double(t) * scale)); };

  struct Open {
    uint64_t at;
    uint8_t velocity;
  };
  uint64_t last = 0;
  for (int t = 0; t < tracks && r.more(); ++t) {
    // Chunks that aren't tracks are skipped, as the standard says.
    uint32_t tag = r.be(4), len = r.be(4);
    while (r.ok && tag != 0x4D54726B) {  // "MTrk"
      r.skip(len);
      if (!r.more()) break;
      tag = r.be(4), len = r.be(4);
    }
    if (!r.ok || tag != 0x4D54726B) break;
    Reader tr{r.p, r.p + std::min<size_t>(len, size_t(r.end - r.p))};
    r.skip(len);
    std::map<int, std::deque<Open>> open;  // channel << 8 | pitch: notes on, first on first off
    uint64_t now = 0;
    uint8_t status = 0;
    auto note_off = [&](int ch, int pitch) {
      auto it = open.find(ch << 8 | pitch);
      if (it == open.end() || it->second.empty()) return;
      const Open o = it->second.front();
      it->second.pop_front();
      Note n;
      n.pitch = uint8_t(pitch);
      n.velocity = uint8_t(std::max(1, int(o.velocity)));
      n.start = ticks(o.at);
      n.length = std::max<Tick>(1, ticks(now) - n.start);
      out.notes.push_back(n);
    };
    while (tr.more()) {
      now += tr.var();
      uint8_t b = tr.u8();
      if (b == 0xFF) {  // meta: only the end of the track matters
        const uint8_t type = tr.u8();
        const uint32_t n = tr.var();
        tr.skip(n);
        if (type == 0x2F) break;
        continue;
      }
      if (b == 0xF0 || b == 0xF7) {  // system exclusive
        tr.skip(tr.var());
        continue;
      }
      uint8_t d1;
      if (b & 0x80) {
        status = b;
        d1 = tr.u8();
      } else {  // running status
        if (!status) {
          tr.ok = false;
          break;
        }
        d1 = b;
      }
      const int kind = status >> 4, ch = status & 15;
      const uint8_t d2 = (kind == 0xC || kind == 0xD) ? 0 : tr.u8();
      if (kind == 0x9 && d2 > 0) open[ch << 8 | (d1 & 0x7F)].push_back(Open{now, d2});
      else if (kind == 0x8 || kind == 0x9) note_off(ch, d1 & 0x7F);
    }
    // Notes never let go end with the track.
    for (auto& [key, q] : open)
      while (!q.empty()) note_off(key >> 8, key & 0xFF);
    last = std::max(last, now);
    if (!tr.ok) break;
  }
  out.end = ticks(last);
  for (const Note& n : out.notes) out.end = std::max(out.end, n.start + n.length);
  std::stable_sort(out.notes.begin(), out.notes.end(), [](const Note& a, const Note& b) {
    return a.start != b.start ? a.start < b.start : a.pitch < b.pitch;
  });
  if (out.notes.empty()) {
    error = "No notes in this MIDI file";
    return false;
  }
  return true;
}

int gm_drum_pad_note(int note) {
  if (note >= 36 && note <= 51) return note;
  switch (note) {
    case 35: return 36;  // acoustic bass drum: the kick
    case 52:             // Chinese cymbal
    case 55:             // splash
    case 57: return 49;  // crash 2: the cymbal
    case 53:             // ride bell
    case 59: return 51;  // ride 2: the ride
    case 54: return 42;  // tambourine: the closed hat, the nearest steady tick
    default: return -1;
  }
}

namespace {

void put_var(std::vector<uint8_t>& o, uint32_t v) {
  uint8_t b[4];
  int n = 0;
  do b[n++] = uint8_t(v & 0x7F), v >>= 7;
  while (v && n < 4);
  while (n-- > 0) o.push_back(uint8_t(b[n] | (n ? 0x80 : 0)));
}

void put_be(std::vector<uint8_t>& o, uint32_t v, int bytes) {
  for (int i = bytes - 1; i >= 0; --i) o.push_back(uint8_t(v >> (8 * i)));
}

}  // namespace

std::vector<uint8_t> write_midi_file(const std::vector<Note>& notes, const MidiFileOut& info) {
  // Events at their tick: note offs (kind 0) before note ons (kind 1) at the same tick, so a note
  // repeated straight after itself ends before it starts again.
  struct Ev {
    Tick at;
    int kind;
    uint8_t pitch, velocity;
  };
  std::vector<Ev> evs;
  for (const Note& n : notes) {
    if (n.start < 0 || n.start >= info.length) continue;
    const Tick end = std::min(n.start + std::max<Tick>(1, n.length), info.length);
    const uint8_t pitch = uint8_t(std::min<int>(127, n.pitch));
    evs.push_back({n.start, 1, pitch, uint8_t(std::max(1, std::min(127, int(n.velocity))))});
    evs.push_back({end, 0, pitch, 0});
  }
  std::stable_sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) {
    return a.at != b.at ? a.at < b.at : a.kind < b.kind;
  });

  std::vector<uint8_t> trk;
  auto meta = [&trk](uint8_t type, const std::vector<uint8_t>& data) {
    trk.push_back(0);
    trk.push_back(0xFF);
    trk.push_back(type);
    put_var(trk, uint32_t(data.size()));
    trk.insert(trk.end(), data.begin(), data.end());
  };
  if (!info.name.empty()) meta(0x03, std::vector<uint8_t>(info.name.begin(), info.name.end()));
  const uint32_t us = uint32_t(std::lround(60000000.0 / std::max(1.0f, info.tempo)));
  meta(0x51, {uint8_t(us >> 16), uint8_t(us >> 8), uint8_t(us)});
  int den_pow = 0;
  while ((1 << den_pow) < info.time_sig_den && den_pow < 7) ++den_pow;
  meta(0x58, {uint8_t(info.time_sig_num), uint8_t(den_pow), 24, 8});
  const uint8_t ch = info.drums ? 9 : 0;
  Tick now = 0;
  for (const Ev& e : evs) {
    put_var(trk, uint32_t(e.at - now));
    now = e.at;
    trk.push_back(uint8_t((e.kind ? 0x90 : 0x80) | ch));
    trk.push_back(e.pitch);
    trk.push_back(e.kind ? e.velocity : 64);
  }
  put_var(trk, uint32_t(std::max<Tick>(0, info.length - now)));
  trk.insert(trk.end(), {0xFF, 0x2F, 0x00});

  std::vector<uint8_t> out = {'M', 'T', 'h', 'd'};
  put_be(out, 6, 4);
  put_be(out, 0, 2);  // type 0
  put_be(out, 1, 2);  // one track
  put_be(out, uint32_t(kTicksPerQuarter), 2);
  out.insert(out.end(), {'M', 'T', 'r', 'k'});
  put_be(out, uint32_t(trk.size()), 4);
  out.insert(out.end(), trk.begin(), trk.end());
  return out;
}

}  // namespace twill
