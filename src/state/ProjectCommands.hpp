#pragma once

#include "ProjectState.hpp"
#include "SongEdit.hpp"
#include "UndoStack.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

namespace melovio::state {

class AddTrackCommand final : public ICommand {
public:
    AddTrackCommand(Project& proj, TrackType type, std::string name = {})
        : proj_(proj) {
        track_.id = proj_.allocateId();
        track_.type = type;
        const std::size_t idx = proj_.tracks.size() + 1u;
        track_.name = name.empty()
            ? (std::string(trackTypeName(type)) + " " + std::to_string(idx))
            : std::move(name);
        track_.color = defaultColorForTrackType(type, proj_.tracks.size());
    }

    /// Construct from a pre-populated Track (e.g. MIDI file import) so Undo/Redo preserves its full contents.
    AddTrackCommand(Project& proj, Track prebuilt)
        : proj_(proj), track_(std::move(prebuilt)) {
        if (track_.id == 0u) track_.id = proj_.allocateId();
    }

    std::uint64_t createdTrackId() const noexcept { return track_.id; }
    /// Puts it right below another track instead of at the end.
    void below(std::uint64_t track_id) noexcept { below_ = track_id; }

    bool execute() override {
        auto at = std::find_if(proj_.tracks.begin(), proj_.tracks.end(), [&](const Track& t) { return t.id == below_; });
        proj_.tracks.insert(at == proj_.tracks.end() ? at : at + 1, track_);
        proj_.selected_track_id = track_.id;
        proj_.markDirty();
        return true;
    }

    void undo() override {
        for (const auto& t : proj_.tracks) {
            if (t.id == track_.id) {
                for (const auto& c : t.clips) {
                    if (c.id == proj_.selected_clip_id) proj_.selected_clip_id = 0u;
                }
                break;
            }
        }
        auto it = std::remove_if(proj_.tracks.begin(), proj_.tracks.end(),
                                 [&](const Track& t) { return t.id == track_.id; });
        proj_.tracks.erase(it, proj_.tracks.end());
        if (proj_.selected_track_id == track_.id) {
            proj_.selected_track_id = proj_.tracks.empty() ? 0u : proj_.tracks.back().id;
        }
        proj_.markDirty();
    }

    std::string label() const override { return "Add " + track_.name; }

private:
    Project& proj_;
    Track track_;
    std::uint64_t below_ = 0u;
};

/// Another place in the list of tracks.
class MoveTrackCommand final : public ICommand {
public:
    MoveTrackCommand(Project& proj, std::size_t from, std::size_t to) : proj_(proj), from_(from), to_(to) {}
    bool execute() override { return move(from_, to_); }
    void undo() override { (void)move(to_, from_); }
    std::string label() const override { return "Move Track"; }

private:
    bool move(std::size_t from, std::size_t to) {
        auto& t = proj_.tracks;
        if (from == to || from >= t.size() || to >= t.size()) return false;
        const auto at = [&](std::size_t i) { return t.begin() + static_cast<std::ptrdiff_t>(i); };
        if (from < to) std::rotate(at(from), at(from + 1u), at(to + 1u));
        else std::rotate(at(to), at(from), at(from + 1u));
        proj_.markDirty();
        return true;
    }
    Project& proj_;
    std::size_t from_, to_;
};

class DeleteTrackCommand final : public ICommand {
public:
    DeleteTrackCommand(Project& proj, std::uint64_t track_id)
        : proj_(proj), track_id_(track_id) {}

    bool execute() override {
        for (std::size_t i = 0u; i < proj_.tracks.size(); ++i) {
            if (proj_.tracks[i].id == track_id_) {
                saved_index_ = i;
                saved_track_ = proj_.tracks[i];
                has_saved_ = true;
                for (const auto& c : saved_track_.clips) {
                    if (c.id == proj_.selected_clip_id) proj_.selected_clip_id = 0u;
                }
                proj_.tracks.erase(proj_.tracks.begin() + static_cast<std::ptrdiff_t>(i));
                if (proj_.selected_track_id == track_id_) {
                    proj_.selected_track_id = proj_.tracks.empty() ? 0u : proj_.tracks.front().id;
                }
                proj_.markDirty();
                return true;
            }
        }
        return false;
    }

