#include "SoundDesignViews.hpp"

#include "../state/ProjectCommands.hpp"

#include <wauvio/compose.hpp>
#include <wauvio/ext.hpp>
#include <wauvio/ext/tools/instrument_catalog.hpp>
#include <wauvio/sfx.hpp>

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <type_traits>

namespace melovio::ui {

namespace {
std::string toLowerStr(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

struct InstEntry {
    const char* family;
    const char* name;
    std::function<wauvio::music::InstrumentPtr()> factory;
};

template <typename T>
wauvio::music::InstrumentPtr makeCatalogInstrument() {
    if constexpr (std::is_base_of_v<wauvio::music::Instrument, T>) {
        return std::make_shared<T>();
    } else if constexpr (std::is_base_of_v<wauvio::music::DrumKit, T>) {
        return std::make_shared<wauvio::compose::DrumKitInstrument>(std::make_shared<T>());
    } else {
        return nullptr;
    }
}

const std::vector<InstEntry>& instrumentRegistry() {
    static const std::vector<InstEntry> reg = [] {
        std::vector<InstEntry> v;
#define MELOVIO_REG_INST(fam, cls, base) \
        v.push_back(InstEntry{#fam, #cls, &makeCatalogInstrument<wauvio::instruments::cls>});
        WAUVIO_CLASS_CATALOG(MELOVIO_REG_INST)
#undef MELOVIO_REG_INST
        return v;
    }();
    return reg;
}
} // namespace

SoundDesignViews::SoundDesignViews(melovio::state::Project& project,
                                   melovio::state::UndoStack& undo_stack,
                                   melovio::engine::EngineBridge& engine,
                                   melovio::dsp::PeakCacheWorker& peak_worker)
    : project_(project)
    , undo_stack_(undo_stack)
    , engine_(engine)
    , peak_worker_(peak_worker) {}

void SoundDesignViews::bounceStereoToTimeline(const std::string& name,
                                              std::vector<float> left,
                                              std::vector<float> right,
                                              std::uint32_t sr,
                                              double start_sec) {
    auto asset = std::make_shared<melovio::state::AudioAsset>();
    asset->display_name = name;
    asset->sample_rate = sr;
    asset->left = std::move(left);
    asset->right = std::move(right);
    project_.registerAsset(asset);
    peak_worker_.requestPeaks(asset);

    std::uint64_t tr_id = 0u;
    for (const auto& t : project_.tracks) {
        if (t.type == melovio::state::TrackType::Audio) { tr_id = t.id; break; }
    }
    if (tr_id == 0u) {
        auto add_t = std::make_unique<melovio::state::AddTrackCommand>(
            project_, melovio::state::TrackType::Audio, "SFX / Audio");
        tr_id = add_t->createdTrackId();
        undo_stack_.pushAndExecute(std::move(add_t));
    }

    const double ph = (start_sec >= 0.0)
        ? start_sec
        : static_cast<double>(engine_.telemetry().playhead_samples.load(std::memory_order_relaxed)) /
              static_cast<double>(std::max<std::uint32_t>(1u, sr));
    melovio::state::Clip c;
    c.name = name;
    c.asset_id = asset->id;
    c.start_sec = ph;
    c.duration_sec = std::max(0.05, asset->durationSeconds());
    undo_stack_.pushAndExecute(std::make_unique<melovio::state::AddClipCommand>(project_, tr_id, std::move(c)));
}

bool SoundDesignViews::dropSfxToTimeline(const std::string& sfx_id, double start_sec) {
    const auto* preset = wauvio::sfx::find(sfx_id);
    if (!preset) return false;
    const std::uint32_t sr = engine_.telemetry().sample_rate.load(std::memory_order_relaxed);
    const double bpm = engine_.telemetry().bpm.load(std::memory_order_relaxed);
    auto fx = wauvio::sfx::make(*preset);
    fx.tempo(bpm).seed(static_cast<std::uint64_t>(std::max(1, sfx_seed_)));
    wauvio::sfx::RenderSettings rs;
    rs.sample_rate = static_cast<int>(sr);
    auto sb = fx.render(rs).to_stereo();
    bounceStereoToTimeline("SFX: " + preset->name, std::move(sb.L), std::move(sb.R), sr, start_sec);
    inst_status_ = "Placed SFX: " + preset->name;
    return true;
}

void SoundDesignViews::renderSfxDesigner() {
    if (!ImGui::Begin("SFX Designer Studio")) {
        ImGui::End();
        return;
    }

    const auto& cats = wauvio::sfx::all_categories();
    ImGui::SetNextItemWidth(170.0f);
    if (ImGui::BeginCombo("Category", wauvio::sfx::category_name(cats[static_cast<std::size_t>(sfx_cat_idx_)]))) {
        for (int i = 0; i < static_cast<int>(cats.size()); ++i) {
            if (ImGui::Selectable(wauvio::sfx::category_name(cats[static_cast<std::size_t>(i)]), i == sfx_cat_idx_)) {
                sfx_cat_idx_ = i;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(160.0f);
    ImGui::InputTextWithHint("##SfxSearch", "Search 369 presets...", sfx_search_, sizeof(sfx_search_));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80.0f);
    ImGui::DragInt("Seed", &sfx_seed_, 1.0f, 1, 999999);

    auto list = (sfx_search_[0] != '\0')
        ? wauvio::sfx::search(sfx_search_)
        : wauvio::sfx::presets_in(cats[static_cast<std::size_t>(sfx_cat_idx_)]);

    if (selected_sfx_id_.empty() && !list.empty()) {
        selected_sfx_id_ = list.front()->id;
    }

    ImGui::Separator();
    if (ImGui::BeginTable("##SfxSplit", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableNextColumn();
        ImGui::BeginChild("##SfxList", ImVec2(0.0f, 260.0f), true);
        for (std::size_t idx = 0u; idx < list.size(); ++idx) {
            const auto* p = list[idx];
            ImGui::PushID(static_cast<int>(idx));
            const bool sel = (p->id == selected_sfx_id_);
            if (ImGui::Selectable(p->name.c_str(), sel)) {
                selected_sfx_id_ = p->id;
                sfx_param_vals_.clear();
                for (const auto& ps : p->params) sfx_param_vals_[ps.name] = static_cast<float>(ps.def);
            }
            ImGui::PopID();
        }
        ImGui::EndChild();

        ImGui::TableNextColumn();
        if (const auto* preset = wauvio::sfx::find(selected_sfx_id_)) {
            ImGui::Text("%s", preset->name.c_str());
            ImGui::TextWrapped("%s", preset->description.c_str());
            ImGui::Separator();

            for (const auto& ps : preset->params) {
                if (!sfx_param_vals_.count(ps.name)) sfx_param_vals_[ps.name] = static_cast<float>(ps.def);
                float& val = sfx_param_vals_[ps.name];
                ImGui::SliderFloat(ps.name.c_str(), &val,
                                   static_cast<float>(ps.min),
                                   static_cast<float>(ps.max));
            }

            const std::uint32_t sr = engine_.telemetry().sample_rate.load(std::memory_order_relaxed);
            const double bpm = engine_.telemetry().bpm.load(std::memory_order_relaxed);

            auto renderSfx = [&]() -> wauvio::StereoBuffer {
                auto fx = wauvio::sfx::make(*preset);
                fx.tempo(bpm).seed(static_cast<std::uint64_t>(std::max(1, sfx_seed_)));
                for (const auto& [k, v] : sfx_param_vals_) fx.set(k, v);
                wauvio::sfx::RenderSettings rs;
                rs.sample_rate = static_cast<int>(sr);
                return fx.render(rs).to_stereo();
            };

            if (ImGui::Button("Audition SFX")) {
                try {
                    auto sb = renderSfx();
                    auto asset = std::make_shared<melovio::state::AudioAsset>();
                    asset->display_name = preset->name;
                    asset->sample_rate = sr;
                    asset->left = std::move(sb.L);
                    asset->right = std::move(sb.R);
                    engine_.playPreviewAsset(asset);
                    sfx_status_ = "Auditioning " + preset->name;
                } catch (const std::exception& e) {
                    sfx_status_ = std::string("SFX render failed: ") + e.what();
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Bounce to Timeline")) {
                try {
                    auto sb = renderSfx();
                    bounceStereoToTimeline("SFX: " + preset->name, std::move(sb.L), std::move(sb.R), sr);
                    sfx_status_ = "Bounced " + preset->name + " to timeline";
                } catch (const std::exception& e) {
                    sfx_status_ = std::string("SFX bounce failed: ") + e.what();
                }
            }
            if (!sfx_status_.empty()) ImGui::TextDisabled("%s", sfx_status_.c_str());
        }
        ImGui::EndTable();
    }

    ImGui::End();
}

void SoundDesignViews::renderComposerStudio() {
    if (!ImGui::Begin("Procedural Composer & Genre Studio")) {
        ImGui::End();
        return;
    }

    static constexpr const char* kRoots[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    static constexpr const char* kScales[4] = {"Major", "Natural Minor", "Dorian", "Mixolydian"};
    static constexpr const char* kMoods[8] = {"Bright", "Melancholic", "Epic", "Chill", "Energetic", "Jazzy", "Ambient", "Retro"};

    ImGui::Combo("Key Root", &comp_root_, kRoots, 12);
    ImGui::Combo("Scale", &comp_scale_, kScales, 4);
    ImGui::Combo("Mood", &comp_mood_, kMoods, 8);
    ImGui::SliderInt("Bars", &comp_bars_, 4, 32);

    const auto& genres = wauvio::music::genre::all();
    const char* cur_genre = (comp_genre_idx_ == 0)
        ? "(None)"
        : genres[static_cast<std::size_t>(comp_genre_idx_ - 1)]->name.c_str();
    if (ImGui::BeginCombo("Genre Style (96 presets)", cur_genre)) {
        if (ImGui::Selectable("(None)", comp_genre_idx_ == 0)) comp_genre_idx_ = 0;
        for (int i = 0; i < static_cast<int>(genres.size()); ++i) {
            if (ImGui::Selectable(genres[static_cast<std::size_t>(i)]->name.c_str(),
                                  comp_genre_idx_ == i + 1)) {
                comp_genre_idx_ = i + 1;
            }
        }
        ImGui::EndCombo();
    }

    if (ImGui::Button("Compose & Bounce to Timeline")) {
        using namespace wauvio::compose;
        ComposeConfig cfg;
        cfg.key.root = static_cast<PitchClass>(comp_root_);
        cfg.key.scale = (comp_scale_ == 0) ? ScaleType::Major
                      : (comp_scale_ == 1) ? ScaleType::NaturalMinor
                      : (comp_scale_ == 2) ? ScaleType::Dorian : ScaleType::Mixolydian;
        cfg.mood = static_cast<Mood>(comp_mood_);
        cfg.bpm = engine_.telemetry().bpm.load(std::memory_order_relaxed);
        cfg.quick_bars = comp_bars_;
        if (comp_genre_idx_ > 0) {
            cfg.genre = genres[static_cast<std::size_t>(comp_genre_idx_ - 1)]->name;
        }

        try {
            Composer composer(cfg);
            ComposedSong song = composer.compose();
            const std::uint32_t sr = engine_.telemetry().sample_rate.load(std::memory_order_relaxed);
            wauvio::RenderOptions ro;
            ro.sample_rate = static_cast<int>(sr);
            wauvio::StereoBuffer sb = song.render(static_cast<int>(sr), ro);
            bounceStereoToTimeline(std::string("Composed (") + kMoods[comp_mood_] + ")",
                                   std::move(sb.L), std::move(sb.R), sr);
            comp_status_ = "Composed " + std::to_string(comp_bars_) + " bars (" + kMoods[comp_mood_] + ")";
        } catch (const std::exception& e) {
            comp_status_ = std::string("Compose failed: ") + e.what();
        }
    }

    if (!comp_status_.empty()) ImGui::TextDisabled("%s", comp_status_.c_str());
    ImGui::End();
}

bool SoundDesignViews::loadSoundFont(const std::string& path) {
    try {
        loaded_sf2_ = std::make_shared<wauvio::sf2::SoundFont>(path);
        sf2_path_ = path;
        inst_status_ = "Loaded SF2 (" + std::to_string(loaded_sf2_->list_presets().size()) + " presets)";
        return true;
    } catch (const std::exception& e) {
        inst_status_ = std::string("SF2 load failed: ") + e.what();
        return false;
    }
}

SoundDesignActions SoundDesignViews::renderInstrumentBrowser() {
    SoundDesignActions actions{};
    if (!ImGui::Begin("Browser (Instruments & SFX)")) {
        ImGui::End();
        return actions;
    }

    const std::uint32_t sr = engine_.telemetry().sample_rate.load(std::memory_order_relaxed);
    const double bpm = engine_.telemetry().bpm.load(std::memory_order_relaxed);

    if (ImGui::BeginTabBar("##SidebarBrowserTabs")) {
        // ==================== TAB 1: INSTRUMENTS & SF2 ====================
        if (ImGui::BeginTabItem("Instruments")) {
            if (ImGui::Button("Load .sf2 SoundFont...")) {
                actions.request_load_sf2 = true;
            }
            if (loaded_sf2_) {
                ImGui::TextDisabled("SF2: %s", sf2_path_.c_str());
                if (ImGui::CollapsingHeader("SoundFont Presets")) {
                    const auto presets = loaded_sf2_->list_presets();
                    for (std::size_t i = 0u; i < std::min<std::size_t>(presets.size(), 64u); ++i) {
                        const auto& pr = presets[i];
                        ImGui::PushID(static_cast<int>(i));
                        if (ImGui::Selectable(pr.name.c_str())) {
                            try {
                                auto inst = loaded_sf2_->create_instrument(pr.bank, 0, pr.program);
                                if (inst) {
                                    wauvio::music::Note n(60, 0.8);
                                    auto sb = inst->render_note(n, static_cast<int>(sr));
                                    auto asset = std::make_shared<melovio::state::AudioAsset>();
                                    asset->display_name = pr.name;
                                    asset->sample_rate = sr;
                                    asset->left = std::move(sb.L);
                                    asset->right = std::move(sb.R);
                                    engine_.playPreviewAsset(asset);
                                    inst_status_ = "Auditioned SF2: " + pr.name;
                                }
                            } catch (const std::exception& e) {
                                inst_status_ = std::string("SF2 audition failed: ") + e.what();
                            }
                        }
                        ImGui::PopID();
                    }
                }
            }

            ImGui::Separator();
            static constexpr const char* kFamilies[11] = {
                "All", "keyboards", "strings", "guitars", "brass", "woodwinds",
                "percussion", "synthesized", "vocals", "world", "experimental"
            };
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::Combo("##FamFilter", &inst_family_idx_, kFamilies, 11);
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::InputTextWithHint("##InstSearch", "Search 442 instruments...", inst_search_, sizeof(inst_search_));
            ImGui::TextDisabled("Click: Audition | Drag or + : Add MIDI Track");

            const std::string q = toLowerStr(inst_search_);
            const std::string fam_filter = (inst_family_idx_ > 0) ? kFamilies[inst_family_idx_] : "";
            const auto& reg = instrumentRegistry();

            ImGui::BeginChild("##InstList", ImVec2(0.0f, -24.0f), true);
            int idx = 0;
            for (const auto& entry : reg) {
                if (!fam_filter.empty() && fam_filter != entry.family) continue;
                if (!q.empty()) {
                    const std::string n_low = toLowerStr(entry.name);
                    const std::string f_low = toLowerStr(entry.family);
                    if (n_low.find(q) == std::string::npos && f_low.find(q) == std::string::npos) continue;
                }
                ImGui::PushID(idx++);
                if (ImGui::SmallButton("+")) {
                    auto cmd = std::make_unique<melovio::state::AddTrackCommand>(
                        project_, melovio::state::TrackType::Midi, entry.name);
                    const std::uint64_t new_id = cmd->createdTrackId();
                    undo_stack_.pushAndExecute(std::move(cmd));
                    if (auto* nt = project_.findTrack(new_id)) {
                        nt->midi.instrument_name = entry.name;
                        ++nt->midi.content_version;
                        project_.markDirty();
                    }
                    actions.created_midi_track_id = new_id;
                    inst_status_ = std::string("Created MIDI track: ") + entry.name;
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Add MIDI track with %s and open Piano Roll", entry.name);
                ImGui::SameLine();

                char label[128];
                std::snprintf(label, sizeof(label), "%s  [%s]", entry.name, entry.family);
                if (ImGui::Selectable(label, false, ImGuiSelectableFlags_AllowDoubleClick)) {
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                        auto cmd = std::make_unique<melovio::state::AddTrackCommand>(
                            project_, melovio::state::TrackType::Midi, entry.name);
                        const std::uint64_t new_id = cmd->createdTrackId();
                        undo_stack_.pushAndExecute(std::move(cmd));
                        if (auto* nt = project_.findTrack(new_id)) {
                            nt->midi.instrument_name = entry.name;
                            ++nt->midi.content_version;
                            project_.markDirty();
                        }
                        actions.created_midi_track_id = new_id;
                        inst_status_ = std::string("Created MIDI track: ") + entry.name;
                    } else {
                        auto inst = entry.factory();
                        if (inst) {
                            const int note_num = (std::string(entry.family) == "percussion") ? 36 : 60;
                            auto sb = inst->play(wauvio::music::Note(note_num, 0.85), static_cast<int>(sr)).audio;
                            auto asset = std::make_shared<melovio::state::AudioAsset>();
                            asset->display_name = entry.name;
                            asset->sample_rate = sr;
                            asset->left = std::move(sb.L);
                            asset->right = std::move(sb.R);
                            engine_.playPreviewAsset(asset);
                            inst_status_ = std::string("Auditioned ") + entry.name;
                        }
                    }
                }
                if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
                    ImGui::SetDragDropPayload("MELOVIO_INST", entry.name, std::strlen(entry.name) + 1u);
                    ImGui::Text("Drop onto Timeline / Piano Roll: %s", entry.name);
                    ImGui::EndDragDropSource();
                }
                ImGui::PopID();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        // ==================== TAB 2: SFX (369 PRESETS) ====================
        if (ImGui::BeginTabItem("SFX")) {
            const auto& cats = wauvio::sfx::all_categories();
            ImGui::SetNextItemWidth(-1.0f);
            const char* cur_cat = (sb_sfx_cat_idx_ == 0)
                ? "All Categories"
                : wauvio::sfx::category_name(cats[static_cast<std::size_t>(sb_sfx_cat_idx_ - 1)]);
            if (ImGui::BeginCombo("##SbSfxCat", cur_cat)) {
                if (ImGui::Selectable("All Categories", sb_sfx_cat_idx_ == 0)) sb_sfx_cat_idx_ = 0;
                for (int i = 0; i < static_cast<int>(cats.size()); ++i) {
                    if (ImGui::Selectable(wauvio::sfx::category_name(cats[static_cast<std::size_t>(i)]),
                                          sb_sfx_cat_idx_ == i + 1)) {
                        sb_sfx_cat_idx_ = i + 1;
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::InputTextWithHint("##SbSfxSearch", "Search 369 SFX presets...", sb_sfx_search_, sizeof(sb_sfx_search_));
            ImGui::TextDisabled("Click: Audition | Drag or + : Drop to Timeline/Roll");

            std::vector<const wauvio::sfx::Preset*> list;
            if (sb_sfx_search_[0] != '\0') {
                list = wauvio::sfx::search(sb_sfx_search_);
            } else if (sb_sfx_cat_idx_ > 0) {
                list = wauvio::sfx::presets_in(cats[static_cast<std::size_t>(sb_sfx_cat_idx_ - 1)]);
            } else {
                const auto& all = wauvio::sfx::all_presets();
                list.reserve(all.size());
                for (const auto& p : all) list.push_back(&p);
            }

            ImGui::BeginChild("##SbSfxList", ImVec2(0.0f, -24.0f), true);
            int sidx = 0;
            for (const auto* p : list) {
                ImGui::PushID(sidx++);
                if (ImGui::SmallButton("+")) {
                    dropSfxToTimeline(p->id, -1.0);
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Place SFX '%s' at playhead", p->name.c_str());
                ImGui::SameLine();

                char label[160];
                std::snprintf(label, sizeof(label), "%s  [%s]",
                              p->name.c_str(), wauvio::sfx::category_name(p->category));
                if (ImGui::Selectable(label, false, ImGuiSelectableFlags_AllowDoubleClick)) {
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                        dropSfxToTimeline(p->id, -1.0);
                    } else {
                        auto fx = wauvio::sfx::make(*p);
                        fx.tempo(bpm).seed(static_cast<std::uint64_t>(std::max(1, sfx_seed_)));
                        wauvio::sfx::RenderSettings rs;
                        rs.sample_rate = static_cast<int>(sr);
                        auto sb = fx.render(rs).to_stereo();
                        auto asset = std::make_shared<melovio::state::AudioAsset>();
                        asset->display_name = p->name;
                        asset->sample_rate = sr;
                        asset->left = std::move(sb.L);
                        asset->right = std::move(sb.R);
                        engine_.playPreviewAsset(asset);
                        inst_status_ = "Auditioned SFX: " + p->name;
                    }
                }
                if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
                    ImGui::SetDragDropPayload("MELOVIO_SFX", p->id.c_str(), p->id.size() + 1u);
                    ImGui::Text("Drop SFX onto Timeline / Piano Roll: %s", p->name.c_str());
                    ImGui::EndDragDropSource();
                }
                ImGui::PopID();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    if (!inst_status_.empty()) ImGui::TextDisabled("%s", inst_status_.c_str());
    ImGui::End();
    return actions;
}

} // namespace melovio::ui
