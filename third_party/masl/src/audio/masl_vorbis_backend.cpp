#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

#include "masl_vorbis_backend.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <new>
#include <vector>

namespace masl {

namespace {

struct MaslVorbisDataSource {
    ma_data_source_base  ds{};
    stb_vorbis*          vorbis = nullptr;
    stb_vorbis_info      info{};
    std::vector<uint8_t> mem_buf;
    ma_uint64            cursor = 0;
    ma_uint64            total_frames = 0;
};

ma_result vorbis_ds_read(ma_data_source* pDataSource,
                         void* pFramesOut,
                         ma_uint64 frameCount,
                         ma_uint64* pFramesRead) {
    if (pFramesRead) *pFramesRead = 0;
    if (!pDataSource || !pFramesOut || frameCount == 0) return MA_INVALID_ARGS;

    auto* self = reinterpret_cast<MaslVorbisDataSource*>(pDataSource);
    const int ch = std::max(self->info.channels, 1);
    const ma_uint64 max_req = 1048576ull;
    const ma_uint64 req_frames = std::min(frameCount, max_req);

    const int got = stb_vorbis_get_samples_float_interleaved(
        self->vorbis, ch, static_cast<float*>(pFramesOut),
        static_cast<int>(req_frames * ma_uint64(ch)));
    if (got <= 0) {
        return MA_AT_END;
    }
    self->cursor += static_cast<ma_uint64>(got);
    if (pFramesRead) *pFramesRead = static_cast<ma_uint64>(got);
    return MA_SUCCESS;
}

ma_result vorbis_ds_seek(ma_data_source* pDataSource, ma_uint64 frameIndex) {
    if (!pDataSource) return MA_INVALID_ARGS;
    auto* self = reinterpret_cast<MaslVorbisDataSource*>(pDataSource);
    if (!stb_vorbis_seek(self->vorbis, static_cast<unsigned int>(frameIndex))) {
        return MA_ERROR;
    }
    self->cursor = frameIndex;
    return MA_SUCCESS;
}

ma_result vorbis_ds_get_data_format(ma_data_source* pDataSource,
                                    ma_format* pFormat,
                                    ma_uint32* pChannels,
                                    ma_uint32* pSampleRate,
                                    ma_channel* pChannelMap,
                                    size_t channelMapCap) {
    if (!pDataSource) return MA_INVALID_ARGS;
    auto* self = reinterpret_cast<MaslVorbisDataSource*>(pDataSource);
    if (pFormat)     *pFormat     = ma_format_f32;
    if (pChannels)   *pChannels   = static_cast<ma_uint32>(self->info.channels);
    if (pSampleRate) *pSampleRate = static_cast<ma_uint32>(self->info.sample_rate);
    if (pChannelMap && channelMapCap > 0) {
        ma_channel_map_init_standard(ma_standard_channel_map_vorbis,
                                     pChannelMap, channelMapCap,
                                     static_cast<ma_uint32>(self->info.channels));
    }
    return MA_SUCCESS;
}

ma_result vorbis_ds_get_cursor(ma_data_source* pDataSource, ma_uint64* pCursor) {
    if (!pDataSource || !pCursor) return MA_INVALID_ARGS;
    *pCursor = reinterpret_cast<MaslVorbisDataSource*>(pDataSource)->cursor;
    return MA_SUCCESS;
}

ma_result vorbis_ds_get_length(ma_data_source* pDataSource, ma_uint64* pLength) {
    if (!pDataSource || !pLength) return MA_INVALID_ARGS;
    *pLength = reinterpret_cast<MaslVorbisDataSource*>(pDataSource)->total_frames;
    return MA_SUCCESS;
}

ma_data_source_vtable make_vorbis_ds_vtable() noexcept {
    ma_data_source_vtable vt{};
    vt.onRead          = vorbis_ds_read;
    vt.onSeek          = vorbis_ds_seek;
    vt.onGetDataFormat = vorbis_ds_get_data_format;
    vt.onGetCursor     = vorbis_ds_get_cursor;
    vt.onGetLength     = vorbis_ds_get_length;
    return vt;
}
ma_data_source_vtable g_vorbis_ds_vtable = make_vorbis_ds_vtable();

ma_result init_ds_from_stb(stb_vorbis* v,
                           std::vector<uint8_t>&& owned_buf,
                           ma_data_source** ppBackend) {
    auto* self = new (std::nothrow) MaslVorbisDataSource();
    if (!self) {
        stb_vorbis_close(v);
        return MA_OUT_OF_MEMORY;
    }

    ma_data_source_config cfg = ma_data_source_config_init();
    cfg.vtable = &g_vorbis_ds_vtable;
    ma_result res = ma_data_source_init(&cfg, &self->ds);
    if (res != MA_SUCCESS) {
        stb_vorbis_close(v);
        delete self;
        return res;
    }

    self->vorbis       = v;
    self->info         = stb_vorbis_get_info(v);
    self->mem_buf      = std::move(owned_buf);
    self->cursor       = 0;
    self->total_frames = static_cast<ma_uint64>(stb_vorbis_stream_length_in_samples(v));
    *ppBackend = reinterpret_cast<ma_data_source*>(self);
    return MA_SUCCESS;
}

ma_result vorbis_backend_init(void* /*pUserData*/,
                              ma_read_proc onRead,
                              ma_seek_proc onSeek,
                              ma_tell_proc /*onTell*/,
                              void* pReadSeekTellUserData,
                              const ma_decoding_backend_config* /*pConfig*/,
                              const ma_allocation_callbacks* /*pAllocationCallbacks*/,
                              ma_data_source** ppBackend) {
    if (!onRead || !ppBackend) return MA_INVALID_ARGS;

    char magic[4] = {};
    size_t got = 0;
    if (onRead(pReadSeekTellUserData, magic, 4, &got) != MA_SUCCESS || got < 4 ||
        std::memcmp(magic, "OggS", 4) != 0) {
        return MA_INVALID_FILE;
    }

    std::vector<uint8_t> buf;
    if (onSeek && onSeek(pReadSeekTellUserData, 0, ma_seek_origin_start) == MA_SUCCESS) {
        buf.clear();
    } else {
        buf.insert(buf.end(), magic, magic + 4);
    }

    uint8_t chunk[16384];
    for (;;) {
        size_t chunk_read = 0;
        ma_result r = onRead(pReadSeekTellUserData, chunk, sizeof(chunk), &chunk_read);
        if (chunk_read > 0) {
            buf.insert(buf.end(), chunk, chunk + chunk_read);
        }
        if (r == MA_AT_END || chunk_read == 0) break;
        if (r != MA_SUCCESS) return r;
    }

    int err = 0;
    stb_vorbis* v = stb_vorbis_open_memory(buf.data(), static_cast<int>(buf.size()), &err, nullptr);
    if (!v) return MA_INVALID_FILE;

    return init_ds_from_stb(v, std::move(buf), ppBackend);
}

ma_result vorbis_backend_init_file(void* /*pUserData*/,
                                   const char* pFilePath,
                                   const ma_decoding_backend_config* /*pConfig*/,
                                   const ma_allocation_callbacks* /*pAllocationCallbacks*/,
                                   ma_data_source** ppBackend) {
    if (!pFilePath || !ppBackend) return MA_INVALID_ARGS;

    std::FILE* fp = std::fopen(pFilePath, "rb");
    if (!fp) return MA_DOES_NOT_EXIST;
    char magic[4] = {};
    size_t nr = std::fread(magic, 1, 4, fp);
    std::fclose(fp);
    if (nr < 4 || std::memcmp(magic, "OggS", 4) != 0) {
        return MA_INVALID_FILE;
    }

    int err = 0;
    stb_vorbis* v = stb_vorbis_open_filename(pFilePath, &err, nullptr);
    if (!v) return MA_INVALID_FILE;

    return init_ds_from_stb(v, {}, ppBackend);
}

ma_result vorbis_backend_init_memory(void* /*pUserData*/,
                                     const void* pData,
                                     size_t dataSize,
                                     const ma_decoding_backend_config* /*pConfig*/,
                                     const ma_allocation_callbacks* /*pAllocationCallbacks*/,
                                     ma_data_source** ppBackend) {
    if (!pData || dataSize < 4 || !ppBackend) return MA_INVALID_ARGS;
    if (std::memcmp(pData, "OggS", 4) != 0) return MA_INVALID_FILE;

    int err = 0;
    stb_vorbis* v = stb_vorbis_open_memory(static_cast<const unsigned char*>(pData),
                                           static_cast<int>(dataSize), &err, nullptr);
    if (!v) return MA_INVALID_FILE;

    return init_ds_from_stb(v, {}, ppBackend);
}

void vorbis_backend_uninit(void* /*pUserData*/,
                           ma_data_source* pBackend,
                           const ma_allocation_callbacks* /*pAllocationCallbacks*/) {
    if (!pBackend) return;
    auto* self = reinterpret_cast<MaslVorbisDataSource*>(pBackend);
    if (self->vorbis) {
        stb_vorbis_close(self->vorbis);
        self->vorbis = nullptr;
    }
    ma_data_source_uninit(&self->ds);
    delete self;
}

ma_decoding_backend_vtable make_vorbis_backend_vtable() noexcept {
    ma_decoding_backend_vtable vt{};
    vt.onInit       = vorbis_backend_init;
    vt.onInitFile   = vorbis_backend_init_file;
    vt.onInitMemory = vorbis_backend_init_memory;
    vt.onUninit     = vorbis_backend_uninit;
    return vt;
}
ma_decoding_backend_vtable g_vorbis_backend_vtable = make_vorbis_backend_vtable();

} // namespace

ma_decoding_backend_vtable* get_vorbis_backend_vtable() noexcept {
    return &g_vorbis_backend_vtable;
}

} // namespace masl
