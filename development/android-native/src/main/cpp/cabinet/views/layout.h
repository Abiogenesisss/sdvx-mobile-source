#pragma once

#include "graphics/render.h"

#include <RmlUi/Core.h>

namespace sdvx {

namespace view_detail {
inline constexpr Rect Screen{0, 0, Width, Height};
inline constexpr float HeaderTextY = 20;
} // namespace view_detail

inline Rect uiBounds(Rml::Element& element) {
    const auto origin = element.GetAbsoluteOffset();
    const auto size = element.GetBox().GetSize();
    return {origin.x, origin.y, size.x, size.y};
}

inline void uiPixels(Rml::Element& element, Rml::PropertyId property, float pixels) {
    const Rml::Property value{pixels, Rml::Unit::PX};
    const auto* current = element.GetLocalProperty(property);
    if (!current || *current != value) element.SetProperty(property, value);
}

} // namespace sdvx
