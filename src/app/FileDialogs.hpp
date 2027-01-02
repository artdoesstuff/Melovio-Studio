#pragma once

#include <SDL3/SDL.h>

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace melovio::app {

/// A name and its file endings, for example {"WAV Audio", "wav;wave"}. "All Files" is added to every list.
using FileFilters = std::vector<std::pair<std::string, std::string>>;

/// The system's open and save dialogs. They answer on a thread of the system's choice, so what is to be done with the answer
/// runs in poll(), on the interface thread.
class FileDialogs {
public:
    explicit FileDialogs(SDL_Window* window) : window_(window), answers_(std::make_shared<Answers>()) {}

    void open(FileFilters filters, std::function<void(const std::string&)> then);
    void openMany(FileFilters filters, std::function<void(const std::vector<std::string>&)> then);

    /// Adds `.extension` when the chosen name has none of the listed endings. `name` is what the dialog suggests.
    void save(FileFilters filters, std::function<void(const std::string&)> then, std::string name = {}, std::function<void()> cancelled = {});

    /// Where the dialogs begin: the folder that was used last.
    const std::string& folder() const noexcept { return folder_; }
    void setFolder(std::string folder) { folder_ = std::move(folder); }

    void poll();

private:
    struct Answers {
        std::mutex mtx;
        std::vector<std::function<void()>> ready;
    };
    struct Request {
        std::shared_ptr<Answers> answers;   ///< a late answer never reaches a closed window
        FileFilters filters;
        std::vector<SDL_DialogFileFilter> sdl;
        std::function<void(const std::vector<std::string>&)> then;
        std::function<void()> cancelled;
    };
    Request* prepare(FileFilters filters) const;
    void remember(const std::string& file);
    static void SDLCALL onAnswer(void* userdata, const char* const* files, int filter);

    SDL_Window* window_;
    std::shared_ptr<Answers> answers_;
    std::string folder_;
};

/// The file kinds of Studio.
namespace files {
inline const FileFilters anything{{"Everything Studio opens", "mvp;mid;midi;wav;mp3;flac;ogg;m4a;aiff;opus;wscore;wcp;txt;lrc;wvb;mvc;wvc;sf2;winst;wsfx;wscene;masl;mssl;msobj;msscene;msprt;msvsm;mtheme;mstyle"},
                                  {"Melovio Project", "mvp"}};
inline const FileFilters audio{{"Audio", "wav;mp3;flac;ogg;m4a;aiff;opus"}};
inline const FileFilters pictures{{"Pictures", "png;jpg;jpeg;bmp;tga"}};
inline const FileFilters wav{{"WAV Audio", "wav"}};
inline const FileFilters mixdown{{"WAV Audio", "wav"}, {"FLAC Audio", "flac"}, {"MP3 Audio", "mp3"}, {"OGG Vorbis", "ogg"}};
inline const FileFilters midi{{"MIDI File", "mid;midi"}};
inline const FileFilters lyrics{{"Lyrics", "txt;lrc"}};
inline const FileFilters project{{"Melovio Project", "mvp"}};
inline const FileFilters voices{{"Voices", "wvb;mvc;wvc"}};
inline const FileFilters mvc{{"Melovio Voice", "mvc"}};
inline const FileFilters wvc{{"Wauvio Voice", "wvc"}};
inline const FileFilters soundfont{{"SoundFont 2", "sf2"}};
inline const FileFilters preset{{"Wauvio Instrument", "winst"}};
inline const FileFilters genre{{"Wauvio Genre", "wgp"}};
inline const FileFilters sfx{{"Wauvio Sound Effect", "wsfx"}};
inline const FileFilters scene{{"Wauvio Scene", "wscene"}};
inline const FileFilters score{{"Wauvio Score", "wscore"}};
inline const FileFilters chords{{"Wauvio Chords and Motifs", "wcp"}};
inline const FileFilters masl{{"MASL Animation", "masl"}};
inline const FileFilters masl_all{{"MASL Suite", "masl;mssl;msobj;msscene;msprt;msvsm"}, {"MASL Animation", "masl"}, {"MSSL Shader", "mssl"}, {"3D SDF Object", "msobj"}, {"3D SDF Scene", "msscene"}, {"Particle Pack", "msprt"}, {"Visual Node Graph", "msvsm"}};
inline const FileFilters msprt{{"Particle Pack", "msprt"}};
inline const FileFilters mssl{{"MSSL Shader", "mssl"}};
inline const FileFilters msobj{{"3D SDF Object", "msobj"}};
inline const FileFilters msscene{{"3D SDF Scene", "msscene"}};
inline const FileFilters msvsm{{"Visual Node Graph", "msvsm"}};
inline const FileFilters mp4{{"MP4 Video", "mp4"}};
} // namespace files

} // namespace melovio::app
