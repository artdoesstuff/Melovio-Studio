#include "MidiFileIO.hpp"

#include "InstrumentFactory.hpp"
#include "../state/ProjectCommands.hpp"

#include <wauvio/midi.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace melovio::engine {

namespace {

/// Strict RFC 3629 UTF-8 validator (rejects overlongs, UTF-16 surrogates, and >U+10FFFF).
bool isValidUtf8(const std::vector<std::uint8_t>& b) noexcept {
    std::size_t i = 0u;
    while (i < b.size()) {
        const std::uint8_t c = b[i];
        if (c < 0x80u) {
            ++i;
        } else if (c >= 0xC2u && c <= 0xDFu) {
            if (i + 1u >= b.size() || (b[i + 1u] & 0xC0u) != 0x80u) return false;
            i += 2u;
        } else if (c >= 0xE0u && c <= 0xEFu) {
            if (i + 2u >= b.size() || (b[i + 1u] & 0xC0u) != 0x80u || (b[i + 2u] & 0xC0u) != 0x80u) return false;
            if (c == 0xE0u && b[i + 1u] < 0xA0u) return false; // overlong 3-byte
            if (c == 0xEDu && b[i + 1u] >= 0xA0u) return false; // UTF-16 surrogate U+D800..U+DFFF
            i += 3u;
        } else if (c >= 0xF0u && c <= 0xF4u) {
            if (i + 3u >= b.size() || (b[i + 1u] & 0xC0u) != 0x80u ||
                (b[i + 2u] & 0xC0u) != 0x80u || (b[i + 3u] & 0xC0u) != 0x80u) return false;
            if (c == 0xF0u && b[i + 1u] < 0x90u) return false; // overlong 4-byte
            if (c == 0xF4u && b[i + 1u] >= 0x90u) return false; // > U+10FFFF
            i += 4u;
        } else {
            return false;
        }
    }
    return true;
}

void appendUtf8(std::string& out, std::uint32_t cp) {
    if (cp < 0x80u) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800u) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp < 0x10000u) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

/// Decodes Shift-JIS (CP932) Japanese kana/symbols commonly found in VOCALOID/UTAU/DOMINO .mid files.
std::string decodeShiftJisToUtf8(const std::vector<std::uint8_t>& b) {
    std::string out;
    out.reserve(b.size() * 2u);
    std::size_t i = 0u;
    while (i < b.size()) {
        const std::uint8_t c1 = b[i];
        if (c1 < 0x80u) {
            out.push_back(static_cast<char>(c1));
            ++i;
            continue;
        }
        // Half-width katakana 0xA1..0xDF -> U+FF61..U+FF9F
        if (c1 >= 0xA1u && c1 <= 0xDFu) {
            appendUtf8(out, 0xFF61u + static_cast<std::uint32_t>(c1 - 0xA1u));
            ++i;
            continue;
        }
        if (i + 1u < b.size()) {
            const std::uint8_t c2 = b[i + 1u];
            if (c1 == 0x82u && c2 >= 0x9Fu && c2 <= 0xF1u) {
                // Hiragana ぁ (U+3041) .. ん (U+3093)
                appendUtf8(out, 0x3041u + static_cast<std::uint32_t>(c2 - 0x9Fu));
                i += 2u;
                continue;
            }
            if (c1 == 0x83u && c2 >= 0x40u && c2 <= 0x96u && c2 != 0x7Fu) {
                // Katakana ァ (U+30A1) .. ヶ (U+30F6) (Shift-JIS skips 0x7F)
                const std::uint32_t offset = (c2 < 0x7Fu) ? (c2 - 0x40u) : (c2 - 0x41u);
                appendUtf8(out, 0x30A1u + offset);
                i += 2u;
                continue;
            }
            if (c1 == 0x81u && c2 == 0x5Bu) {
                // Prolonged sound mark ー (U+30FC)
                appendUtf8(out, 0x30FCu);
                i += 2u;
                continue;
            }
            if (c1 == 0x81u && c2 == 0x40u) {
                out.push_back(' ');
                i += 2u;
                continue;
            }
            // Unknown 2-byte Shift-JIS char: skip pair cleanly
            i += 2u;
            continue;
        }
        ++i;
    }
    return out;
}

