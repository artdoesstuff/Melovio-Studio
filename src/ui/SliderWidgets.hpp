#pragma once

#include <imgui.h>

namespace melovio::ui {

/// Horizontal slider where clicking edits the number directly and holding/dragging slides it.
bool sliderScalar(const char* label,
                  ImGuiDataType data_type,
                  void* p_data,
                  const void* p_min,
                  const void* p_max,
                  const char* format = nullptr,
                  ImGuiSliderFlags flags = 0);

bool sliderFloat(const char* label,
                 float* v,
                 float v_min,
                 float v_max,
                 const char* format = "%.3f",
                 ImGuiSliderFlags flags = 0);

bool sliderInt(const char* label,
               int* v,
               int v_min,
               int v_max,
               const char* format = "%d",
               ImGuiSliderFlags flags = 0);

/// Vertical slider where clicking opens a legible numeric input box and holding/dragging slides it.
bool vSliderScalar(const char* label,
                   const ImVec2& size,
                   ImGuiDataType data_type,
                   void* p_data,
                   const void* p_min,
                   const void* p_max,
                   const char* format = nullptr,
                   ImGuiSliderFlags flags = 0);

bool vSliderFloat(const char* label,
                  const ImVec2& size,
                  float* v,
                  float v_min,
                  float v_max,
                  const char* format = "%.3f",
                  ImGuiSliderFlags flags = 0);

} // namespace melovio::ui
