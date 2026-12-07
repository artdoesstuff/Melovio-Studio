#pragma once

#include "miniaudio.h"

namespace masl {

ma_decoding_backend_vtable* get_vorbis_backend_vtable() noexcept;

} // namespace masl