std::string cleanMidiLyric(const std::vector<std::uint8_t>& raw) {
    if (raw.empty()) return {};
    std::string s = isValidUtf8(raw)
        ? std::string(raw.begin(), raw.end())
        : decodeShiftJisToUtf8(raw);

    // Strip karaoke header lines (@KMIDI, @T, @L, etc.)
    if (!s.empty() && s[0] == '@') return {};

    // Trim whitespace, CR/LF, and leading karaoke line-break markers ('/' or '\\')
    std::size_t a = 0u;
    while (a < s.size() && (static_cast<unsigned char>(s[a]) <= 0x20u || s[a] == '/' || s[a] == '\\')) ++a;
    std::size_t b = s.size();
    while (b > a && static_cast<unsigned char>(s[b - 1u]) <= 0x20u) --b;
    return s.substr(a, b - a);
}

struct TimedLyric {
    double sec = 0.0;
    std::string text;
    bool used = false;
};

} // namespace

bool importMidiFileToProject(const std::string& path,
                             melovio::state::Project& project,
                             melovio::state::UndoStack& undo_stack,
                             std::string* err) {
    try {
        auto midi = wauvio::midi::track::load_midi(path);

        std::vector<melovio::state::Track> tracks_to_add;
        std::size_t color_idx = project.tracks.size();
        for (const auto& part : midi.parts) {
            if (part.notes.empty()) continue;

            melovio::state::Track tr;
            tr.id = project.allocateId();
            tr.type = melovio::state::TrackType::Midi;
            tr.name = part.name.empty()
                ? ("MIDI Ch " + std::to_string(part.channel + 1))
                : part.name;
            tr.color = melovio::state::defaultColorForTrackType(tr.type, color_idx++);
            // Sounds, levels and curves as Wauvio plays the file itself.
            tr.midi.source = melovio::state::MidiSource::GeneralMidi;
            tr.midi.gm_program = std::clamp(part.gm_program, 0, 127);
            tr.midi.percussion = part.is_percussion;
            tr.midi.gm_levels = true;
            tr.midi.instrument_name = part.is_percussion ? "StudioKit" : "AcousticGrandPiano";
            tr.midi.notes.reserve(part.notes.size());

            for (const auto& rn : part.notes) {
                if (rn.midi_note < 0 || rn.dur <= 0.005) continue;
                melovio::state::MidiNoteData mn;
                mn.id = project.allocateId();
                mn.start_sec = std::max(0.0, rn.t);
                mn.duration_sec = std::max(0.02, rn.dur);
                mn.midi_note = std::clamp(rn.midi_note, 0, 127);
                mn.velocity = static_cast<float>(std::clamp(wauvio::music::dynamics_to_velocity(rn.dyn) * rn.strength, 1.0 / 127.0, 1.0));
                mn.expression = static_cast<float>(rn.expression);
                mn.volume = static_cast<float>(rn.volume);
                mn.pan = static_cast<float>(rn.pan);
                mn.articulation = static_cast<int>(rn.articulation);
                mn.glide_from = rn.glide_from_midi;
                mn.bend = static_cast<float>(rn.pitch_bend_semitones);
                mn.bend_curve = rn.pitch_bend_curve;
                mn.level_curve = rn.level_curve;
                tr.midi.notes.push_back(mn);
            }
            if (tr.midi.notes.empty()) continue;
            tr.midi.content_version = 2u;
            tr.midi.rendered_version = 0u;
            tracks_to_add.push_back(std::move(tr));
        }

        if (tracks_to_add.empty()) {
            if (err) *err = "MIDI file contained no playable notes.";
            return false;
        }

        if (midi.initial_bpm > 20.0 && midi.initial_bpm < 400.0) {
            project.bpm = midi.initial_bpm;
        }
        if (!midi.time_signatures.empty()) {
            project.time_sig_num = std::clamp(midi.time_signatures.front().numerator, 1, 32);
            const int den = midi.time_signatures.front().denominator;
            project.time_sig_den = (den == 2 || den == 8 || den == 16) ? den : 4;
        }

        for (auto& tr : tracks_to_add) {
            undo_stack.pushAndExecute(std::make_unique<melovio::state::AddTrackCommand>(
                project, std::move(tr)));
        }
        return true;
    } catch (const std::exception& e) {
        if (err) *err = e.what();
        return false;
    }
}

