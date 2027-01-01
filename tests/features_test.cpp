// Unit tests for export metadata (WAV + watermark + FFmpeg), spectrogram zoom, and code editor model.
#include "check.hpp"
#include "dsp/StftWorker.hpp"
#include "engine/OfflineExporter.hpp"
#include "state/ProjectState.hpp"
#include "ui/CodeEditorModel.hpp"

#include <wauvio/core/watermark.hpp>
#include <wauvio/ext/files/converter.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace melovio::state;
using namespace melovio::engine;
using namespace melovio::dsp;
using namespace melovio::ui;

static const fs::path kDir = fs::temp_directory_path() / "melovio_features_test";

static std::string readAllBytes(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

static bool hasFourCcSubchunk(const std::string& bytes, const char id[4], const std::string& expected_val) {
    std::string needle(id, 4);
    std::size_t pos = 0u;
    while ((pos = bytes.find(needle, pos)) != std::string::npos) {
        if (pos + 8u <= bytes.size() && bytes.find(expected_val, pos + 8u) < pos + 8u + expected_val.size() + 4u)
            return true;
        ++pos;
    }
    return false;
}

static Project makeShortToneProject() {
    Project p;
    p.name = "Credit Test";
    auto a = std::make_shared<AudioAsset>();
    a->id = p.allocateId();
    a->display_name = "sine";
    a->sample_rate = 48000u;
    a->left.resize(24000u);
    a->right.resize(24000u);
    for (std::size_t i = 0u; i < a->left.size(); ++i) {
        const float s = 0.25f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / 48000.0f);
        a->left[i] = s;
        a->right[i] = s;
    }
    a->provenance = wauvio::PROVENANCE_COMPOSE;
    p.registerAsset(a);

    Track tr = p.makeTrack(TrackType::Audio, "Lead Synth");
    tr.clips.push_back({p.allocateId(), "clip1", a->id, 0.0, 0.5});
    p.tracks.push_back(std::move(tr));
    return p;
}

static ExportMetadata sampleMetadata() {
    ExportMetadata m;
    m.title = "Starlight Over KL";
    m.artist = "ArtDoesStuff";
    m.composer = "Yune Composer";
    m.album = "Neon Horizons";
    m.album_artist = "ArtDoesStuff";
    m.genre = "Electronic";
    m.year = "2027";
    m.track = "1/8";
    m.copyright = "(c) 2027 ArtDoesStuff";
    m.comment = "Mixed in Melovio Studio";
    return m;
}

static int wavExportPreservesWatermarkAndWritesCredits() {
    const Project p = makeShortToneProject();
    ExportOptions opts;
    opts.output_path = (kDir / "credited.wav").string();
    opts.bit_depth = 24;
    opts.sample_rate = 48000u;
    opts.metadata = sampleMetadata();

    std::string err;
    CHECK(OfflineExporter::exportSync(p, opts, nullptr, &err));

    // Wauvio watermark chunk + LIST/INFO must remain valid!
    const auto wm = wauvio::watermark::read_wav_metadata_file(opts.output_path);
    CHECK(wm.has_wauv_chunk && wm.crc_valid && wm.has_list_info);
    CHECK(!wm.software_name.empty());
    CHECK(wm.comment_sig.find("WAUVIO_SIG=") != std::string::npos);

    const std::string raw = readAllBytes(opts.output_path);
    CHECK(hasFourCcSubchunk(raw, "INAM", opts.metadata.title));
    CHECK(hasFourCcSubchunk(raw, "IART", opts.metadata.artist));
    CHECK(hasFourCcSubchunk(raw, "IMUS", opts.metadata.composer));
    CHECK(hasFourCcSubchunk(raw, "IPRD", opts.metadata.album));
    CHECK(hasFourCcSubchunk(raw, "IGNR", opts.metadata.genre));
    CHECK(hasFourCcSubchunk(raw, "ICRD", opts.metadata.year));
    CHECK(hasFourCcSubchunk(raw, "ITRK", opts.metadata.track));
    CHECK(hasFourCcSubchunk(raw, "ICOP", opts.metadata.copyright));
    CHECK(hasFourCcSubchunk(raw, "ISBJ", opts.metadata.comment));

    // Verify ID3v2.4 chunk frames
    CHECK(raw.find("id3 ") != std::string::npos);
    CHECK(raw.find("TIT2") != std::string::npos);
    CHECK(raw.find("TPE1") != std::string::npos);
    CHECK(raw.find("TCOM") != std::string::npos);
    CHECK(raw.find("TALB") != std::string::npos);
    CHECK(raw.find("TPE2") != std::string::npos);
    CHECK(raw.find("TCON") != std::string::npos);
    CHECK(raw.find("TDRC") != std::string::npos);
    CHECK(raw.find("TRCK") != std::string::npos);
    CHECK(raw.find("TCOP") != std::string::npos);
    CHECK(raw.find("COMM") != std::string::npos);
    return 0;
}

