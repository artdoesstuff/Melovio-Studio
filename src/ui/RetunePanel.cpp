#include "RetunePanel.hpp"

#include "../engine/AudioImporter.hpp"
#include "Widgets.hpp"

#include <array>
#include <cstdio>
#include <random>
#include <utility>

namespace melovio::ui {

namespace retune = wauvio::retune;

namespace {
struct TraitInfo {
    float retune::VoiceTraits::*field;
    const char* name;
    float lo;
    const char* low;
    const char* high;
};
constexpr std::array<TraitInfo, 12> kTraits = {{
    {&retune::VoiceTraits::pitch_register, "Register", -1.0f, "deep bass", "high soprano"},
    {&retune::VoiceTraits::tract_length, "Size", -1.0f, "small and bright", "large and deep"},
    {&retune::VoiceTraits::age, "Age", 0.0f, "young", "mature"},
    {&retune::VoiceTraits::weight, "Weight", 0.0f, "light", "powerful"},
    {&retune::VoiceTraits::brightness, "Brightness", 0.0f, "mellow", "crystalline"},
    {&retune::VoiceTraits::breathiness, "Breath", 0.0f, "clean", "whispery"},
    {&retune::VoiceTraits::resonance, "Resonance", 0.0f, "soft", "ringing"},
    {&retune::VoiceTraits::nasality, "Nasality", 0.0f, "open", "nasal"},
    {&retune::VoiceTraits::clarity, "Clarity", 0.0f, "rounded vowels", "crisp vowels"},
    {&retune::VoiceTraits::vibrato, "Vibrato", 0.0f, "straight", "wide"},
    {&retune::VoiceTraits::expressiveness, "Expression", 0.0f, "steady", "emotive"},
    {&retune::VoiceTraits::synthetic, "Synthetic", 0.0f, "human", "vocal synth"},
}};
constexpr std::array<const char*, 10> kArchetypes = {
    "Neutral", "Bright soprano", "Soft alto", "Warm mezzo", "Crisp tenor",
    "Deep baritone", "Youthful high", "Airy whisper", "Power belter", "Classic synth"};
constexpr std::array<const char*, 3> kBlendParts = {"Everything", "Only the sound", "Only the singing style"};
} // namespace

/// Reads the sliders off the voice whenever something else has changed it.
void RetunePanel::follow(const melovio::format::MvcVoice& voice) {
    const Profile p = melovio::format::resolveMvcToProfile(voice);
    std::string key = wauvio::vocal::v3::profile_to_text(p);
    if (key == known_) return;
    known_ = std::move(key);
    ++edits_;
    base_ = p;
    traits_ = target_ = retune::estimate_traits(p);
    audit_ = retune::audit_profile(p);
}

void RetunePanel::take(melovio::format::MvcVoice& voice, const Profile& p, bool new_voice) {
    auto made = retune::to_mvc(p, nullptr, voice.author, voice.tags);
    if (!new_voice) {
        made.id = voice.id;
        made.display_name = voice.display_name;
        made.notes = voice.notes;
        made.post = voice.post;
    }
    voice = std::move(made);
}

void RetunePanel::run(const char* what, std::function<Profile(std::string&)> work, bool new_voice) {
    studio_.work(what, [this, work = std::move(work), new_voice, edits = edits_]() -> melovio::app::Jobs::Then {
        std::string remark;
        Profile p = work(remark);
        return [this, p = std::move(p), remark, new_voice, edits] {
            if (edits != edits_) { studio_.complain("The voice was changed meanwhile, so that result was not used."); return; }
            result_ = p;
            ready_is_new_ = new_voice;
            ready_ = true;
            if (!remark.empty()) { remark_ = remark; studio_.say(remark); }
        };
    });
}

bool RetunePanel::render(melovio::format::MvcVoice& voice) {
    bool changed = false;
    if (ready_) {
        ready_ = false;
        take(voice, result_, ready_is_new_);
        changed = true;
    }
    follow(voice);
    const bool busy = studio_.jobs.busy("Calibrating the voice") || studio_.jobs.busy("Listening to the recording");
    ImGui::BeginDisabled(busy);

    // ---- A new voice ----
    ImGui::SeparatorText("New voice");
    combo("Kind", archetype_, kArchetypes);
    hint(retune::archetype_catalog()[static_cast<std::size_t>(archetype_)].summary);
    inputText("Seed", seed_, "Any word");
    hint("The same kind, seed and variation always make the same voice.");
    melovio::ui::sliderFloat("Variation", &variation_, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
    const auto make = [&] {
        retune::SeedOptions o;
        o.archetype = static_cast<retune::Archetype>(archetype_);
        o.variation = variation_;
        o.display = seed_.empty() ? kArchetypes[static_cast<std::size_t>(archetype_)] : seed_;
        o.id.clear();
        for (char c : o.display) o.id += std::isalnum(static_cast<unsigned char>(c)) ? static_cast<char>(std::tolower(static_cast<unsigned char>(c))) : '_';
        take(voice, retune::seed_voice(seed_, o), true);
        changed = true;
    };
    if (primaryButton("Make the voice")) make();
    ImGui::SameLine();
    if (ImGui::Button("Surprise me")) {
        static std::mt19937 random{std::random_device{}()};
        static constexpr std::array<const char*, 12> kFirst = {"haru", "aki", "yuki", "sora", "mio", "ren", "kai", "nao", "rin", "toma", "ema", "leo"};
        static constexpr std::array<const char*, 8> kLast = {"-sky", "-rain", "-ember", "-bloom", "-tide", "-dusk", "-glass", "-moss"};
        seed_ = std::string(kFirst[random() % kFirst.size()]) + kLast[random() % kLast.size()];
        archetype_ = static_cast<int>(random() % kArchetypes.size());
        make();
    }

    // ---- The voice's character ----
    ImGui::SeparatorText("Character");
    bool released = false;
    for (const auto& t : kTraits) {
        melovio::ui::sliderFloat(t.name, &(target_.*t.field), t.lo, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        released = released || ImGui::IsItemDeactivatedAfterEdit();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s  to  %s", t.low, t.high);
    }
    if (released) {
        const auto wanted = target_;
        take(voice, retune::apply_traits(base_, wanted, 1.0f), false);
        // The sliders stay where they were put: reading them back from the voice would move them a little.
        const Profile p = melovio::format::resolveMvcToProfile(voice);
        known_ = wauvio::vocal::v3::profile_to_text(p);
        ++edits_;
        base_ = p;
        traits_ = target_ = wanted;
        audit_ = retune::audit_profile(p);
        changed = true;
    }

    // ---- From this voice ----
    ImGui::SeparatorText("From this voice");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.4f);
    melovio::ui::sliderFloat("##sibling", &sibling_, 0.02f, 1.0f, "%.2f different", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();
    if (ImGui::Button("Make a sibling")) {
        const auto seed = retune::hash_seed(known_) + ++sibling_count_;
        take(voice, retune::mutate_voice(base_, seed, sibling_, false, base_.id + "_sibling", base_.display + " (sibling)"), true);
        changed = true;
    }
    std::vector<std::string> ids = melovio::format::availableV3VoiceIds();
    searchCombo("Blend with", other_, ids, "Choose a voice");
    if (!other_.empty()) {
        combo("Blend", blend_part_, kBlendParts);
        melovio::ui::sliderFloat("Share", &blend_, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::Button("Blend them")) {
            const Profile b = melovio::format::voiceOrYune(other_);
            take(voice, blend_part_ == 1 ? retune::transplant_timbre(base_, b, blend_)
                      : blend_part_ == 2 ? retune::transplant_style(base_, b, blend_)
                                         : retune::blend_voices(base_, b, blend_), true);
            changed = true;
        }
        ImGui::TextDisabled("Yune's voices keep their license in a blend.");
    }

    // ---- Work that takes a while ----
    ImGui::SeparatorText("Tools");
    if (ImGui::Button("Calibrate")) {
        run("Calibrating the voice", [p = base_](std::string& remark) mutable {
            const auto r = retune::calibrate_voice(p);
            char text[128];
            std::snprintf(text, sizeof(text), "Calibrated: the vowels differ by %.1f dB, before %.1f dB", r.vowel_spread_db_after, r.vowel_spread_db_before);
            remark = text;
            return p;
        }, false);
    }
    hint("Sings the five vowels and evens out how loud they are.");
    flow("From a recording...");
    if (ImGui::Button("From a recording...")) {
        studio_.dialogs.open(melovio::app::files::audio, [this](const std::string& path) {
            const int sr = std::max(8000, studio_.sampleRate());
            run("Listening to the recording", [path, sr](std::string& remark) {
                auto in = melovio::engine::importAudioFile(path, static_cast<std::uint32_t>(sr));
                if (!in.ok()) throw std::runtime_error(in.error);
                wauvio::Buffer mono(in.asset->left.size());
                const std::size_t most = static_cast<std::size_t>(sr) * 60u;   // a minute is plenty
                mono.resize(std::min(mono.size(), most));
                for (std::size_t i = 0u; i < mono.size(); ++i) mono[i] = 0.5f * (in.asset->left[i] + (i < in.asset->right.size() ? in.asset->right[i] : in.asset->left[i]));
                retune::FitOptions o;
                o.id = "fitted";
                o.display = "Fitted to " + fileName(path);
                retune::AudioVoiceAnalysis a;
                Profile p = retune::seed_from_audio(mono, sr, o, &a);
                if (!a.valid) throw std::runtime_error("There is too little singing in it. Use a recording of one voice alone.");
                char text[128];
                std::snprintf(text, sizeof(text), "Heard %.0f s of voice from %s to %s", a.voiced_seconds,
                              retune::midi_note_name(static_cast<int>(a.p05_midi + 0.5)).c_str(), retune::midi_note_name(static_cast<int>(a.p95_midi + 0.5)).c_str());
                remark = text;
                return p;
            }, true);
        });
    }
    hint("Makes a voice with the range, vowels and breath of a recording of one person singing. Only use voices of people who agree to it.");
    ImGui::EndDisabled();
    if (busy) { ImGui::SameLine(); ImGui::TextDisabled("Working..."); }
    if (!remark_.empty()) ImGui::TextWrapped("%s", remark_.c_str());

    if (audit_.ok()) {
        ImGui::TextColored(kGood, "The voice is healthy");
        ImGui::SameLine();
        ImGui::TextDisabled("%s to %s, %.1f cm vocal tract", retune::midi_note_name(base_.model.range_low).c_str(),
                            retune::midi_note_name(base_.model.range_high).c_str(), audit_.estimated_tract_cm);
    } else {
        for (const auto& w : audit_.warnings) ImGui::TextColored(kWarn, "%s", w.c_str());
    }
    return changed;
}

} // namespace melovio::ui
