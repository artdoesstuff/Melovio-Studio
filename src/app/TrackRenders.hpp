#pragma once

#include "Studio.hpp"

#include "../engine/MidiRenderWorker.hpp"
#include "../engine/VocalRenderWorker.hpp"

#include <algorithm>
#include <memory>

namespace melovio::app {

/// Keeps the audio of vocal and MIDI tracks up to date: when their notes or settings change, they are rendered in the
/// background, and the clips on the timeline get the new audio.
class TrackRenders {
public:
    TrackRenders(Studio& studio, melovio::engine::VocalRenderWorker& vocal, melovio::engine::MidiRenderWorker& midi)
        : studio_(studio), vocal_(vocal), midi_(midi) {}

    /// Call once per frame.
    void update() {
        start();
        collect();
    }

    bool running() const {
        for (const auto& t : studio_.project.tracks)
            if (vocal_.isTrackRendering(t.id) || midi_.isTrackRendering(t.id)) return true;
        return false;
    }

private:
    using Asset = std::shared_ptr<melovio::state::AudioAsset>;

    void start() {
        using melovio::state::TrackType;
        const auto sr = static_cast<std::uint32_t>(std::max(8000, studio_.sampleRate()));
        for (auto& t : studio_.project.tracks) {
            if (t.type == TrackType::VocalSynth && t.vocal.content_version != t.vocal.rendered_version && !vocal_.isTrackRendering(t.id)) {
                if (t.vocal.notes.empty()) clear(t, t.vocal);
                else vocal_.requestTrackRender(t.id, t.vocal, studio_.project.bpm, sr);
            } else if (t.type == TrackType::Midi && t.midi.content_version != t.midi.rendered_version && !midi_.isTrackRendering(t.id)) {
                if (t.midi.notes.empty()) clear(t, t.midi);
                else midi_.requestTrackRender(t.id, t.midi, sr);
            }
        }
    }

    void collect() {
        for (auto& r : vocal_.pollCompleted()) {
            if (!r.error.empty()) studio_.complain("Singing: " + r.error);
            if (r.is_preview) {
                studio_.listen(r.asset);
            } else if (auto* t = studio_.project.findTrack(r.track_id)) {
                t->vocal.rendered_version = r.content_version;
                t->vocal.last_diagnostics = std::move(r.diagnostics);
                attach(*t, t->vocal.rendered_asset_id, r.asset);
            }
        }
        for (auto& r : midi_.pollCompleted()) {
            if (auto* t = studio_.project.findTrack(r.track_id)) {
                if (!r.error.empty()) studio_.complain(t->name + ": " + r.error);
                else if (!r.warning.empty()) studio_.complain(t->name + ": " + r.warning);
                t->midi.rendered_version = r.content_version;
                attach(*t, t->midi.rendered_asset_id, r.asset);
            }
        }
    }

    void release(std::uint64_t asset_id) {
        if (asset_id == 0u) return;
        studio_.peaks.invalidate(asset_id);
        studio_.project.releaseAsset(asset_id);
    }

    template <typename Part>
    void clear(melovio::state::Track& t, Part& part) {
        release(part.rendered_asset_id);
        part.rendered_asset_id = 0u;
        part.rendered_version = part.content_version;
        t.clips.clear();
        studio_.project.markEngineDirty();
    }

    /// Clips keep their place and their cuts.
    void attach(melovio::state::Track& t, std::uint64_t& rendered_id, const Asset& asset) {
        if (!asset || asset->numFrames() <= 1u) return;
        const std::uint64_t old_id = rendered_id;
        release(old_id);
        studio_.project.registerAsset(asset);
        studio_.peaks.requestPeaks(asset);
        rendered_id = asset->id;

        const double length = asset->durationSeconds();
        bool found = false;
        for (auto& c : t.clips) {
            if (c.asset_id != old_id && c.asset_id != 0u) continue;
            found = true;
            c.asset_id = asset->id;
            if (c.name.empty() || t.clips.size() == 1u) c.name = asset->display_name;
            if (t.clips.size() == 1u && c.source_offset_sec <= 1e-6) {
                c.duration_sec = length;
            } else {
                c.source_offset_sec = std::clamp(c.source_offset_sec, 0.0, std::max(0.0, length - 0.01));
                c.duration_sec = std::clamp(c.duration_sec, 0.01, std::max(0.01, length - c.source_offset_sec));
            }
        }
        if (!found) {
            melovio::state::Clip c;
            c.id = studio_.project.allocateId();
            c.name = asset->display_name;
            c.asset_id = asset->id;
            c.duration_sec = length;
            t.clips.push_back(std::move(c));
        }
        studio_.project.markEngineDirty();
    }

    Studio& studio_;
    melovio::engine::VocalRenderWorker& vocal_;
    melovio::engine::MidiRenderWorker& midi_;
};

} // namespace melovio::app
