#pragma once

// Pictures that are written into a script, and .msprt packs: one file with emitters, rigs and the pictures they need.
//
// A pack is normal MASL with fewer things allowed, because it usually comes from someone else. It can't read files outside of
// its own folder, and it can't bring shots, sound or shaders.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace masl {

struct PackLimits {
    static constexpr size_t kFile     = 48u * 1024u * 1024u;    ///< bytes of a .msprt
    static constexpr size_t kPictures = 64u;
    static constexpr int    kSide     = 4096;                   ///< pixels of a picture
};

bool is_msprt_path(std::string_view path) noexcept;

/// "data:image/png;base64,...", which can stand wherever a script names a picture.
bool is_picture_data(std::string_view text) noexcept;
/// The bytes of the PNG or JPEG file in it. False if it is anything else, or broken.
bool picture_bytes(std::string_view data_uri, std::vector<uint8_t>& out);
/// The other way round. Empty if the bytes are not a PNG or JPEG file.
std::string picture_data(const std::vector<uint8_t>& file);

/// Writes the pictures that `assets { }` names into the text, so that the script is a single file. `read` gets each path as
/// it is written there.
bool embed_pictures(std::string_view source, const std::function<bool(const std::string& path, std::vector<uint8_t>& out)>& read,
                    std::string& out, std::string& error);

} // namespace masl