    void undo() override {
        if (!has_saved_) return;
        const std::size_t pos = std::min(saved_index_, proj_.tracks.size());
        proj_.tracks.insert(proj_.tracks.begin() + static_cast<std::ptrdiff_t>(pos), saved_track_);
        proj_.selected_track_id = saved_track_.id;
        proj_.markDirty();
    }

    std::string label() const override {
        return has_saved_ ? ("Delete " + saved_track_.name) : "Delete Track";
    }

private:
    Project& proj_;
    std::uint64_t track_id_ = 0;
    std::size_t saved_index_ = 0;
    Track saved_track_{};
    bool has_saved_ = false;
};

class RenameRecolorTrackCommand final : public ICommand {
public:
    RenameRecolorTrackCommand(Project& proj,
                              std::uint64_t track_id,
                              std::string new_name,
                              std::array<float, 4> new_color)
        : proj_(proj)
        , track_id_(track_id)
        , new_name_(std::move(new_name))
        , new_color_(new_color) {}

    bool execute() override {
        if (auto* t = proj_.findTrack(track_id_)) {
            if (!captured_) {
                old_name_ = t->name;
                old_color_ = t->color;
                captured_ = true;
            }
            t->name = new_name_;
            t->color = new_color_;
            proj_.markDirty();
            return true;
        }
        return false;
    }

    void undo() override {
        if (!captured_) return;
        if (auto* t = proj_.findTrack(track_id_)) {
            t->name = old_name_;
            t->color = old_color_;
            proj_.markDirty();
        }
    }

    std::string label() const override { return "Edit Track " + new_name_; }

private:
    Project& proj_;
    std::uint64_t track_id_ = 0;
    std::string old_name_;
    std::string new_name_;
    std::array<float, 4> old_color_{};
    std::array<float, 4> new_color_{};
    bool captured_ = false;
};

class AddClipCommand final : public ICommand {
public:
    AddClipCommand(Project& proj, std::uint64_t track_id, Clip clip)
        : proj_(proj), track_id_(track_id), clip_(std::move(clip)) {
        if (clip_.id == 0u) clip_.id = proj_.allocateId();
    }

    std::uint64_t createdClipId() const noexcept { return clip_.id; }

    bool execute() override {
        if (auto* t = proj_.findTrack(track_id_)) {
            t->clips.push_back(clip_);
            proj_.selectSingleClip(clip_.id);
            proj_.markDirty();
            return true;
        }
        return false;
    }

    void undo() override {
        if (auto* t = proj_.findTrack(track_id_)) {
            auto it = std::remove_if(t->clips.begin(), t->clips.end(),
                                     [&](const Clip& c) { return c.id == clip_.id; });
            t->clips.erase(it, t->clips.end());
            if (proj_.selected_clip_id == clip_.id) proj_.selected_clip_id = 0u;
            proj_.markDirty();
        }
    }

    std::string label() const override { return "Add Clip " + clip_.name; }

private:
    Project& proj_;
    std::uint64_t track_id_ = 0;
    Clip clip_;
};

class ModifyClipCommand final : public ICommand {
public:
    ModifyClipCommand(Project& proj,
                      std::uint64_t old_track_id,
                      std::uint64_t new_track_id,
                      Clip before,
                      Clip after,
                      std::string desc = "Edit Clip")
        : proj_(proj)
        , old_track_id_(old_track_id)
        , new_track_id_(new_track_id)
        , before_(std::move(before))
        , after_(std::move(after))
        , desc_(std::move(desc)) {}