static int ffmpegExportsWriteCredits() {
    if (!wauvio::files::ffmpeg_available()) return 0; // Skip gracefully if FFmpeg absent
    const Project p = makeShortToneProject();
    for (const char* ext : {".flac", ".mp3"}) {
        ExportOptions opts;
        opts.output_path = (kDir / (std::string("credited") + ext)).string();
        opts.bit_depth = 24;
        opts.sample_rate = 48000u;
        opts.metadata = sampleMetadata();
        std::string err;
        CHECK(OfflineExporter::exportSync(p, opts, nullptr, &err));

        const fs::path probe_out = kDir / (std::string("probe") + ext + ".txt");
        const std::string cmd = "ffprobe -v quiet -show_entries format_tags -of default=noprint_wrappers=1 \"" +
                                opts.output_path + "\" > \"" + probe_out.string() + "\"";
        CHECK(std::system(cmd.c_str()) == 0);
        const std::string tags = readAllBytes(probe_out);
        CHECK(tags.find("Starlight Over KL") != std::string::npos);
        CHECK(tags.find("ArtDoesStuff") != std::string::npos);
        CHECK(tags.find("Yune Composer") != std::string::npos);
        CHECK(tags.find("Neon Horizons") != std::string::npos);
        CHECK(tags.find("Electronic") != std::string::npos);
        CHECK(tags.find("Mixed in Melovio Studio") != std::string::npos);
        CHECK(tags.find("WAUVIO_SIG") != std::string::npos);
    }
    return 0;
}

static int spectrogramZoomSlicesTimeAndFrequency() {
    AudioAsset asset;
    asset.id = 42u;
    asset.sample_rate = 48000u;
    const std::size_t n = 48000u;
    asset.left.resize(n);
    asset.right.resize(n);
    for (std::size_t i = 0u; i < n; ++i) {
        const float freq = (i < n / 2u) ? 440.0f : 4000.0f;
        const float s = 0.7f * std::sin(2.0f * 3.14159265f * freq * static_cast<float>(i) / 48000.0f);
        asset.left[i] = s;
        asset.right[i] = s;
    }

    auto luma = [](const SpectrogramImage& img) {
        double sum = 0.0;
        for (std::size_t i = 0u; i + 3u < img.rgba.size(); i += 4u)
            sum += img.rgba[i] + img.rgba[i + 1u] + img.rgba[i + 2u];
        return sum / static_cast<double>(std::max<std::size_t>(1u, img.width * img.height));
    };

    SpectrogramSettings base;
    base.fft_size = 2048;
    base.scale = FreqScale::Linear;
    base.max_width = 128;
    base.height = 128;
    base.min_freq_hz = 200.0;
    base.max_freq_hz = 1200.0;

    // First half has 440 Hz (bright in 200-1200 Hz band); second half has 4000 Hz (dark in 200-1200 Hz band)
    auto low_first = base;
    low_first.start_sample = 4000u;
    low_first.end_sample = 20000u;
    auto img_low_first = StftWorker::computeSync(asset, low_first);
    CHECK(img_low_first->start_sample == 4000u && img_low_first->end_sample == 20000u);
    CHECK(std::fabs(img_low_first->min_freq_hz - 200.0) < 0.5 && std::fabs(img_low_first->max_freq_hz - 1200.0) < 0.5);

    auto low_second = base;
    low_second.start_sample = 28000u;
    low_second.end_sample = 44000u;
    auto img_low_second = StftWorker::computeSync(asset, low_second);
    CHECK(luma(*img_low_first) > luma(*img_low_second) * 2.0);

    // In 3000-5000 Hz band, second half (4000 Hz) must be much brighter than first half
    auto high_second = low_second;
    high_second.min_freq_hz = 3000.0;
    high_second.max_freq_hz = 5000.0;
    auto img_high_second = StftWorker::computeSync(asset, high_second);
    CHECK(luma(*img_high_second) > luma(*img_low_second) * 2.0);
    return 0;
}

