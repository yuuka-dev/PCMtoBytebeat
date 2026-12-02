// SPDX-License-Identifier: GPL-3.0-or-later
#include "distill/style.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "distill/key.hpp"
#include "distill/melody.hpp"
#include "distill/rhythm.hpp"
#include "distill/score.hpp"
#include "distill/synth.hpp"
#include "distill/transcribe.hpp"

namespace w2b::distill {

namespace {

// 小数 1 桁の百分率（"84.9 %"）．NaN なら "n/a"．
std::string percent(double ratio) {
    if (std::isnan(ratio)) {
        return "n/a";
    }
    std::ostringstream s;
    s << std::fixed << std::setprecision(1) << 100.0 * ratio << " %";
    return s.str();
}

std::string hertz(double frequency) {
    std::ostringstream s;
    s << std::fixed << std::setprecision(0) << frequency;
    return s.str();
}

// 音程テーブル（distill/score の Tuning）の丸めによる，平均律からのずれの最大値（セント）．
double tuning_table_error(std::uint32_t rate) {
    const Tuning tuning = make_tuning(rate);
    double worst = 0.0;
    for (int note = 0; note < kNoteCount; ++note) {
        const double cents =
            1200.0 * std::log2(note_frequency(tuning, rate, note) / equal_temperament_frequency(note));
        worst = std::max(worst, std::abs(cents));
    }
    return worst;
}

Arrangement arrange_chiptune_style(const Analysis& analysis, int tolerance, bool loop) {
    const Song song = arrange_chiptune(analysis);
    // 参照シンセが楽譜を参照し続けるので，結果と同じ寿命で持つ．
    const auto built = std::make_shared<const Distilled>(build_synth_program(song, tolerance, loop));
    const auto synth = std::make_shared<const ReferenceSynth>(built->song);

    Arrangement out;
    out.program = built->program;
    out.tick = built->song.tick;
    out.steps = built->song.noise.size();
    out.reference = [built, synth, loop](std::uint64_t t) { return synth->byte(t, loop); };
    out.tuning_error_cents = tuning_table_error(analysis.rate);

    std::ostringstream patterns;
    patterns << "patterns: notes " << built->notes[0].pattern_count() << " / " << built->notes[1].pattern_count()
             << " / " << built->notes[2].pattern_count() << ", levels " << built->levels.pattern_count()
             << " (changed " << built->changed << " steps)";
    out.report.push_back(patterns.str());

    const Key key = estimate_key(analysis);
    const ScoreStats stats = score_stats(built->song, key);
    // 調が分からないときは「調の中の音の割合」を出さない（どの音も調の中として数えてしまうため）．
    out.report.push_back("score: key " + key_name(key) + (key.known ? ", in key " + percent(stats.in_key) : "") +
                         ", semitone clashes " + percent(stats.clashes));
    return out;
}

Arrangement arrange_melody_style(const Analysis& analysis, bool loop) {
    const auto line = std::make_shared<const MelodyLine>(arrange_melody(analysis));

    Arrangement out;
    out.program = build_melody_program(*line, loop);
    out.tick = line->tick;
    out.steps = line->multipliers.size();
    out.reference = [line, loop](std::uint64_t t) { return melody_byte(*line, t, loop); };
    out.tuning_error_cents = line->worst_cents;

    std::size_t sounding = 0;
    for (const std::uint8_t m : line->multipliers) {
        sounding += (m != kMelodyRest) ? 1 : 0;
    }
    std::ostringstream text;
    text << "melody: " << sounding << " of " << out.steps << " steps sound, range "
         << hertz(melody_frequency(*line, kMelodyMinMultiplier)) << " to "
         << hertz(melody_frequency(*line, kMelodyMaxMultiplier)) << " Hz, " << line->moved
         << " steps moved by octaves to fit";
    out.report.push_back(text.str());
    return out;
}

Arrangement arrange_rhythm_style(const Analysis& analysis, int tolerance, bool loop) {
    const RhythmScore score = arrange_rhythm(analysis);
    // 参照シンセが楽譜を参照し続けるので，結果と同じ寿命で持つ．
    const auto built = std::make_shared<const RhythmBuilt>(build_rhythm_program(score, tolerance, loop));
    const auto synth = std::make_shared<const RhythmSynth>(built->score);

    Arrangement out;
    out.program = built->program;
    out.tick = built->score.tick;
    out.steps = built->score.bass.size();
    out.reference = [built, synth, loop](std::uint64_t t) { return synth->byte(t, loop); };
    out.tuning_error_cents = tuning_table_error(analysis.rate);

    std::size_t bass = 0;
    std::size_t kick = 0;
    std::size_t snare = 0;
    std::size_t hat = 0;
    for (std::size_t s = 0; s < out.steps; ++s) {
        bass += (built->score.bass[s].level > 0) ? 1 : 0;
        kick += (built->score.kick[s] > 0) ? 1 : 0;
        snare += (built->score.snare[s] > 0) ? 1 : 0;
        hat += (built->score.hat[s] > 0) ? 1 : 0;
    }
    std::ostringstream hits;
    hits << "rhythm: kick " << kick << ", snare " << snare << ", hat " << hat << ", bass " << bass << " of "
         << out.steps << " steps";
    out.report.push_back(hits.str());
    std::ostringstream patterns;
    patterns << "patterns: notes " << built->notes.pattern_count() << ", levels " << built->levels.pattern_count()
             << " (changed " << built->changed << " steps)";
    out.report.push_back(patterns.str());
    return out;
}

}  // namespace

const char* style_name(Style style) {
    switch (style) {
        case Style::Chiptune:
            return "chiptune";
        case Style::Melody:
            return "melody";
        case Style::Rhythm:
            return "rhythm";
    }
    return "chiptune";
}

std::optional<Style> style_from_name(std::string_view name) {
    for (const Style style : {Style::Chiptune, Style::Melody, Style::Rhythm}) {
        if (name == style_name(style)) {
            return style;
        }
    }
    return std::nullopt;
}

Arrangement arrange(Style style, const Analysis& analysis, int tolerance, bool loop) {
    if (analysis.steps.empty()) {
        throw std::invalid_argument("distill: the analysis has no steps");
    }
    switch (style) {
        case Style::Chiptune:
            return arrange_chiptune_style(analysis, tolerance, loop);
        case Style::Melody:
            return arrange_melody_style(analysis, loop);
        case Style::Rhythm:
            return arrange_rhythm_style(analysis, tolerance, loop);
    }
    throw std::invalid_argument("distill: unknown style");
}

std::optional<std::uint64_t> first_mismatch(const Arrangement& arrangement) {
    const std::uint64_t end = static_cast<std::uint64_t>(arrangement.steps) * arrangement.tick + arrangement.tick;
    for (std::uint64_t t = 0; t <= end; ++t) {
        if (ir::output_byte(ir::eval(arrangement.program, static_cast<double>(t))) != arrangement.reference(t)) {
            return t;
        }
    }
    return std::nullopt;
}

std::vector<float> render_reference(const Arrangement& arrangement, std::uint64_t count) {
    std::vector<float> audio(static_cast<std::size_t>(count));
    for (std::size_t t = 0; t < audio.size(); ++t) {
        audio[t] = (static_cast<float>(arrangement.reference(t)) - 128.0f) / 128.0f;
    }
    return audio;
}

}  // namespace w2b::distill
