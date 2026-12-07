#pragma once

#include "../vm/opcodes.hpp"
#include <string>

namespace masl {

// Decodes a WAV/MP3/FLAC file via miniaudio and precomputes per-frame
// `audio_level` (RMS loudness) and `bass` (150Hz low-pass energy) tables at `fps`.
bool analyze_audio_file(const std::string& file_path,
                        float offset_sec,
                        float fps,
                        float timeline_duration_sec,
                        AudioTrackDef& out_track,
                        std::string& out_error);

} // namespace masl
