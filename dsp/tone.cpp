#include "tone.h"
#include <algorithm>
#include <cmath>

namespace bimba {
namespace {

// Runs the engine over the whole take; `before` sets the parameters for a block, `after` sees the engine when it is done.
template <typename Before, typename After>
void sweep(const float* left, const float* right, float* outLeft, float* outRight, size_t length,
           double sampleRate, Range range, Before before, After after) {
    Engine engine;
    engine.prepare(sampleRate, range, Mode::quality);
    const size_t latency = static_cast<size_t>(engine.latency());
    float inL[toneHop], inR[toneHop], l[toneHop], r[toneHop];
    for (size_t fed = 0; fed < length + latency; fed += toneHop) {
        for (size_t i = 0; i < toneHop; ++i) {
            inL[i] = fed + i < length ? left[fed + i] : 0.0f;
            inR[i] = fed + i < length ? right[fed + i] : 0.0f;
        }
        Params p;
        p.scale = Scale::chromatic;
        before(static_cast<int64_t>(fed) - static_cast<int64_t>(latency), p);
        engine.process(inL, inR, l, r, toneHop, p);
        for (size_t i = 0; i < toneHop; ++i) {
            const size_t at = fed + i;
            if (at < latency || at - latency >= length) continue;
            if (outLeft != nullptr) outLeft[at - latency] = l[i];
            if (outRight != nullptr) outRight[at - latency] = r[i];
        }
        after(static_cast<int64_t>(fed + toneHop) - static_cast<int64_t>(latency), engine);
    }
}

} // namespace

std::vector<float> trackPitch(const float* left, const float* right, size_t length, double sampleRate, Range range) {
    std::vector<float> pitch((length + toneHop - 1) / toneHop, 0.0f);
    sweep(left, right, nullptr, nullptr, length, sampleRate, range,
          [](int64_t, Params&) {},
          [&](int64_t time, const Engine& engine) {
              if (time >= 0 && static_cast<size_t>(time / toneHop) < pitch.size())
                  pitch[static_cast<size_t>(time / toneHop)] = engine.sungPitch();
          });
    return pitch;
}

namespace {

// The sung pitch where it can be trusted, smoothed; 0 elsewhere. Consonants, onsets and tails give the detector jumpy
// values that would each become a note of their own.
std::vector<float> steady(const std::vector<float>& pitch, double sampleRate) {
    const auto hops = [sampleRate](double seconds) { return static_cast<size_t>(seconds * sampleRate / toneHop); };
    const size_t half = hops(0.025), shortest = hops(0.050), bridge = hops(0.030), size = pitch.size();
    std::vector<float> out(size, 0.0f), near;

    // Median of the voiced neighbourhood; kept only where the voice is mostly there and close to it.
    for (size_t i = 0; i < size; ++i) {
        if (pitch[i] <= 0.0f) continue;
        const size_t lo = i > half ? i - half : 0, hi = std::min(size, i + half + 1);
        near.clear();
        for (size_t k = lo; k < hi; ++k)
            if (pitch[k] > 0.0f) near.push_back(pitch[k]);
        std::nth_element(near.begin(), near.begin() + static_cast<std::ptrdiff_t>(near.size() / 2), near.end());
        const float median = near[near.size() / 2];
        if (near.size() * 5 >= (hi - lo) * 3 && std::abs(pitch[i] - median) <= 1.5f) out[i] = median;
    }
    // Close short holes, then drop stretches too short to be a note.
    for (size_t i = 0, last = 0; i < size; ++i) {
        if (out[i] <= 0.0f) continue;
        if (last > 0 && i - last <= bridge)
            for (size_t k = last; k < i; ++k)
                if (out[k] <= 0.0f) out[k] = out[last - 1];
        last = i + 1;
    }
    for (size_t start = 0; start < size;) {
        if (out[start] <= 0.0f) { ++start; continue; }
        size_t end = start;
        while (end < size && out[end] > 0.0f) ++end;
        if (end - start < shortest) std::fill(out.begin() + static_cast<std::ptrdiff_t>(start), out.begin() + static_cast<std::ptrdiff_t>(end), 0.0f);
        start = end;
    }
    return out;
}

// A scoop or a fall-off is part of the note it belongs to: the shortest note joins its longer neighbour until every note
// lasts long enough to be heard as one.
void absorbShortNotes(std::vector<int>& notes, double sampleRate) {
    const size_t shortest = static_cast<size_t>(0.070 * sampleRate / toneHop), reach = static_cast<size_t>(0.060 * sampleRate / toneHop);
    struct Note { size_t start, end; int pitch; };
    std::vector<Note> list;
    for (size_t i = 0; i < notes.size(); ++i) {
        if (notes[i] < 0) continue;
        if (!list.empty() && list.back().end == i && list.back().pitch == notes[i]) ++list.back().end;
        else list.push_back({ i, i + 1, notes[i] });
    }
    auto length = [&list](size_t i) { return list[i].end - list[i].start; };
    auto touches = [&list, reach](size_t a) { return list[a + 1].start - list[a].end <= reach; };
    for (;;) {
        size_t worst = list.size();
        for (size_t i = 0; i < list.size(); ++i) {
            const bool alone = !(i > 0 && touches(i - 1)) && !(i + 1 < list.size() && touches(i));
            if (length(i) < shortest && !alone && (worst == list.size() || length(i) < length(worst))) worst = i;
        }
        if (worst == list.size()) break;
        const bool left = worst > 0 && touches(worst - 1), right = worst + 1 < list.size() && touches(worst);
        const size_t into = left && (!right || length(worst - 1) >= length(worst + 1)) ? worst - 1 : worst + 1;
        const size_t first = std::min(into, worst);
        list[first] = { list[first].start, list[first + 1].end, list[into].pitch };
        list.erase(list.begin() + static_cast<std::ptrdiff_t>(first + 1));
        // The merged note may now meet another of the same pitch.
        for (size_t i = first > 0 ? first - 1 : 0; i < first + 1 && i + 1 < list.size();) {
            if (list[i].pitch == list[i + 1].pitch && touches(i)) {
                list[i].end = list[i + 1].end;
                list.erase(list.begin() + static_cast<std::ptrdiff_t>(i + 1));
            } else ++i;
        }
    }
    std::fill(notes.begin(), notes.end(), -1);
    for (const Note& note : list)
        std::fill(notes.begin() + static_cast<std::ptrdiff_t>(note.start), notes.begin() + static_cast<std::ptrdiff_t>(note.end), note.pitch);
}

} // namespace

// Cheapest path through the allowed notes for each steady stretch: distance from the sung pitch, plus a price for every
// change. Vibrato and drift are not worth the price; a real new note is.
std::vector<int> centreNotes(const std::vector<float>& sung, uint16_t noteMask, double sampleRate) {
    std::vector<int> notes(sung.size(), -1), allowed;
    for (int k = 24; k <= 108; ++k)
        if ((noteMask >> (k % 12)) & 1) allowed.push_back(k);
    if (allowed.empty()) return notes;
    const std::vector<float> pitch = steady(sung, sampleRate);

    // A step of one semitone and back must last about 80 ms to be kept.
    const float price = static_cast<float>(0.04 * sampleRate / toneHop);
    const size_t states = allowed.size();
    std::vector<float> cost(states);
    std::vector<uint8_t> changed;  // per hop and note: the best path arrived from another note
    std::vector<size_t> bestPrev;  // per hop: that other note

    for (size_t start = 0; start < pitch.size();) {
        if (pitch[start] <= 0.0f) { ++start; continue; }
        size_t end = start;
        while (end < pitch.size() && pitch[end] > 0.0f) ++end;

        std::fill(cost.begin(), cost.end(), 0.0f);
        changed.assign((end - start) * states, 0);
        bestPrev.assign(end - start, 0);
        for (size_t t = start; t < end; ++t) {
            const size_t best = static_cast<size_t>(std::min_element(cost.begin(), cost.end()) - cost.begin());
            const float jump = cost[best] + price, floor = cost[best];
            bestPrev[t - start] = best;
            for (size_t k = 0; k < states; ++k) {
                if (t > start && jump < cost[k]) {
                    cost[k] = jump;
                    changed[(t - start) * states + k] = 1;
                }
                const float off = std::min(std::abs(pitch[t] - static_cast<float>(allowed[k])), 2.0f);
                cost[k] += off * off - floor; // keeps the numbers small over long stretches
            }
        }
        size_t k = static_cast<size_t>(std::min_element(cost.begin(), cost.end()) - cost.begin());
        for (size_t t = end; t-- > start;) {
            notes[t] = allowed[k];
            if (changed[(t - start) * states + k]) k = bestPrev[t - start];
        }
        start = end;
    }
    absorbShortNotes(notes, sampleRate);
    return notes;
}

void renderNotes(const float* left, const float* right, float* outLeft, float* outRight, size_t length,
                 double sampleRate, Range range, const std::vector<int>& notes) {
    // Every other hop takes the nearest note in time, so the engine never picks one of its own.
    std::vector<int> filled = notes;
    for (size_t i = 0, last = 0; i <= notes.size(); ++i) { // last: one past the previous note
        if (i < notes.size() && notes[i] < 0) continue;
        const int before = last > 0 ? notes[last - 1] : -1, after = i < notes.size() ? notes[i] : before;
        for (size_t k = last; k < i; ++k)
            filled[k] = before >= 0 && (k < last + (i - last) / 2 || i == notes.size()) ? before : after;
        last = i + 1;
    }

    sweep(left, right, outLeft, outRight, length, sampleRate, range,
          [&](int64_t time, Params& p) {
              if (filled.empty()) return;
              const auto hop = static_cast<size_t>(std::max<int64_t>(0, time) / toneHop);
              p.midiNote = filled[std::min(hop, filled.size() - 1)];
          },
          [](int64_t, const Engine&) {});
}

} // namespace bimba
