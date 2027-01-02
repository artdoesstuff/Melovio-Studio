#include "MasterViews.hpp"

#include "SpectralEditorView.hpp"
#include "Widgets.hpp"

#include "../dsp/SampleUtils.hpp"
#include "../engine/AudioImporter.hpp"
#include "../engine/OfflineExporter.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace melovio::ui {

using melovio::state::AudioAsset;
using melovio::state::MasterData;

namespace {

constexpr const char* kMeasure = "Measuring the song";
constexpr const char* kMasterClip = "Mastering the clip";
constexpr const char* kAnalyse = "Analysing";
constexpr const char* kCheck = "Looking for a watermark";

wauvio::StereoBuffer toBuffer(const AudioAsset& a) {
    wauvio::StereoBuffer b;
    b.L = a.left;
    b.R = a.right.size() == a.left.size() ? a.right : a.left;
    b.provenance = a.provenance;
    b.sub_flags = a.sub_flags;
    b.watermarked = a.watermarked;
    b.singers = a.singers;
    return b;
}

std::shared_ptr<AudioAsset> openAudio(const std::string& path, int sample_rate) {
    auto r = melovio::engine::importAudioFile(path, static_cast<std::uint32_t>(sample_rate));
    if (!r.ok()) throw std::runtime_error(r.error);
    return r.asset;
}

melovio::engine::ExportOptions songOptions(int sample_rate) {
    melovio::engine::ExportOptions o;
    o.sample_rate = static_cast<std::uint32_t>(sample_rate);
    return o;
}

void row(const char* name, const char* help, const char* format, double value) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", name);
    hint(help);
    ImGui::TableNextColumn();
    ImGui::Text(format, value);
}

} // namespace

// ---------------------------------------------------------------- Mastering