    bool execute() override { return applyState(old_track_id_, new_track_id_, after_); }
    void undo() override { (void)applyState(new_track_id_, old_track_id_, before_); }
    std::string label() const override { return desc_; }

private:
    bool applyState(std::uint64_t from_track, std::uint64_t to_track, const Clip& target) {
        bool applied = false;
        if (from_track == to_track) {
            if (auto* t = proj_.findTrack(to_track)) {
                for (auto& c : t->clips) {
                    if (c.id == target.id) {
                        c = target;
                        applied = true;
                        break;
                    }
                }
            }
        } else {
            if (auto* tf = proj_.findTrack(from_track)) {
                auto it = std::remove_if(tf->clips.begin(), tf->clips.end(),
                                         [&](const Clip& c) { return c.id == target.id; });
                tf->clips.erase(it, tf->clips.end());
            }
            if (auto* tt = proj_.findTrack(to_track)) {
                tt->clips.push_back(target);
                applied = true;
            }
        }
        if (applied) {
            proj_.selectSingleClip(target.id);
            proj_.markDirty();
        }
        return applied;
    }

    Project& proj_;
    std::uint64_t old_track_id_ = 0;
    std::uint64_t new_track_id_ = 0;
    Clip before_;
    Clip after_;
    std::string desc_;
};

class ModifyVocalTrackCommand final : public ICommand {
public:
    ModifyVocalTrackCommand(Project& proj,
                            std::uint64_t track_id,
                            VocalTrackData before,
                            VocalTrackData after,
                            std::string desc = "Edit Vocal Track")
        : proj_(proj)
        , track_id_(track_id)
        , before_(std::move(before))
        , after_(std::move(after))
        , desc_(std::move(desc)) {}

    bool execute() override {
        if (auto* t = proj_.findTrack(track_id_)) {
            const std::uint64_t live_ver = t->vocal.content_version;
            const std::uint64_t live_ren = t->vocal.rendered_version;
            const std::uint64_t live_asset = t->vocal.rendered_asset_id;
            clips_ = t->clips;
            coverNewNotes(*t, before_.notes, after_.notes);
            t->vocal = after_;
            t->vocal.content_version = live_ver + 1u;
            t->vocal.rendered_version = live_ren;
            t->vocal.rendered_asset_id = live_asset;
            proj_.markDirty();
            return true;
        }
        return false;
    }

    void undo() override {
        if (auto* t = proj_.findTrack(track_id_)) {
            const std::uint64_t live_ver = t->vocal.content_version;
            const std::uint64_t live_ren = t->vocal.rendered_version;
            const std::uint64_t live_asset = t->vocal.rendered_asset_id;
            t->vocal = before_;
            t->vocal.content_version = live_ver + 1u;
            t->vocal.rendered_version = live_ren;
            t->vocal.rendered_asset_id = live_asset;
            // The clips that made room for the notes go back too; their audio is the latest one.
            for (auto& c : clips_) c.asset_id = live_asset;
            t->clips = clips_;
            proj_.markDirty();
        }
    }

    std::string label() const override { return desc_; }

private:
    Project& proj_;
    std::uint64_t track_id_ = 0;
    VocalTrackData before_;
    VocalTrackData after_;
    std::vector<Clip> clips_;
    std::string desc_;
};

class ModifyMidiTrackCommand final : public ICommand {
public:
    ModifyMidiTrackCommand(Project& proj,
                           std::uint64_t track_id,
                           MidiTrackData before,
                           MidiTrackData after,
                           std::string desc = "Edit MIDI Track")
        : proj_(proj)
        , track_id_(track_id)
        , before_(std::move(before))
        , after_(std::move(after))
        , desc_(std::move(desc)) {}

    bool execute() override {
        if (auto* t = proj_.findTrack(track_id_)) {
            const std::uint64_t live_ver = t->midi.content_version;
            const std::uint64_t live_ren = t->midi.rendered_version;
            const std::uint64_t live_asset = t->midi.rendered_asset_id;
            clips_ = t->clips;
            coverNewNotes(*t, before_.notes, after_.notes);
            t->midi = after_;
            t->midi.content_version = live_ver + 1u;
            t->midi.rendered_version = live_ren;
            t->midi.rendered_asset_id = live_asset;
            proj_.markDirty();
            return true;
        }
        return false;
    }