bool importMidiFileToVocalTrack(const std::string& path,
                                melovio::state::Project& project,
                                std::uint64_t vocal_track_id,
                                melovio::state::UndoStack& undo_stack,
                                std::string* err) {
    auto* tr = project.findTrack(vocal_track_id);
    if (!tr || tr->type != melovio::state::TrackType::VocalSynth) {
        if (err) *err = "Target track is not a Vocal Synth track.";
        return false;
    }

    try {
        // 1. Parse raw SMF to extract Lyric (0x05) & Text (0x01) meta events with exact TempoMap timing
        auto parsed = wauvio::midi::parse_midi_file(path);
        wauvio::midi::TempoMap tempo_map;
        for (const auto& raw_tr : parsed.tracks) {
            for (const auto& ev : raw_tr.events) {
                if (ev.type == wauvio::midi::MidiEventType::Meta &&
                    ev.meta_type == 0x51u && ev.meta_data.size() == 3u) {
                    const std::uint32_t mpq =
                        (static_cast<std::uint32_t>(ev.meta_data[0]) << 16) |
                        (static_cast<std::uint32_t>(ev.meta_data[1]) << 8) |
                        (static_cast<std::uint32_t>(ev.meta_data[2]));
                    if (mpq > 0u) tempo_map.add_tempo_event(ev.abs_tick, mpq);
                }
            }
        }
        if (parsed.smpte_timing) tempo_map.finalize_smpte(parsed.smpte_fps, parsed.smpte_ticks_per_frame);
        else tempo_map.finalize(parsed.division);

        // Extract lyrics per source track index (preferring 0x05 Lyric, falling back to 0x01 Text)
        std::unordered_map<int, std::vector<TimedLyric>> track_lyrics;
        std::vector<TimedLyric> global_lyrics;
        for (std::size_t ti = 0u; ti < parsed.tracks.size(); ++ti) {
            std::vector<TimedLyric> lyr05;
            std::vector<TimedLyric> txt01;
            for (const auto& ev : parsed.tracks[ti].events) {
                if (ev.type != wauvio::midi::MidiEventType::Meta) continue;
                if (ev.meta_type == 0x05u || ev.meta_type == 0x01u) {
                    std::string cleaned = cleanMidiLyric(ev.meta_data);
                    if (cleaned.empty()) continue;
                    TimedLyric tl;
                    tl.sec = tempo_map.tick_to_seconds(ev.abs_tick);
                    tl.text = std::move(cleaned);
                    if (ev.meta_type == 0x05u) lyr05.push_back(std::move(tl));
                    else txt01.push_back(std::move(tl));
                }
            }
            auto& chosen_lyr = !lyr05.empty() ? lyr05 : txt01;
            if (!chosen_lyr.empty()) {
                for (const auto& x : chosen_lyr) global_lyrics.push_back(x);
                track_lyrics[static_cast<int>(ti)] = std::move(chosen_lyr);
            }
        }

        // 2. Load resolved notes via Wauvio's MIDI track loader
        auto midi = wauvio::midi::track::load_midi(path);

        // Prefer the melodic part whose source track actually contains MIDI lyric events
        const wauvio::midi::track::MidiPart* chosen = nullptr;
        std::size_t best_lyric_count = 0u;
        for (const auto& part : midi.parts) {
            if (part.is_percussion || part.notes.empty()) continue;
            auto it = track_lyrics.find(part.source_track_index);
            const std::size_t lcnt = (it != track_lyrics.end()) ? it->second.size() : 0u;
            if (lcnt > best_lyric_count) {
                best_lyric_count = lcnt;
                chosen = &part;
            }
        }
        if (!chosen) {
            for (const auto& part : midi.parts) {
                if (!part.is_percussion && !part.notes.empty()) { chosen = &part; break; }
            }
        }
        if (!chosen) {
            for (const auto& part : midi.parts) {
                if (!part.notes.empty()) { chosen = &part; break; }
            }
        }
        if (!chosen) {
            if (err) *err = "MIDI file contained no notes for vocal synthesis.";
            return false;
        }

        // Choose lyric pool: track-specific lyrics if present, else global lyrics (e.g. karaoke Track 0)
        std::vector<TimedLyric>* lyric_pool = nullptr;
        auto tit = track_lyrics.find(chosen->source_track_index);
        if (tit != track_lyrics.end() && !tit->second.empty()) {
            lyric_pool = &tit->second;
        } else if (!global_lyrics.empty()) {
            lyric_pool = &global_lyrics;
        }

        auto before = tr->vocal;
        auto after = tr->vocal;
        after.notes.clear();

        for (const auto& rn : chosen->notes) {
            if (rn.midi_note < 0 || rn.dur <= 0.005) continue;
            melovio::state::VocalNoteData vn;
            vn.id = project.allocateId();
            vn.start_sec = std::max(0.0, rn.t);
            vn.duration_sec = std::max(0.03, rn.dur);
            vn.midi_note = std::clamp(rn.midi_note, 36, 96);
            const double dyn_vel = wauvio::music::dynamics_to_velocity(rn.dyn) * rn.strength * rn.expression;
            vn.velocity = static_cast<float>(std::clamp(dyn_vel, 0.2, 1.0));
            vn.lyric = "ら";

            if (lyric_pool) {
                TimedLyric* best_match = nullptr;
                double best_dt = 0.085; // 85ms matching window around note onset
                for (auto& tl : *lyric_pool) {
                    if (tl.used) continue;
                    const double dt = std::fabs(tl.sec - vn.start_sec);
                    if (dt < best_dt) {
                        best_dt = dt;
                        best_match = &tl;
                    }
                }
                if (best_match) {
                    vn.lyric = best_match->text;
                    best_match->used = true;
                }
            }

            after.notes.push_back(std::move(vn));
        }

        if (after.notes.empty()) {
            if (err) *err = "No valid vocal notes found in MIDI file.";
            return false;
        }

        if (midi.initial_bpm > 20.0 && midi.initial_bpm < 400.0) {
            project.bpm = midi.initial_bpm;
        }

        undo_stack.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(
            project, tr->id, std::move(before), std::move(after), "Import MIDI to Vocal"));
        return true;
    } catch (const std::exception& e) {
        if (err) *err = e.what();
        return false;
    }
}

