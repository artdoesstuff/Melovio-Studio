#include "ExportModal.hpp"

#include "Widgets.hpp"

#include <imgui.h>

namespace melovio::ui {

namespace {
constexpr int kBitDepths[3] = {16, 24, 32};
constexpr std::array<const char*, 3> kBitLabels{"16-bit", "24-bit", "32-bit float"};
} // namespace

void ExportModal::render() {
    if (should_open_) {
        ImGui::OpenPopup("Export Audio");
        should_open_ = false;
    }

    const float em = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(em * 38.0f, 0.0f), ImGuiCond_Always);
    if (!ImGui::BeginPopupModal("Export Audio", nullptr, ImGuiWindowFlags_NoResize)) return;

    const bool running = exporter_.isRunning();
    ImGui::BeginDisabled(running);
    if (ImGui::Button("Choose a file..."))
        studio_.dialogs.save(melovio::app::files::mixdown, [this](const std::string& p) { path_ = p; }, studio_.song_name);
    ImGui::SameLine();
    if (path_.empty()) ImGui::TextDisabled("WAV, FLAC, MP3 or OGG");
    else ImGui::TextWrapped("%s", path_.c_str());

    ImGui::SetNextItemWidth(em * 10.0f);
    combo("Bit depth", bit_depth_idx_, kBitLabels);
    ImGui::Checkbox("Also write every track as a file of its own", &export_stems_);

    auto mastering = studio_.project.mastering;
    if (ImGui::Checkbox("Master the export", &mastering.enabled))
        studio_.undo.pushAndExecute(std::make_unique<melovio::state::ModifyMasteringCommand>(studio_.project, studio_.project.mastering, mastering, "Mastering"));
    hint("Uses the settings of the Master tab.");
    if (mastering.enabled) {
        ImGui::SameLine();
        ImGui::TextDisabled("to %.1f LUFS", mastering.target_lufs);
    }

    ImGui::Spacing();
    if (ImGui::CollapsingHeader("Metadata & Credits", ImGuiTreeNodeFlags_DefaultOpen)) {
        auto& md = studio_.project.export_metadata;
        bool md_changed = false;
        const auto cell = [&](const char* label, std::string& value, const char* placeholder) {
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", label);
            ImGui::SetNextItemWidth(-1.0f);
            const std::string widget_id = std::string("##md_") + label;
            if (inputText(widget_id.c_str(), value, placeholder)) md_changed = true;
        };
        if (ImGui::BeginTable("##ExportMetadataTable", 2, ImGuiTableFlags_SizingStretchSame)) {
            cell("Title", md.title, studio_.project.name.empty() ? "Song title" : studio_.project.name.c_str());
            cell("Artist", md.artist, "Artist / performer");
            cell("Composer", md.composer, "Composer / songwriter");
            cell("Album", md.album, "Album or EP");
            cell("Album Artist", md.album_artist, "Album artist");
            cell("Genre", md.genre, "Genre");
            cell("Year", md.year, "2027");
            cell("Track #", md.track, "1/10");
            ImGui::EndTable();
        }
        ImGui::TextDisabled("Copyright");
        ImGui::SetNextItemWidth(-1.0f);
        if (inputText("##md_Copyright", md.copyright, "© Year Artist")) md_changed = true;
        ImGui::TextDisabled("Comment");
        ImGui::SetNextItemWidth(-1.0f);
        if (inputText("##md_Comment", md.comment, "Credits, vocalists, notes...")) md_changed = true;
        if (md_changed) studio_.project.markDirty();
    }

    ImGui::Spacing();
    ImGui::TextDisabled("Exports carry Wauvio's hidden watermark, which says how the audio was made.");
    ImGui::EndDisabled();

    ImGui::Spacing();
    if (running) ImGui::ProgressBar(exporter_.progress(), ImVec2(-1.0f, 0.0f));
    else if (const auto status = exporter_.statusText(); !status.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, exporter_.finishedOk() ? kGood : kBad);
        ImGui::TextWrapped("%s", status.c_str());
        ImGui::PopStyleColor();
    }

    ImGui::BeginDisabled(running || path_.empty());
    if (primaryButton("Export")) {
        melovio::engine::ExportOptions opts;
        opts.output_path = path_;
        opts.bit_depth = kBitDepths[bit_depth_idx_];
        opts.sample_rate = static_cast<std::uint32_t>(std::max(8000, studio_.sampleRate()));
        opts.export_stems = export_stems_;
        opts.apply_mastering = mastering.enabled;
        opts.master_settings = melovio::engine::masterSettings(mastering);
        opts.metadata = studio_.project.export_metadata;
        exporter_.startExport(studio_.project, opts);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(running ? "Hide" : "Close") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

} // namespace melovio::ui
