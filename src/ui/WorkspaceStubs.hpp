#pragma once

#include "../app/Dockspace.hpp"

#include <imgui.h>

namespace melovio::ui {

inline void renderStubWindow(const char* title, const char* phase_note) {
    if (ImGui::Begin(title)) {
        ImGui::TextDisabled("Melovio Studio — %s", phase_note);
    }
    ImGui::End();
}

inline void renderWorkspaceStubs(melovio::app::WorkspacePreset preset) {
    using P = melovio::app::WorkspacePreset;
    switch (preset) {
        case P::Arrange:
            renderStubWindow("Instrument & SF2 Browser", "442 Wauvio instruments & .sf2 banks (Phase 5)");
            renderStubWindow("Mixer", "Channel strips & master bus (Phase 5)");
            break;
        case P::Mix:
            renderStubWindow("Mixer", "Channel strips, aux sends & sidechain (Phase 5)");
            renderStubWindow("Insert FX Rack", "15 wauvio::fx processors + RT wrappers (Phase 5)");
            break;
        case P::VocalSynth:
            renderStubWindow("Vocal Synth Editor (Yune V3)", "Piano roll, lyrics/phonemes & pitch curves (Phase 3)");
            renderStubWindow("Vocal Expression Lanes", "13 Yune V3 Ch automation lanes (Phase 3)");
            renderStubWindow("Voicebank & Persona Inspector", "7 built-in voices, .wvc/.mvc banks & personas (Phase 3)");
            break;
        case P::VoiceCreator:
            renderStubWindow("Melovio Voice Creator (.mvc)", "Derived voice model sculptor & vowel space (Phase 3)");
            renderStubWindow("Voicebank & Persona Inspector", "Persona authoring & .mvc / .wvc export (Phase 3)");
            break;
        case P::SpectralMastering:
            renderStubWindow("Spectrogram & Waveform Editor", "GPU STFT spectrogram & sample editor (Phase 4)");
            renderStubWindow("Real-Time Analyzers", "Live FFT, Oscilloscope, Phase & BS.1770 LUFS (Phase 4)");
            renderStubWindow("Mastering Console", "6 wauvio::fx::master presets & loudness normalization (Phase 4)");
            break;
        case P::SoundDesign:
            renderStubWindow("SFX Designer Studio", "369 procedural SFX presets & Layered builder (Phase 5)");
            renderStubWindow("Procedural Composer & Genre Studio", "Song generator, .wcp banks & 96 genre presets (Phase 5)");
            break;
    }
}

} // namespace melovio::ui