bool exportProjectToMidiFile(const melovio::state::Project& project,
                             const std::string& path,
                             std::string* err) {
    try {
        using namespace wauvio::midi::track::writer_detail;
        constexpr int kPpq = 480;
        const double bpm = std::clamp(project.bpm, 20.0, 400.0);
        const double ticks_per_sec = static_cast<double>(kPpq) * bpm / 60.0;

        std::vector<std::vector<std::uint8_t>> chunks;

        // Track 0: tempo & metadata
        {
            MidiTrackBuilder meta;
            meta.add_track_name(0u, project.name);
            const auto us_per_q = static_cast<std::uint32_t>(std::llround(60000000.0 / bpm));
            meta.add_tempo(0u, us_per_q);
            int den_log2 = 0;
            for (int d = project.time_sig_den; d > 1; d /= 2) ++den_log2;
            meta.add(0u, {0xFFu, 0x58u, 0x04u, static_cast<std::uint8_t>(std::clamp(project.time_sig_num, 1, 32)),
                          static_cast<std::uint8_t>(den_log2), 24u, 8u});
            chunks.push_back(meta.serialize());
        }

        const auto tickAt = [&](double seconds) {
            return static_cast<std::uint64_t>(std::max<long long>(0LL, std::llround(seconds * ticks_per_sec)));
        };
        int next_channel = 0;
        const auto freeChannel = [&] {   // 10 belongs to the drums
            const int slot = next_channel++ % 15;
            return slot < 9 ? slot : slot + 1;
        };
        const auto velocityOf = [](float v) { return std::clamp(static_cast<int>(std::lround(v * 127.0f)), 1, 127); };

        for (const auto& tr : project.tracks) {
            if (tr.type == melovio::state::TrackType::Midi && !tr.midi.notes.empty()) {
                const bool drums = playsDrums(tr.midi);
                const int ch = drums ? 9 : freeChannel();
                auto notes = tr.midi.notes;
                std::stable_sort(notes.begin(), notes.end(), [](const auto& a, const auto& b) { return a.start_sec < b.start_sec; });

                MidiTrackBuilder tb;
                tb.add_track_name(0u, tr.name);
                if (!drums) tb.add_program_change(0u, ch, midiProgramOf(tr.midi));
                NoteExpressionWriter moves(tb, ch);
                double widest = 0.0;
                for (const auto& n : notes) {
                    if (n.bend_curve.empty()) widest = std::max(widest, std::fabs(static_cast<double>(n.bend)));
                    for (const auto& p : n.bend_curve) widest = std::max(widest, std::fabs(p.second));
                }
                moves.set_bend_range(widest);
                for (const auto& n : notes) {
                    const auto on = tickAt(n.start_sec);
                    const auto off = std::max(on + 1u, tickAt(n.start_sec + n.duration_sec));
                    const auto within = [&](double sec) { return tickAt(n.start_sec + sec); };
                    const double level = n.level_curve.empty() ? 1.0 : n.level_curve.front().second;
                    moves.before_note(on, n.expression * level, n.pan, n.bend_curve.empty() ? n.bend : n.bend_curve.front().second, n.volume);
                    tb.add_note_on(on, ch, n.midi_note, velocityOf(n.velocity));
                    moves.bend_curve(n.bend_curve, n.duration_sec, within);
                    moves.level_curve(n.level_curve, n.expression, n.duration_sec, within);
                    tb.add_note_off(off, ch, std::clamp(n.midi_note, 0, 127));
                }
                chunks.push_back(tb.serialize());
            } else if (tr.type == melovio::state::TrackType::VocalSynth && !tr.vocal.notes.empty()) {
                const int ch = freeChannel();
                MidiTrackBuilder tb;
                tb.add_track_name(0u, tr.name);
                tb.add_program_change(0u, ch, 52);   // Choir Aahs
                for (const auto& n : tr.vocal.notes) {
                    const auto on = tickAt(n.start_sec);
                    if (!n.lyric.empty()) {
                        std::vector<std::uint8_t> lyric{0xFFu, 0x05u};
                        write_vlq(lyric, static_cast<std::uint32_t>(n.lyric.size()));
                        lyric.insert(lyric.end(), n.lyric.begin(), n.lyric.end());
                        tb.add(on, std::move(lyric));
                    }
                    tb.add_note_on(on, ch, n.midi_note, velocityOf(n.velocity));
                    tb.add_note_off(std::max(on + 1u, tickAt(n.start_sec + n.duration_sec)), ch, std::clamp(n.midi_note, 0, 127));
                }
                chunks.push_back(tb.serialize());
            }
        }

        write_file(path, 1u, static_cast<std::uint16_t>(chunks.size()),
                   static_cast<std::uint16_t>(kPpq), chunks);
        return true;
    } catch (const std::exception& e) {
        if (err) *err = e.what();
        return false;
    }
}

} // namespace melovio::engine
