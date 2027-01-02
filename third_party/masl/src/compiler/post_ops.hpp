#pragma once

// The names of the post-processing effects and their options, for .masl and .msscene alike.

#include "../ir/masl_ir.hpp"
#include <string>

namespace masl {

inline bool post_op_named(const std::string& name, PostOpType& out) noexcept {
    static constexpr struct { const char* name; PostOpType op; } kOps[] = {
        {"grain", PostOpType::Grain},
        {"posterize", PostOpType::Posterize},
        {"threshold", PostOpType::Threshold},
        {"chromatic_shift", PostOpType::ChromaticShift},
        {"blur", PostOpType::BoxBlur},
        {"letterbox", PostOpType::Letterbox},
        {"bloom", PostOpType::Bloom},
        {"vignette", PostOpType::Vignette},
        {"contrast", PostOpType::Contrast},
        {"zoom_blur", PostOpType::ZoomBlur},
        {"glitch", PostOpType::Glitch},
        {"grade", PostOpType::ColorGrade},
        {"halftone_post", PostOpType::HalftonePost},
        {"trail", PostOpType::Trail},
        {"refract", PostOpType::Refract},
        {"dof", PostOpType::DepthOfField},
        {"depth_glow", PostOpType::DepthGlow},
    };
    for (const auto& k : kOps) if (name == k.name) { out = k.op; return true; }
    return false;
}

/// Which of the four parameters an option is, or -1.
inline int post_param_named(PostOpType op_type, const std::string& key_name) noexcept {
    switch (op_type) {
        case PostOpType::Grain:
            if (key_name == "amount") return 0;
            if (key_name == "seed")   return 1;
            break;
        case PostOpType::Posterize:
            if (key_name == "levels") return 0;
            break;
        case PostOpType::Threshold:
            if (key_name == "threshold" || key_name == "cutoff") return 0;
            if (key_name == "softness") return 1;
            break;
        case PostOpType::ChromaticShift:
            if (key_name == "x") return 0;
            if (key_name == "y") return 1;
            break;
        case PostOpType::BoxBlur:
            if (key_name == "radius") return 0;
            break;
        case PostOpType::Letterbox:
            if (key_name == "aspect") return 0;
            break;
        case PostOpType::Bloom:
            if (key_name == "threshold") return 0;
            if (key_name == "intensity") return 1;
            if (key_name == "radius")    return 2;
            break;
        case PostOpType::Vignette:
            if (key_name == "strength") return 0;
            if (key_name == "exponent" || key_name == "power") return 1;
            break;
        case PostOpType::Contrast:
            if (key_name == "amount") return 0;
            break;
        case PostOpType::ZoomBlur:
            if (key_name == "strength" || key_name == "amount") return 0;
            if (key_name == "cx" || key_name == "x") return 1;
            if (key_name == "cy" || key_name == "y") return 2;
            break;
        case PostOpType::Glitch:
            if (key_name == "amount") return 0;
            if (key_name == "seed") return 1;
            if (key_name == "slices" || key_name == "bands") return 2;
            break;
        case PostOpType::ColorGrade:
            if (key_name == "sat" || key_name == "saturation") return 0;
            if (key_name == "hue") return 1;
            if (key_name == "contrast") return 2;
            if (key_name == "lift" || key_name == "brightness") return 3;
            break;
        case PostOpType::HalftonePost:
            if (key_name == "cell" || key_name == "size") return 0;
            if (key_name == "strength" || key_name == "amount") return 1;
            break;
        case PostOpType::Trail:
            if (key_name == "decay" || key_name == "amount") return 0;
            if (key_name == "zoom") return 1;
            if (key_name == "dx" || key_name == "x") return 2;
            if (key_name == "dy" || key_name == "y") return 3;
            break;
        case PostOpType::Refract:
            if (key_name == "strength" || key_name == "amount") return 0;
            if (key_name == "scale" || key_name == "cells") return 1;
            if (key_name == "seed") return 2;
            if (key_name == "mode") return 3;
            break;
        case PostOpType::DepthOfField:
            if (key_name == "focus") return 0;
            if (key_name == "range") return 1;
            if (key_name == "blur" || key_name == "radius") return 2;
            if (key_name == "fade") return 3;
            break;
        case PostOpType::DepthGlow:
            if (key_name == "strength" || key_name == "amount") return 0;
            if (key_name == "near") return 1;
            if (key_name == "far") return 2;
            if (key_name == "radius") return 3;
            break;
        case PostOpType::CustomShader:
            if (key_name == "p0") return 0;
            if (key_name == "p1") return 1;
            if (key_name == "p2") return 2;
            if (key_name == "p3") return 3;
            break;
    }
    return -1;
}

} // namespace masl