void MasterViews::renderMastering() {
    if (!ImGui::Begin("Mastering")) {
        ImGui::End();
        return;
    }
    auto& m = project_.mastering;
    const auto step = [&](const MasterData& before, const MasterData& after, const char* what) {
        studio_.undo.pushAndExecute(std::make_unique<melovio::state::ModifyMasteringCommand>(project_, before, after, what));
    };

    {
        auto now = m;
        if (ImGui::Checkbox("Master the export", &now.enabled)) step(m, now, "Mastering");
        hint("Exports then go through this mastering stage. Playback stays the plain mix; Listen lets you hear the master.");
    }

    static constexpr std::array<const char*, 6> kPresets{"Clean", "Warm", "Club", "Loud", "Gentle", "Lo-fi"};
    ImGui::PushItemWidth(-ImGui::GetFontSize() * 8.0f);
    int preset = std::clamp(m.preset, 0, 5);
    if (combo("Preset", preset, kPresets)) {
        const auto p = wauvio::fx::MasterSettings::for_preset(static_cast<wauvio::fx::MasterPreset>(preset));
        step(m, {m.enabled, preset, p.target_lufs, p.ceiling_dbtp, p.glue, p.saturation, p.width, p.tilt_db, p.bass_mono}, "Mastering Preset");
    }

    const auto slider = [&](const char* label, double MasterData::*field, float lo, float hi, const char* format, const char* help) {
        float v = static_cast<float>(m.*field);
        const bool changed = melovio::ui::sliderFloat(label, &v, lo, hi, format, ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemActivated()) held_ = m;
        if (changed) {
            m.*field = v;
            project_.markDirty();
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) step(held_, m, label);
        hint(help);
    };
    slider("Loudness", &MasterData::target_lufs, -24.0f, -6.0f, "%.1f LUFS", "How loud the finished song is on average. Streaming services play songs at about -14.");
    slider("Ceiling", &MasterData::ceiling_dbtp, -3.0f, -0.1f, "%.1f dBTP", "No peak goes above this.");
    slider("Glue", &MasterData::glue, 0.0f, 2.0f, "%.2f", "How much the compressor holds the mix together. 1 is the amount of the preset.");
    slider("Saturation", &MasterData::saturation, 0.0f, 2.0f, "%.2f", "Warmth. 1 is the amount of the preset.");
    slider("Width", &MasterData::width, 0.0f, 2.0f, "%.2f", "Below 1 is narrower, above 1 is wider.");
    slider("Tilt", &MasterData::tilt_db, -6.0f, 6.0f, "%+.1f dB", "To the right is brighter, to the left is darker.");
    ImGui::PopItemWidth();
    {
        auto now = m;
        if (ImGui::Checkbox("Keep the bass in the middle", &now.bass_mono)) step(m, now, "Bass in the Middle");
    }

    ImGui::Separator();
    const int sr = std::max(8000, studio_.sampleRate());
    const auto settings = melovio::engine::masterSettings(m);
    const bool busy = studio_.jobs.busy(kMeasure) || studio_.jobs.busy(kMasterClip);
    ImGui::BeginDisabled(busy);
    const auto masterSong = [&](bool listen) {
        studio_.work(kMeasure, [this, sr, settings, listen, song = project_]() -> melovio::app::Jobs::Then {
            auto mix = melovio::engine::OfflineExporter::mixDown(song, songOptions(sr));
            const auto report = wauvio::fx::master(mix, sr, settings);
            auto done = melovio::app::Studio::asset(std::move(mix), sr, "Master");
            return [this, report, done, listen] {
                report_ = report;
                report_name_ = "The song";
                if (listen) studio_.listen(done);
            };
        });
    };
    if (primaryButton("Listen to the master")) masterSong(true);
    hint("Mixes and masters the whole song, then plays it.");
    flow("Measure");
    if (ImGui::Button("Measure")) masterSong(false);
    hint("Mixes and masters the whole song and shows what it did, without playing it.");

    std::uint64_t clip_id = 0u, track_id = 0u;
    const auto asset = clipOnShow(project_, &clip_id);
    const auto* clip = project_.findClip(project_.selected_clip_id, &track_id);
    const auto* track = project_.findTrack(track_id);
    const bool can = asset && clip && clip->id == clip_id && track && track->type == melovio::state::TrackType::Audio;
    flow("Master the clip");
    ImGui::BeginDisabled(!can);
    if (ImGui::Button("Master the clip")) {
        studio_.work(kMasterClip, [this, asset, settings, clip_id]() -> melovio::app::Jobs::Then {
            auto audio = toBuffer(*asset);
            const int rate = static_cast<int>(asset->sample_rate);
            const auto report = wauvio::fx::master(audio, rate, settings);
            auto done = melovio::app::Studio::asset(std::move(audio), rate, asset->display_name);
            return [this, report, done, clip_id, from = asset->id] {
                std::uint64_t on = 0u;
                const auto* c = project_.findClip(clip_id, &on);
                if (!c || c->asset_id != from) return;   // changed in the meantime
                project_.registerAsset(done);
                studio_.peaks.requestPeaks(done);
                auto after = *c;
                after.asset_id = done->id;
                studio_.undo.pushAndExecute(std::make_unique<melovio::state::ModifyClipCommand>(project_, on, on, *c, after, "Master Clip"));
                report_ = report;
                report_name_ = done->display_name;
            };
        });
    }
    ImGui::EndDisabled();
    hint(can ? "Masters only the selected audio clip, in place." : "Select a clip of an audio track first.");
    ImGui::EndDisabled();
    if (busy) ImGui::TextDisabled("Working...");

    if (!report_name_.empty()) {
        ImGui::Spacing();
        ImGui::TextUnformatted(report_name_.c_str());
        if (ImGui::BeginTable("##report", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupColumn("");
            ImGui::TableSetupColumn("Before");
            ImGui::TableSetupColumn("After");
            ImGui::TableHeadersRow();
            const auto pair = [](const char* name, const char* format, double before, double after) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextDisabled("%s", name);
                ImGui::TableNextColumn();
                ImGui::Text(format, before);
                ImGui::TableNextColumn();
                ImGui::Text(format, after);
            };
            pair("Loudness", "%.1f LUFS", report_.before.integrated_lufs, report_.after.integrated_lufs);
            pair("Loudness range", "%.1f LU", report_.before.loudness_range_lu, report_.after.loudness_range_lu);
            pair("True peak", "%.1f dBTP", report_.before.true_peak_db, report_.after.true_peak_db);
            ImGui::EndTable();
        }
        if (report_.limiter_reduction_db > 8.0)
            ImGui::TextColored(kWarn, "The limiter works hard (%.0f dB). A lower loudness would sound clearer.", report_.limiter_reduction_db);
        if (!report_.target_reached)
            ImGui::TextColored(kWarn, "The loudness could not be reached.");
    }
    ImGui::End();
}

