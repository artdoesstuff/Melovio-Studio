#pragma once

#include "../app/Studio.hpp"
#include "../engine/MicRecorder.hpp"
#include "../engine/ScoreBridge.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace melovio::ui {

/// What the Composer and the Hum screen both ask for: the character of the band.
struct BandSettings {
    int mood = 0;
    std::string genre;
    float genre_strength = 0.7f;
    int seed = 42;
    int bars = 16;                                       ///< the whole song, when no sections are given
    int accompaniment = 0;                               ///< 0 = as the mood suggests, then AccompanimentPattern
    int bass = 0;                                        ///< 0 = as the mood suggests, then BassPattern
    int drums = 0;                                       ///< DrumPattern
    std::string lead, chords, bass_sound, counter, kit;  ///< "" = as the mood suggests

    void render();
    void fill(wauvio::compose::ComposeConfig& cfg) const;
};

/// Writes whole songs from a key, a mood and a genre.
class ComposerView {
public:
    ComposerView(melovio::app::Studio& studio, std::function<void(std::string)> to_score) : studio_(studio), to_score_(std::move(to_score)) {}
    void render();
    void openBank(const std::string& path);

private:
    wauvio::compose::ComposeConfig config() const;
    void compose();
    void sections();

    melovio::app::Studio& studio_;
    std::function<void(std::string)> to_score_;
    BandSettings band_;
    int root_ = 0;
    int scale_ = 0;
    int chord_source_ = 0;                               ///< 0 = written for the song, 1 = by name, 2 = typed
    std::string progression_;
    std::string typed_chords_ = "C | Am | F | G";
    std::string motif_;
    bool own_sections_ = false;
    std::vector<wauvio::compose::SectionSpec> sections_;
    wauvio::compose::WcpBank bank_;
    std::string bank_path_;
    std::shared_ptr<const wauvio::compose::ComposedSong> song_;
    std::string summary_;
};

/// Turns a hummed tune into a song, or lets Yune sing it.
class HumView {
public:
    HumView(melovio::app::Studio& studio, std::function<void(std::string)> to_score) : studio_(studio), to_score_(std::move(to_score)) {}
    void render();
    void openRecording(const std::string& path);
    /// The microphone chosen in the audio settings.
    void setMicrophone(SDL_AudioDeviceID id) noexcept { microphone_ = id; }

private:
    enum class Into { Listen, Tracks, Score, Voice };
    void take(std::shared_ptr<melovio::state::AudioAsset> audio);
    void use(Into into);
    void source();
    void tune(float height);
    melovio::engine::HumSongOptions options() const;

    melovio::app::Studio& studio_;
    std::function<void(std::string)> to_score_;
    melovio::engine::MicRecorder mic_;
    SDL_AudioDeviceID microphone_ = SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
    std::shared_ptr<melovio::state::AudioAsset> audio_;
    std::shared_ptr<const wauvio::analyze::HumTake> hum_;
    BandSettings band_;
    float bpm_ = 0.0f;
    int beats_per_bar_ = 0;                              ///< 0 = found, 1 = 3, 2 = 4
    int root_ = 0;                                       ///< 0 = found, then C..B
    int scale_ = 0;
    std::string chords_;
    std::string lyrics_;
    std::string voice_ = "yune";
    bool sing_ = true;
    wauvio::vocal::v3::HumOptions follow_;
    std::string facts_;
    std::vector<std::string> warnings_;
};

} // namespace melovio::ui
