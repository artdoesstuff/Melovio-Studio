#pragma once

#include "../app/Studio.hpp"
#include "../engine/InstrumentFactory.hpp"

#include <wauvio/sfx.hpp>
#include <wauvio/sfx/scenes/scene.hpp>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace melovio::ui {

/// Instruments, sound effects and scenes: the browser at the side, and the screens of the Sound tab.
class SoundViews {
public:
    explicit SoundViews(melovio::app::Studio& studio) : studio_(studio) {}

    void renderBrowser();
    void renderDesigner();
    void renderScenes();

    void openSoundFont(const std::string& path);
    void openInstrument(const std::string& path);   ///< .winst: a new track that plays with it
    void openSound(const std::string& path);        ///< .wsfx: joins the sounds and opens in the designer

    /// Puts a sound on the timeline. Ids are Wauvio's; the emoji pack has "emoji:" in front.
    void placeSound(const std::string& id, double start_sec);

    /// There is a part that was changed and not saved.
    bool hasUnsavedPart() const noexcept { return part_changed_; }
    /// Saves it, asking for a name if it has none. `then` runs only once it is saved.
    void savePartThen(std::function<void()> then);
    void openPart(const std::string& path);         ///< .wscene, in "Make a part"
    void showPartMaker() { show_part_ = true; }

private:
    void instruments();
    void sounds();
    void listSounds(const char* list_id, float height, bool in_designer);
    void choose(const std::string& id);
    void render(const wauvio::sfx::Preset& preset, const std::map<std::string, float>& values, int seed, double start_sec, bool place);
    std::optional<wauvio::sfx::Preset> designed();
    std::string designedText() const;
    // A .wscene part of one's own (ScenePartView.cpp)
    void renderSceneWords();
    void renderPartMaker();
    bool renderPartElement(wauvio::sfx::scenes::Element& element, std::size_t index);
    void usePart(wauvio::sfx::scenes::Part part, const std::string& path = {});
    bool savePart(const std::string& wanted);
    std::string partFolder() const;
    void playNote(const melovio::state::MidiTrackData& midi, const std::string& name, bool drums);

    melovio::app::Studio& studio_;

    int category_ = 0;                              ///< 0 = all, then Wauvio's categories, then emoji and own sounds
    std::string sound_search_;

    int family_ = 0;
    std::string instrument_search_;
    std::string sf2_path_;
    std::vector<melovio::engine::SoundFontPreset> sf2_presets_;

    std::string chosen_id_;
    std::optional<wauvio::sfx::Preset> chosen_;
    std::map<std::string, float> values_;
    int seed_ = 1;
    bool as_text_ = false;
    std::string text_;
    std::string text_error_;

    std::string scene_ = "rainy street at night";
    std::string scene_dir_;
    float scene_seconds_ = 30.0f;
    int scene_seed_ = 1;
    int scene_version_ = 1;
    std::string scene_read_;                        ///< the words that the facts below belong to
    std::string scene_problem_;
    std::vector<int> scene_versions_{1};

    std::optional<wauvio::sfx::scenes::Part> part_;
    std::string part_path_;
    std::string part_text_;
    std::string part_error_;
    std::string part_with_;                         ///< words that are heard together with it, for trying it out
    bool part_as_text_ = false;
    bool part_changed_ = false;
    bool show_part_ = false;                        ///< pages to turn to
    bool show_scene_ = false;
};

} // namespace melovio::ui