// ---------------------------------------------------------------- Analysis

void MasterViews::analyse(std::string name, std::function<std::shared_ptr<AudioAsset>()> audio) {
    studio_.work(kAnalyse, [this, name = std::move(name), audio = std::move(audio)]() -> melovio::app::Jobs::Then {
        const auto a = audio();
        if (!a || a->numFrames() < 256u) throw std::runtime_error("There is no audio to analyse.");
        const auto b = toBuffer(*a);
        const int sr = static_cast<int>(a->sample_rate);
        auto r = std::make_shared<Analysis>();
        r->name = name;
        r->level = wauvio::analyze::measure_audio(b, sr);
        r->tempo = wauvio::analyze::detect_tempo(b, sr);
        r->key = wauvio::analyze::detect_key(b, sr);
        r->chords = wauvio::analyze::detect_chords(b, sr);
        return [this, r] { analysis_ = r; };
    });
}

void MasterViews::renderAnalysis() {
    if (!ImGui::Begin("Analysis")) {
        ImGui::End();
        return;
    }
    ImGui::TextWrapped("Measures audio and listens for its tempo, key and chords.");
    ImGui::BeginDisabled(studio_.jobs.busy(kAnalyse));
    const auto asset = clipOnShow(project_);
    ImGui::BeginDisabled(!asset);
    if (primaryButton("The clip")) analyse(asset->display_name, [asset] { return asset; });
    ImGui::EndDisabled();
    hint(asset ? asset->display_name.c_str() : "The project has no clips yet.");
    flow("The song");
    const int sr = std::max(8000, studio_.sampleRate());
    if (ImGui::Button("The song"))
        analyse("The song", [sr, song = project_] {
            return melovio::app::Studio::asset(melovio::engine::OfflineExporter::mixDown(song, songOptions(sr)), sr, "Song");
        });
    flow("A file...");
    if (ImGui::Button("A file..."))
        studio_.dialogs.open(melovio::app::files::audio, [this, sr](const std::string& path) {
            analyse(fileName(path), [path, sr] { return openAudio(path, sr); });
        });
    ImGui::EndDisabled();
    if (studio_.jobs.busy(kAnalyse)) ImGui::TextDisabled("Listening...");

    if (const auto shown = analysis_) {
        const auto& r = *shown;
        ImGui::SeparatorText(r.name.c_str());
        if (ImGui::BeginTable("##music", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextDisabled("Tempo");
            ImGui::TableNextColumn();
            if (r.tempo.bpm > 0.0) {
                ImGui::Text("%.1f BPM", r.tempo.bpm);
                hint(("Certainty: " + std::to_string(static_cast<int>(std::lround(r.tempo.confidence * 100.0))) + " %. Half or double of it can be right too.").c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("Use")) {
                    melovio::state::SongEdit edit(project_);
                    melovio::state::setTempo(project_, std::round(r.tempo.bpm * 10.0) / 10.0);
                    edit.commit(studio_.undo, "Change Tempo");
                }
                hint("Sets the tempo of the project.");
            } else ImGui::TextUnformatted("none found");
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextDisabled("Key");
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(r.key.label.c_str());
            hint(("Or its relative, " + r.key.relative_label + ".").c_str());
            row("Beats", "", "%.0f", static_cast<double>(r.tempo.beats_sec.size()));
            row("Hits", "Places where a note or a drum starts.", "%.0f", static_cast<double>(r.tempo.onsets.size()));
            row("Length", "", "%.1f s", r.level.duration_sec);
            row("Loudness", "The average over the whole length.", "%.1f LUFS", r.level.integrated_lufs);
            row("Loudest 3 s", "", "%.1f LUFS", r.level.short_term_max_lufs);
            row("Loudness range", "How far the quiet and the loud parts are apart.", "%.1f LU", r.level.loudness_range_lu);
            row("True peak", "Above 0 it distorts on some players.", "%.1f dBTP", r.level.true_peak_db);
            row("Crest", "Peaks above the average level: small numbers sound dense, large ones punchy.", "%.1f dB", r.level.crest_factor_db);
            row("Phase", "+1 is mono, 0 is very wide. Below 0, parts of the sound vanish on a mono speaker.", "%+.2f", r.level.phase_correlation);
            row("Clipped samples", "", "%.0f", static_cast<double>(r.level.clip_count));
            ImGui::EndTable();
        }
        ImGui::SeparatorText("Chords");
        ImGui::SameLine();
        if (ImGui::SmallButton("Copy")) {
            std::string text;
            for (const auto& c : r.chords) if (c.label != "N") text += (text.empty() ? "" : " ") + c.label;
            ImGui::SetClipboardText(text.c_str());
        }
        if (ImGui::BeginChild("##chords", ImVec2(0.0f, 0.0f))) {
            ImGuiListClipper clip;
            clip.Begin(static_cast<int>(r.chords.size()));
            while (clip.Step())
                for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                    const auto& c = r.chords[static_cast<std::size_t>(i)];
                    ImGui::Text("%d:%04.1f", static_cast<int>(c.start_sec) / 60, std::fmod(c.start_sec, 60.0));
                    ImGui::SameLine(ImGui::GetFontSize() * 5.0f);
                    ImGui::TextUnformatted(c.label == "N" ? "-" : c.label.c_str());
                }
        }
        ImGui::EndChild();
    }
    ImGui::End();
}