    void undo() override {
        if (auto* t = proj_.findTrack(track_id_)) {
            const std::uint64_t live_ver = t->midi.content_version;
            const std::uint64_t live_ren = t->midi.rendered_version;
            const std::uint64_t live_asset = t->midi.rendered_asset_id;
            t->midi = before_;
            t->midi.content_version = live_ver + 1u;
            t->midi.rendered_version = live_ren;
            t->midi.rendered_asset_id = live_asset;
            // The clips that made room for the notes go back too; their audio is the latest one.
            for (auto& c : clips_) c.asset_id = live_asset;
            t->clips = clips_;
            proj_.markDirty();
        }
    }

    std::string label() const override { return desc_; }

private:
    Project& proj_;
    std::uint64_t track_id_ = 0;
    MidiTrackData before_;
    MidiTrackData after_;
    std::vector<Clip> clips_;
    std::string desc_;
};

/// What the mixer sets on a track, or on the master (track id 0).
struct MixState {
    float gain = 1.0f;
    float pan = 0.0f;
    float send_reverb = 0.0f;
    float send_delay = 0.0f;
    bool mute = false;
    bool solo = false;
    bool in_front = false;
    std::vector<FxSlotState> fx;
    VocoderData vocoder;
    SidechainData sidechain;
    float smart_duck = 0.0f;   ///< master only

    static MixState of(const Project& p, std::uint64_t track_id) {
        MixState m;
        if (const auto* t = p.findTrack(track_id)) {
            m = {t->gain, t->pan, t->send_reverb, t->send_delay, t->mute, t->solo, t->in_front, t->fx_chain, t->vocoder, t->sidechain, 0.0f};
        } else {
            m.gain = p.master_gain;
            m.fx = p.master_fx_chain;
            m.smart_duck = p.smart_duck;
        }
        return m;
    }
    void to(Project& p, std::uint64_t track_id) const {
        if (track_id == 0u) {
            p.master_gain = gain;
            p.master_fx_chain = fx;
            p.smart_duck = smart_duck;
        } else if (auto* t = p.findTrack(track_id)) {
            t->gain = gain;
            t->pan = pan;
            t->send_reverb = send_reverb;
            t->send_delay = send_delay;
            t->mute = mute;
            t->solo = solo;
            t->in_front = in_front;
            t->fx_chain = fx;
            t->vocoder = vocoder;
            t->sidechain = sidechain;
        }
        p.markDirty();
    }
};

class ModifyMixCommand final : public ICommand {
public:
    ModifyMixCommand(Project& proj, std::uint64_t track_id, MixState before, MixState after, std::string desc)
        : proj_(proj), track_id_(track_id), before_(std::move(before)), after_(std::move(after)), desc_(std::move(desc)) {}

    bool execute() override {
        if (track_id_ != 0u && !proj_.findTrack(track_id_)) return false;
        after_.to(proj_, track_id_);
        return true;
    }
    void undo() override { before_.to(proj_, track_id_); }
    std::string label() const override { return desc_; }

private:
    Project& proj_;
    std::uint64_t track_id_;
    MixState before_;
    MixState after_;
    std::string desc_;
};

/// Swaps the mastering settings.
class ModifyMasteringCommand final : public ICommand {
public:
    ModifyMasteringCommand(Project& proj, MasterData before, MasterData after, std::string desc)
        : proj_(proj), before_(before), after_(after), desc_(std::move(desc)) {}

    bool execute() override { proj_.mastering = after_; proj_.markDirty(); return true; }
    void undo() override { proj_.mastering = before_; proj_.markDirty(); }
    std::string label() const override { return desc_; }

private:
    Project& proj_;
    MasterData before_;
    MasterData after_;
    std::string desc_;
};

} // namespace melovio::state
