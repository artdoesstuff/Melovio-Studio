# Wauvio Yune V4 Official Voicebanks (`2.11.0`)

This release pack contains the six official **WVB2** spectral-residual voicebanks (`.wvb`) for **Wauvio Vocal Yune V4** (`wauvio/vocal/v4.hpp`):

| File | Voice | Character |
|---|---|---|
| `yune.wvb` | Yune (夢音) | Bright, clear Japanese female singing voice |
| `akari.wvb` | Akari (灯) | Warm and luminous with stronger carrying formant |
| `itsuki.wvb` | Itsuki (樹) | Deep, resonant, smooth male voice |
| `koharu.wvb` | Koharu (小春) | Warm, punchy, expressive midrange |
| `mio.wvb` | Mio (澪) | Calm, warm, smooth and slightly darker |
| `reiha.wvb` | Reiha (玲羽) | Cool, crystalline, airy highs |

## Installation

Extract all `.wvb` files into the `yune-v4/voicebanks/` directory inside your `Wauvio-CPP` repository:

```
Wauvio-CPP/
└── wauvio/
    └── vocal/
        └── yune-v4/
            └── voicebanks/
                ├── yune.wvb
                ├── akari.wvb
                ├── itsuki.wvb
                ├── koharu.wvb
                ├── mio.wvb
                └── reiha.wvb
```

You can also place them in any custom folder and pass the full path directly to `wauvio::vocal::v4::make_voice()`.

## Quick Usage

```cpp
#include "wauvio/vocal/v4.hpp"
using namespace wauvio::vocal::v4;

int main() {
    Voice voice;
    std::string err;
    if (!make_voice("wauvio/vocal/yune-v4/voicebanks/yune.wvb", voice, &err)) {
        return 1;
    }

    Singer s(voice);
    s.set_tempo(128);
    s.note(64, 480, "さ");
    s.note(67, 480, "く");
    s.note(69, 960, "ら");
    s.save("out_v4.wav", 44100);
}
```

## Licensing

**IMPORTANT:** These `.wvb` voicebanks are proprietary assets governed exclusively by **`VOICEBANK_EULA.md`** (included in this archive). The `Wauvio-CPP` repository's GPL-3.0 license applies **only** to engine source code and does **not** apply to these voicebanks.