// ---------------------------------------------------------------- Watermark

namespace {

wauvio::watermark::VerifyResult verifyFile(const std::string& path, const wauvio::watermark::VerifyConfig& cfg) {
    std::string end = std::filesystem::path(path).extension().string();
    for (char& c : end) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (end == ".wav" || end == ".wave") {
        auto r = wauvio::watermark::verify_wav_file(path, cfg);
        if (r.detected) return r;
    }
    const auto a = openAudio(path, 48000);
    std::vector<float> pcm(a->numFrames() * 2u);
    for (std::size_t i = 0u; i < a->numFrames(); ++i) {
        pcm[i * 2u] = a->left[i];
        pcm[i * 2u + 1u] = i < a->right.size() ? a->right[i] : a->left[i];
    }
    return wauvio::watermark::verify(pcm.data(), a->numFrames(), a->sample_rate, 2u, cfg);
}

} // namespace

void MasterViews::checkMark(const std::string& path) {
    wauvio::watermark::VerifyConfig cfg;
    cfg.known = known_;
    cfg.speed_search = static_cast<wauvio::watermark::SpeedSearch>(search_);
    studio_.work(kCheck, [this, path, cfg]() -> melovio::app::Jobs::Then {
        // The original speed is the usual case and quick to check.
        auto quick = cfg;
        quick.speed_search = wauvio::watermark::SpeedSearch::Off;
        auto r = verifyFile(path, quick);
        if (!r.detected && cfg.speed_search != wauvio::watermark::SpeedSearch::Off) r = verifyFile(path, cfg);
        return [this, path, r = std::move(r)]() mutable {
            mark_ = std::make_unique<wauvio::watermark::VerifyResult>(std::move(r));
            mark_file_ = fileName(path);
        };
    });
}