static int codeModelTokenizesAndCompletes() {
    // MASL 0.7.1 tokenization
    bool block = false;
    const auto m1 = tokenizeLine(CodeLanguage::Masl, "import \"shared.masl\" // comment", block);
    CHECK(!block && !m1.empty());
    CHECK(m1[0].kind == TokenKind::Keyword);
    CHECK(m1[1].kind == TokenKind::String);
    CHECK(m1[2].kind == TokenKind::Comment);

    const auto m2 = tokenizeLine(CodeLanguage::Masl, "shader_rect(0, 0, width, height, color: #48E8D2)", block);
    bool saw_fn = false, saw_color = false, saw_param = false, saw_builtin = false;
    for (const auto& t : m2) {
        if (t.kind == TokenKind::Function) saw_fn = true;
        if (t.kind == TokenKind::Color) saw_color = true;
        if (t.kind == TokenKind::Param) saw_param = true;
        if (t.kind == TokenKind::Builtin) saw_builtin = true;
    }
    CHECK(saw_fn && saw_color && saw_param && saw_builtin);

    // Multi-line block comment state
    const auto bc1 = tokenizeLine(CodeLanguage::Masl, "/* start", block);
    CHECK(block && bc1.size() == 1u && bc1[0].kind == TokenKind::Comment);
    const auto bc2 = tokenizeLine(CodeLanguage::Masl, "end */ let x = 4bars", block);
    CHECK(!block && bc2.size() >= 3u && bc2[0].kind == TokenKind::Comment);

    // Wauvio Score tokenization
    bool sblock = false;
    const auto s1 = tokenizeLine(CodeLanguage::WauvioScore, "Cmaj7/2 @mf !stac # hi", sblock);
    bool saw_chord = false, saw_dyn = false, saw_art = false, saw_scomment = false;
    for (const auto& t : s1) {
        if (t.kind == TokenKind::NoteChord) saw_chord = true;
        if (t.kind == TokenKind::Builtin) saw_dyn = true;
        if (t.kind == TokenKind::Control) saw_art = true;
        if (t.kind == TokenKind::Comment) saw_scomment = true;
    }
    CHECK(saw_chord && saw_dyn && saw_art && saw_scomment);

    // Autocomplete & cross-script symbols
    const std::string masl_src = "palette {\n  neon_cyan: #48E8D2\n}\nfn my_helper(x) { return x }\n";
    const auto syms = extractDeclaredSymbols(CodeLanguage::Masl, masl_src);
    CHECK(std::find(syms.begin(), syms.end(), "neon_cyan") != syms.end());
    CHECK(std::find(syms.begin(), syms.end(), "my_helper") != syms.end());

    const std::string cursor_buf = "let v = my_h";
    const auto comps = collectCompletions(CodeLanguage::Masl, cursor_buf, cursor_buf.size(), {"my_helper"});
    CHECK(!comps.empty() && comps[0].label == "my_helper");

    const std::string score_buf = "fx=rev";
    const auto scomps = collectCompletions(CodeLanguage::WauvioScore, score_buf, score_buf.size(), {}, {"RhodesMarkI"});
    CHECK(!scomps.empty() && scomps[0].label == "reverb");

    const std::string dyn_buf = "@";
    const auto dcomps = collectCompletions(CodeLanguage::WauvioScore, dyn_buf, dyn_buf.size());
    CHECK(dcomps.size() >= 6u);
    return 0;
}

static int ideHelpersAutoCloseAndIndent() {
    CHECK(matchingCloseChar('{') == '}');
    CHECK(matchingCloseChar('(') == ')');
    CHECK(matchingCloseChar('[') == ']');
    CHECK(matchingCloseChar('"') == '"');
    CHECK(matchingCloseChar('a') == '\0');

    CHECK(shouldAutoClose('{', "", 0u));
    CHECK(shouldAutoClose('(', "fn foo)", 6u));
    CHECK(shouldAutoClose('[', "let a = \n", 8u));
    CHECK(!shouldAutoClose('(', "foobar", 3u));  // before 'b'
    CHECK(shouldAutoClose('"', "let s = ", 8u));
    CHECK(!shouldAutoClose('"', "let s = \"", 9u));
    CHECK(!shouldAutoClose('"', "let s = \\", 9u));
    CHECK(!shouldAutoClose('"', "word", 4u));
    CHECK(!shouldAutoClose('"', "\"\"", 1u));

    // Multi-line indent (forward selection)
    const std::string src = "a\nb\nc";
    const auto ind1 = indentLines(src, 0, 5, 5, 4);
    CHECK(ind1.changed && ind1.text == "    a\n    b\n    c");
    CHECK(ind1.sel_start == 4 && ind1.sel_end == 17 && ind1.cursor == 17);

    // Multi-line indent ending right after newline excludes trailing line
    const auto ind2 = indentLines("a\nb\nc", 0, 4, 4, 4);
    CHECK(ind2.changed && ind2.text == "    a\n    b\nc");

    // Multi-line unindent (spaces + tabs)
    const auto un1 = unindentLines("    a\n\tb\n  c", 0, 12, 12, 4);
    CHECK(un1.changed && un1.text == "a\nb\nc");
    CHECK(un1.sel_start == 0 && un1.sel_end == 5 && un1.cursor == 5);

    // Single-line unindent with no selection
    const auto un2 = unindentLines("    hello\nworld", 6, 6, 6, 4);
    CHECK(un2.changed && un2.text == "hello\nworld");
    CHECK(un2.cursor == 2 && un2.sel_start == 2 && un2.sel_end == 2);

    // No-op unindent when line has no leading whitespace
    const auto un3 = unindentLines("plain", 2, 2, 2, 4);
    CHECK(!un3.changed && un3.text == "plain");
    return 0;
}

int main() {
    fs::create_directories(kDir);
    RUN(wavExportPreservesWatermarkAndWritesCredits);
    RUN(ffmpegExportsWriteCredits);
    RUN(spectrogramZoomSlicesTimeAndFrequency);
    RUN(codeModelTokenizesAndCompletes);
    RUN(ideHelpersAutoCloseAndIndent);
    std::error_code ec;
    fs::remove_all(kDir, ec);
    return 0;
}