void MasterViews::addOriginal(const std::string& path) {
    studio_.work(kCheck, [this, path]() -> melovio::app::Jobs::Then {
        const auto r = verifyFile(path, [] { wauvio::watermark::VerifyConfig c; c.always_run_dsp = true; return c; }());
        if (r.marks.empty()) throw std::runtime_error("No readable watermark in " + fileName(path) + ".");
        return [this, path, marks = r.marks] {
            known_.insert(known_.end(), marks.begin(), marks.end());
            known_names_.push_back(fileName(path));
        };
    });
}

void MasterViews::renderWatermark() {
    if (!ImGui::Begin("Watermark")) {
        ImGui::End();
        return;
    }
    ImGui::TextWrapped("Audio made with Wauvio carries a hidden mark. Here you can look for it in a file. The file stays on this computer.");
    static constexpr std::array<const char*, 3> kSearch{"Original speed only", "Also other speeds and pitches", "Deep search (slow)"};
    ImGui::SetNextItemWidth(-1.0f);
    combo("##search", search_, kSearch);
    hint("When a song was sped up, slowed down or pitched, the mark is found by trying other speeds. That takes a few seconds; the deep search takes longer.");

    const bool busy = studio_.jobs.busy(kCheck);
    ImGui::BeginDisabled(busy);
    if (primaryButton("Check a file...")) studio_.dialogs.open(melovio::app::files::audio, [this](const std::string& p) { checkMark(p); });
    flow("Add an original...");
    if (ImGui::Button("Add an original...")) studio_.dialogs.open(melovio::app::files::audio, [this](const std::string& p) { addOriginal(p); });
    hint("If you have the original of a song, add it here. A damaged copy of it can then be recognised even when its mark can't be read any more.");
    ImGui::EndDisabled();
    if (busy) ImGui::TextDisabled("Looking...");
    if (!known_names_.empty()) {
        std::string names;
        for (const auto& n : known_names_) names += (names.empty() ? "" : ", ") + n;
        ImGui::TextWrapped("Originals: %s", names.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear")) { known_.clear(); known_names_.clear(); }
    }

    if (mark_) {
        const auto& r = *mark_;
        ImGui::SeparatorText(mark_file_.c_str());
        if (!r.detected) {
            ImGui::TextColored(kWarn, "No Wauvio watermark found.");
        } else {
            ImGui::TextColored(kGood, "Made with Wauvio.");
            if (ImGui::BeginTable("##mark", 2, ImGuiTableFlags_SizingStretchProp)) {
                const auto line = [](const char* name, const std::string& value) {
                    if (value.empty()) return;
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextDisabled("%s", name);
                    ImGui::TableNextColumn();
                    ImGui::TextWrapped("%s", value.c_str());
                };
                if (r.payload_valid) {
                    line("Version", std::to_string(r.engine_version >> 10) + "." + std::to_string((r.engine_version >> 4) & 63) + "." + std::to_string(r.engine_version & 15));
                    line("Made as", r.origin_label());
                    line("Parts", r.sub_label());
                    line("Singers", r.singers_label());
                    if (r.creator_track_id != 0u) line("ID", std::to_string(r.creator_track_id));
                }
                line("Found in", r.dsp_detected ? (r.metadata_present ? "the sound and the file's header" : "the sound") : "the file's header");
                char text[48];
                if (r.dsp_detected) {
                    std::snprintf(text, sizeof(text), "%.1f sigma", r.confidence_sigma);
                    line("Strength", text);
                }
                if (std::fabs(r.speed - 1.0f) > 0.002f || std::fabs(r.pitch - 1.0f) > 0.002f) {
                    std::snprintf(text, sizeof(text), "speed x%.3f, pitch x%.3f", r.speed, r.pitch);
                    line("Changed", text);
                }
                ImGui::EndTable();
            }
            if (!r.payload_valid) ImGui::TextWrapped("The mark is there, but what it says can't be read any more.");
            if (r.marks.size() > 1u) ImGui::TextWrapped("It carries %d marks: parts of it were exported before.", static_cast<int>(r.marks.size()));
            if (r.id_ambiguous) ImGui::TextWrapped("Two of the originals fit equally well, so neither is named.");
        }
    }
    ImGui::End();
}

} // namespace melovio::ui
