#include <oblo/ui/layout.hpp>
#include <oblo/ui/layout_impl.hpp>

#include <oblo/core/allocation_helpers.hpp>
#include <oblo/core/debug.hpp>
#include <oblo/core/string/cstring_view.hpp>
#include <oblo/core/string/hashed_string_view.hpp>
#include <oblo/core/string/utf.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/math/constants.hpp>
#include <oblo/math/float.hpp>
#include <oblo/ui/font.hpp>

#include <freetype/freetype.h>

#include <cmath>
#include <limits>
#include <utility>

namespace oblo::ui
{
    namespace
    {
        f32 resolve_axis_size(const sizing& s, f32 content, f32 parentSize)
        {
            switch (s.kind)
            {
            case sizing_kind::fixed:
                return max(s.sizing.fixed.size, 0.f);
            case sizing_kind::percentage:
                return parentSize * s.sizing.percentage.size;
            case sizing_kind::fit: {
                const f32 minSize = max(s.sizing.fit.min, 0.f);
                const f32 maxSize = s.sizing.fit.max <= 0.f ? std::numeric_limits<f32>::max() : s.sizing.fit.max;
                return min(maxSize, max(content, minSize));
            }
            case sizing_kind::fill:
                // While measuring a fit parent, parentSize is 0 and the element contributes its
                // content size; once resolved it stretches to the parent's inner extent.
                return parentSize > 0.f ? parentSize : content;
            default:
                return 0.f;
            }
        }

        constexpr f32 ease_out_bounce(f32 x)
        {
            constexpr f32 n1 = 7.5625f;
            constexpr f32 d1 = 2.75f;

            if (x < 1.f / d1)
            {
                return n1 * x * x;
            }
            else if (x < 2.f / d1)
            {
                const f32 x2 = x - 1.5f / d1;
                return n1 * x2 * x2 + 0.75f;
            }
            else if (x < 2.5f / d1)
            {
                const f32 x2 = x - 2.25f / d1;
                return n1 * x2 * x2 + 0.9375f;
            }
            else
            {
                const f32 x2 = x - 2.625f / d1;
                return n1 * x2 * x2 + 0.984375f;
            }
        }

        bool has_animation(const animation_config& cfg)
        {
            return !cfg.properties.is_empty();
        }

        vec2 apply_size_override(const layout_element& el, animation_properties active, vec2 resolved)
        {
            vec2 out = resolved;

            if (el.hasAnimated)
            {
                if (active.contains(animation_property::width))
                {
                    out.x = el.animated.boundingBox.width;
                }

                if (active.contains(animation_property::height))
                {
                    out.y = el.animated.boundingBox.height;
                }
            }

            return out;
        }

        rect effective_rect_of(const layout_element& el, animation_properties active)
        {
            if (!el.hasAnimated)
            {
                return el.effectiveRect;
            }

            rect r = el.effectiveRect;

            if (active.contains(animation_property::x))
            {
                r.x = el.animated.boundingBox.x;
            }

            if (active.contains(animation_property::y))
            {
                r.y = el.animated.boundingBox.y;
            }

            if (active.contains(animation_property::width))
            {
                r.width = el.animated.boundingBox.width;
            }

            if (active.contains(animation_property::height))
            {
                r.height = el.animated.boundingBox.height;
            }

            return r;
        }

        void remeasure_contents(layout_state& state)
        {
            auto& elements = state.elements;

            // Reverse declaration order is post-order (parents are always declared
            // before their children), so children are remeasured before parents.
            for (u32 i = elements.size32(); i-- > 0;)
            {
                auto& element = elements[i];

                if (element.kind != layout_element_kind::container || element.firstChild == invalid_index)
                {
                    continue;
                }

                const container_layout_data& desc = element.data.container;

                // Recompute content from the effective child sizes (animated where
                // width/height are actively interpolating, target otherwise).
                // Percentage axes contribute 0, matching end_container where they
                // are still 0 at declare time and must not drive fit parents.
                f32 main = 0.f;
                f32 cross = 0.f;
                u32 childCount = 0;

                const bool isHorizontal = desc.direction == layout_direction::left_to_right;

                for (u32 child = element.firstChild; child != invalid_index; child = elements[child].nextSibling)
                {
                    const auto& childEl = elements[child];

                    if (childEl.isFloating)
                    {
                        continue;
                    }

                    // The child's contentSize was already remeasured bottom-up
                    // (reverse declaration order), so fit children report their
                    // effective size here. Fixed sizes resolve to their declared
                    // size, percentage axes resolve to 0 and must not drive fit
                    // parents.
                    f32 effW = resolve_axis_size(childEl.width, childEl.contentSize.x, 0.f);
                    f32 effH = resolve_axis_size(childEl.height, childEl.contentSize.y, 0.f);

                    if (childEl.hasAnimated)
                    {
                        const animation_properties active = state.animations.get_active_properties(childEl.elementId);

                        if (active.contains(animation_property::width))
                        {
                            effW = childEl.animated.boundingBox.width;
                        }

                        if (active.contains(animation_property::height))
                        {
                            effH = childEl.animated.boundingBox.height;
                        }
                    }

                    if (isHorizontal)
                    {
                        if (childEl.width.kind != sizing_kind::percentage)
                        {
                            main += effW;
                        }

                        if (childEl.height.kind != sizing_kind::percentage)
                        {
                            cross = max(cross, effH);
                        }
                    }
                    else
                    {
                        if (childEl.height.kind != sizing_kind::percentage)
                        {
                            main += effH;
                        }

                        if (childEl.width.kind != sizing_kind::percentage)
                        {
                            cross = max(cross, effW);
                        }
                    }

                    ++childCount;
                }

                if (childCount > 1)
                {
                    main += (childCount - 1) * desc.childGap;
                }

                const f32 mainPadding =
                    isHorizontal ? desc.padding.left + desc.padding.right : desc.padding.top + desc.padding.bottom;
                const f32 crossPadding =
                    isHorizontal ? desc.padding.top + desc.padding.bottom : desc.padding.left + desc.padding.right;

                main += mainPadding;
                cross += crossPadding;

                element.contentSize = isHorizontal ? vec2{main, cross} : vec2{cross, main};
            }
        }

        vec2 measure_text(font_cache& fonts, font_id primaryFont, u16 fontSize, span<const shaped_glyph> glyphs)
        {
            const FT_Face primaryFace = fonts.find_font(primaryFont);
            if (!primaryFace)
            {
                return {};
            }

            if (fonts.fonts[primaryFont.value - 1].currentPixelSize != fontSize)
            {
                FT_Set_Pixel_Sizes(primaryFace, 0, fontSize);
                fonts.fonts[primaryFont.value - 1].currentPixelSize = fontSize;
            }

            const f32 height = f32(primaryFace->size->metrics.height >> 6);
            f32 width = 0.f;

            for (const shaped_glyph& sg : glyphs)
            {
                const FT_Face face = fonts.find_font(sg.font);
                if (!face)
                {
                    continue;
                }

                const auto glyph = fonts.get_or_add_glyph({sg.font, fontSize, sg.glyphIndex}, face);

                if (!glyph)
                {
                    continue;
                }

                width += glyph->advanceX;
            }

            return {width, height};
        }

        span<const shaped_glyph> text_to_glyphs(
            bump_allocator& allocator, const font_cache& fonts, font_id primaryFont, color col, string_view text)
        {
            if (text.empty() || !primaryFont)
            {
                return {};
            }

            const span glyphs = allocate_n_span<shaped_glyph>(allocator, text.size());

            usize actualCount = 0;

            for (const char *it = text.data(), *end = text.data() + text.size(); it != end;)
            {
                const FT_ULong codepoint = utf8_next_codepoint(&it);

                const resolved_codepoint resolved = fonts.resolve_codepoint(primaryFont, u32(codepoint));

                if (resolved.glyphIndex == 0)
                {
                    continue;
                }

                glyphs[actualCount] = {resolved.glyphIndex, resolved.font, col};
                ++actualCount;
            }

            return glyphs.subspan(0, actualCount);
        }

        span<const shaped_glyph> spans_to_glyphs(
            bump_allocator& allocator, const font_cache& fonts, font_id defaultFont, span<const text_span> spans)
        {
            usize totalBytes = 0;
            for (const text_span& s : spans)
            {
                totalBytes += s.text.size();
            }

            if (totalBytes == 0 || !defaultFont)
            {
                return {};
            }

            const span glyphs = allocate_n_span<shaped_glyph>(allocator, totalBytes);
            usize actualCount = 0;

            for (const text_span& s : spans)
            {
                const font_id spanFont = s.font ? s.font : defaultFont;
                for (const char *it = s.text.data(), *end = s.text.data() + s.text.size(); it != end;)
                {
                    const FT_ULong codepoint = utf8_next_codepoint(&it);
                    const resolved_codepoint resolved = fonts.resolve_codepoint(spanFont, u32(codepoint));

                    if (resolved.glyphIndex == 0)
                    {
                        continue;
                    }

                    glyphs[actualCount] = {resolved.glyphIndex, resolved.font, s.color};
                    ++actualCount;
                }
            }

            return glyphs.subspan(0, actualCount);
        }

        rect intersect_rects(const rect& a, const rect& b)
        {
            const f32 minX = max(a.x, b.x);
            const f32 minY = max(a.y, b.y);
            const f32 maxX = min(a.x + a.width, b.x + b.width);
            const f32 maxY = min(a.y + a.height, b.y + b.height);
            return {minX, minY, max(0.f, maxX - minX), max(0.f, maxY - minY)};
        }

        void resolve_element(layout_state& state,
            u32 index,
            vec2 parentOrigin,
            vec2 parentInnerSize,
            f32 mainCursor,
            layout_direction parentDirection,
            bool feedAnimations,
            bool applyAnimated,
            const rect* inheritedClip = nullptr,
            f32 mainFillSizeOverride = -1.f)
        {
            auto& elements = state.elements;
            auto& element = elements[index];

            // Percentage sizing is resolved against the parent's inner size (the parent's
            // padding has already been removed). Along the main axis, fill sizing uses the
            // remaining space shared across fill siblings (when computed by the parent).
            const f32 availW =
                (parentDirection == layout_direction::left_to_right && element.width.kind == sizing_kind::fill)
                ? (mainFillSizeOverride >= 0.f ? mainFillSizeOverride : max(parentInnerSize.x - mainCursor, 0.f))
                : parentInnerSize.x;
            const f32 availH =
                (parentDirection == layout_direction::top_to_bottom && element.height.kind == sizing_kind::fill)
                ? (mainFillSizeOverride >= 0.f ? mainFillSizeOverride : max(parentInnerSize.y - mainCursor, 0.f))
                : parentInnerSize.y;
            const vec2 resolved{
                resolve_axis_size(element.width, element.contentSize.x, availW),
                resolve_axis_size(element.height, element.contentSize.y, availH),
            };

            vec2 flowPos = parentOrigin;

            if (parentDirection == layout_direction::left_to_right)
            {
                flowPos.x += mainCursor;
            }
            else
            {
                flowPos.y += mainCursor;
            }

            vec2 size = resolved;
            vec2 pos = flowPos;

            if (applyAnimated && element.hasAnimated)
            {
                const animation_properties active = state.animations.get_active_properties(element.elementId);

                size = apply_size_override(element, active, resolved);

                if (active.contains(animation_property::x))
                {
                    pos.x = element.animated.boundingBox.x;
                }

                if (active.contains(animation_property::y))
                {
                    pos.y = element.animated.boundingBox.y;
                }
            }

            element.effectiveRect = {pos.x, pos.y, size.x, size.y};

            const bool ignoreClip = element.kind == layout_element_kind::container && element.isFloating &&
                element.data.container.floating.ignoreParentClip;

            if (inheritedClip && !ignoreClip)
            {
                element.clipRect = *inheritedClip;
                element.hasClipRect = true;
            }
            else
            {
                element.clipRect = {};
                element.hasClipRect = false;
            }

            // Feed the animation system, parents before children. The parent origin
            // must be the parent's absolute position so relative movement can be
            // distinguished from parent movement.
            if (feedAnimations && element.elementId != layout_id{} && element.kind == layout_element_kind::container &&
                has_animation(element.data.container.animation))
            {
                const animated_values target{
                    .boundingBox = element.effectiveRect,
                    .backgroundColor = element.data.container.backgroundColor,
                    .cornerRadius = element.data.container.cornerRadius,
                };

                const layout_id parentId =
                    element.parentIndex != invalid_index ? elements[element.parentIndex].elementId : layout_id{};

                const vec2 parentPos = element.parentIndex != invalid_index
                    ? elements[element.parentIndex].effectiveRect.position()
                    : vec2{};

                if (const auto* const animatedValues = update_element(state,
                        element.elementId,
                        parentId,
                        parentPos,
                        target,
                        element.data.container.animation))
                {
                    element.animated = *animatedValues;
                    element.hasAnimated = true;
                }
                else
                {
                    element.hasAnimated = false;
                }
            }

            if (element.kind == layout_element_kind::container && element.firstChild != invalid_index)
            {
                const container_layout_data& desc = element.data.container;

                // Position the children along this element's layout axis, inset by this
                // element's padding. The padding offsets the children, not the element itself.
                const vec2 innerSize = {
                    max(size.x - desc.padding.left - desc.padding.right, 0.f),
                    max(size.y - desc.padding.top - desc.padding.bottom, 0.f),
                };

                const vec2 childOrigin =
                    element.effectiveRect.position() + vec2{desc.padding.left, desc.padding.top} - desc.scrollOffset;

                const bool isHorizontal = desc.direction == layout_direction::left_to_right;

                const rect* childClip = element.hasClipRect ? &element.clipRect : nullptr;
                rect combinedClip{};

                if (desc.clipChildren)
                {
                    combinedClip = element.hasClipRect ? intersect_rects(element.clipRect, element.effectiveRect)
                                                       : element.effectiveRect;
                    childClip = &combinedClip;
                }

                // Resolve each child's final size against this element's inner size. Percentage
                // children are still 0 in effectiveRect at this point (they get expanded later, in
                // resolve_element), so they must be resolved here to measure and align correctly.
                // In the animated pass the resolved size is overridden with the current
                // interpolated size for actively animating axes, so siblings and
                // alignment follow what is actually rendered.
                auto resolveChildSize = [&](u32 child) -> vec2
                {
                    OBLO_ASSERT(element.kind == layout_element_kind::container);

                    const auto& cd = elements[child];

                    vec2 resolved{
                        resolve_axis_size(cd.width, elements[child].contentSize.x, innerSize.x),
                        resolve_axis_size(cd.height, elements[child].contentSize.y, innerSize.y),
                    };

                    if (applyAnimated && cd.hasAnimated)
                    {
                        const animation_properties active = state.animations.get_active_properties(cd.elementId);
                        resolved = apply_size_override(cd, active, resolved);
                    }

                    return resolved;
                };

                // Measure the children's content extent along the main axis so the group can be aligned as a whole
                // and fill children share only the space left after non-fill siblings and gaps.
                f32 contentMain = 0.f;
                f32 nonFillMain = 0.f;
                u32 childCount = 0;
                u32 fillCount = 0;

                dynamic_array<u32> floatingChildren;

                for (u32 child = element.firstChild; child != invalid_index; child = elements[child].nextSibling)
                {
                    // Floating children are placed at an absolute position after the flow pass.
                    if (elements[child].isFloating)
                    {
                        floatingChildren.push_back(child);
                        continue;
                    }

                    const auto& cd = elements[child];
                    const bool isMainFill =
                        isHorizontal ? (cd.width.kind == sizing_kind::fill) : (cd.height.kind == sizing_kind::fill);

                    if (isMainFill)
                    {
                        ++fillCount;
                    }
                    else
                    {
                        const vec2 childSize = resolveChildSize(child);
                        const f32 childMain = isHorizontal ? childSize.x : childSize.y;
                        nonFillMain += childMain;
                        contentMain += childMain;
                    }

                    ++childCount;
                }

                const f32 totalGaps = childCount > 1 ? (childCount - 1) * desc.childGap : 0.f;
                nonFillMain += totalGaps;
                contentMain += totalGaps;

                // On-axis alignment: shift the whole child group along the main axis.
                const f32 innerMain = isHorizontal ? innerSize.x : innerSize.y;
                const f32 fillShare = fillCount > 0 ? max(0.f, (innerMain - nonFillMain) / f32(fillCount)) : 0.f;
                if (fillCount > 0)
                {
                    contentMain = nonFillMain + fillShare * f32(fillCount);
                }
                const f32 extraSpace = max(0.f, innerMain - contentMain);

                f32 mainOffset = 0.f;

                if (isHorizontal)
                {
                    switch (desc.alignment.x)
                    {
                    case alignment_x::center:
                        mainOffset = extraSpace * 0.5f;
                        break;
                    case alignment_x::right:
                        mainOffset = extraSpace;
                        break;
                    default:
                        break;
                    }
                }
                else
                {
                    switch (desc.alignment.y)
                    {
                    case alignment_y::center:
                        mainOffset = extraSpace * 0.5f;
                        break;
                    case alignment_y::bottom:
                        mainOffset = extraSpace;
                        break;
                    default:
                        break;
                    }
                }

                f32 cursor = mainOffset;

                for (u32 child = element.firstChild; child != invalid_index; child = elements[child].nextSibling)
                {
                    if (elements[child].isFloating)
                    {
                        continue;
                    }

                    const auto& cd = elements[child];
                    const bool isMainFill =
                        isHorizontal ? (cd.width.kind == sizing_kind::fill) : (cd.height.kind == sizing_kind::fill);
                    const vec2 childSize = resolveChildSize(child);
                    const f32 childMain = isMainFill ? fillShare : (isHorizontal ? childSize.x : childSize.y);
                    const f32 childCross = isHorizontal ? childSize.y : childSize.x;

                    // Cross-axis alignment: shift each child along the cross axis independently.
                    const f32 innerCross = isHorizontal ? innerSize.y : innerSize.x;
                    const f32 whiteSpace = max(0.f, innerCross - childCross);

                    f32 crossOffset = 0.f;

                    if (isHorizontal)
                    {
                        switch (desc.alignment.y)
                        {
                        case alignment_y::center:
                            crossOffset = whiteSpace * 0.5f;
                            break;
                        case alignment_y::bottom:
                            crossOffset = whiteSpace;
                            break;
                        default:
                            break;
                        }
                    }
                    else
                    {
                        switch (desc.alignment.x)
                        {
                        case alignment_x::center:
                            crossOffset = whiteSpace * 0.5f;
                            break;
                        case alignment_x::right:
                            crossOffset = whiteSpace;
                            break;
                        default:
                            break;
                        }
                    }

                    vec2 childOriginForChild = childOrigin;

                    if (isHorizontal)
                    {
                        childOriginForChild.y += crossOffset;
                    }
                    else
                    {
                        childOriginForChild.x += crossOffset;
                    }

                    resolve_element(state,
                        child,
                        childOriginForChild,
                        innerSize,
                        cursor,
                        desc.direction,
                        feedAnimations,
                        applyAnimated,
                        childClip,
                        isMainFill ? fillShare : -1.f);

                    cursor += childMain + desc.childGap;
                }

                // Floating children: lay them out normally for sizing, then relocate the whole
                // subtree to an absolute position anchored to another element. They don't affect
                // this element's flow because they were skipped above.
                for (const u32 child : floatingChildren)
                {
                    auto& floatingEl = elements[child];

                    // Only containers carry a floating_config; text leaves fall back to the
                    // defaults (anchor to parent, top-left alignment).
                    floating_config fc{};
                    layout_direction childDirection = layout_direction::left_to_right;

                    if (floatingEl.kind == layout_element_kind::container)
                    {
                        fc = floatingEl.data.container.floating;
                        childDirection = floatingEl.data.container.direction;
                    }

                    rect anchorRect{};

                    if (fc.anchorToViewport)
                    {
                        anchorRect = {0.f, 0.f, state.layoutSize.x, state.layoutSize.y};
                    }
                    else
                    {
                        const layout_element* anchor = nullptr;

                        if (fc.anchorId != layout_id{})
                        {
                            anchor = find_element(state, fc.anchorId);
                        }

                        if (!anchor)
                        {
                            anchor = &element;
                        }

                        const animation_properties active = state.animations.get_active_properties(anchor->elementId);
                        anchorRect = applyAnimated ? effective_rect_of(*anchor, active) : anchor->effectiveRect;
                    }

                    const auto attachX = [](alignment_x ax, f32 size) OBLO_FORCEINLINE_LAMBDA
                    { return ax == alignment_x::center ? size * 0.5f : (ax == alignment_x::right ? size : 0.f); };

                    const auto attachY = [](alignment_y ay, f32 size) OBLO_FORCEINLINE_LAMBDA
                    { return ay == alignment_y::center ? size * 0.5f : (ay == alignment_y::bottom ? size : 0.f); };

                    const f32 ax = anchorRect.x + attachX(fc.anchorPoint.x, anchorRect.width);
                    const f32 ay = anchorRect.y + attachY(fc.anchorPoint.y, anchorRect.height);

                    const vec2 selfSize = resolveChildSize(child);

                    const f32 sx = attachX(fc.selfPoint.x, selfSize.x);
                    const f32 sy = attachY(fc.selfPoint.y, selfSize.y);

                    vec2 origin{ax - sx + fc.offset.x, ay - sy + fc.offset.y};

                    if (fc.layer == draw_layer::popup || fc.layer == draw_layer::tooltip ||
                        (fc.ignoreParentClip &&
                            (floatingEl.zOrder.layer == draw_layer::popup ||
                                floatingEl.zOrder.layer == draw_layer::tooltip)))
                    {
                        const f32 maxX = max(0.f, state.layoutSize.x - selfSize.x);
                        const f32 maxY = max(0.f, state.layoutSize.y - selfSize.y);
                        origin.x = min(max(origin.x, 0.f), maxX);
                        origin.y = min(max(origin.y, 0.f), maxY);
                    }

                    resolve_element(state,
                        child,
                        origin,
                        innerSize,
                        0.f,
                        childDirection,
                        feedAnimations,
                        applyAnimated,
                        childClip);
                }
            }
        }

        void interpolate(const animated_values& initial,
            const animated_values& target,
            f32 u,
            animation_properties active,
            animated_values& out)
        {
            const auto lerpF = [](f32 a, f32 b, f32 u) OBLO_FORCEINLINE_LAMBDA { return a + (b - a) * u; };

            if (active.contains(animation_property::x))
            {
                out.boundingBox.x = lerpF(initial.boundingBox.x, target.boundingBox.x, u);
            }

            if (active.contains(animation_property::y))
            {
                out.boundingBox.y = lerpF(initial.boundingBox.y, target.boundingBox.y, u);
            }

            if (active.contains(animation_property::width))
            {
                out.boundingBox.width = lerpF(initial.boundingBox.width, target.boundingBox.width, u);
            }

            if (active.contains(animation_property::height))
            {
                out.boundingBox.height = lerpF(initial.boundingBox.height, target.boundingBox.height, u);
            }

            if (active.contains(animation_property::background_color))
            {
                out.backgroundColor = {
                    lerpF(initial.backgroundColor.r, target.backgroundColor.r, u),
                    lerpF(initial.backgroundColor.g, target.backgroundColor.g, u),
                    lerpF(initial.backgroundColor.b, target.backgroundColor.b, u),
                    lerpF(initial.backgroundColor.a, target.backgroundColor.a, u),
                };
            }

            if (active.contains(animation_property::overlay_color))
            {
                out.overlayColor = {
                    lerpF(initial.overlayColor.r, target.overlayColor.r, u),
                    lerpF(initial.overlayColor.g, target.overlayColor.g, u),
                    lerpF(initial.overlayColor.b, target.overlayColor.b, u),
                    lerpF(initial.overlayColor.a, target.overlayColor.a, u),
                };
            }

            if (active.contains(animation_property::corner_radius))
            {
                out.cornerRadius = {
                    lerpF(initial.cornerRadius.x, target.cornerRadius.x, u),
                    lerpF(initial.cornerRadius.y, target.cornerRadius.y, u),
                    lerpF(initial.cornerRadius.z, target.cornerRadius.z, u),
                    lerpF(initial.cornerRadius.w, target.cornerRadius.w, u),
                };
            }
        }

        void finalize_append_child(layout_state& state, u32 parentIndex, u32 index)
        {
            if (parentIndex != invalid_index)
            {
                auto& parent = state.elements[parentIndex];

                if (parent.firstChild == invalid_index)
                {
                    parent.firstChild = index;
                }
                else
                {
                    state.elements[parent.lastChild].nextSibling = index;
                }

                parent.lastChild = index;
            }
        }

        hashed_string_view store_text(bump_allocator& allocator, hashed_string_view text)
        {
            byte* const ptr = allocator.allocate(text.size(), 1u);
            char* const buf = new (ptr) char[text.size()];
            std::memcpy(buf, text.data(), text.size());
            return {string_view{buf, text.size()}, text.hash()};
        }
    }

    f32 ease(easing_function fn, f32 t)
    {
        /// @see https://easings.net/ https://github.com/ai/easings.net
        const f32 x = min(max(t, 0.f), 1.f);

        switch (fn)
        {
        case easing_function::linear:
            return x;
        case easing_function::ease_in:
            return x * x * x;
        case easing_function::ease_out:
            return 1.f - std::pow(1.f - x, 3.f);
        case easing_function::ease_in_out:
            return x < 0.5f ? 4.f * x * x * x : 1.f - std::pow(-2.f * x + 2.f, 3.f) / 2.f;
        case easing_function::ease_in_back:
            return 2.70158f * x * x * x - 1.70158f * x * x;
        case easing_function::ease_out_back:
            return 1.f + 2.70158f * std::pow(x - 1.f, 3.f) + 1.70158f * std::pow(x - 1.f, 2.f);
        case easing_function::ease_out_elastic:
            if (x == 0.f)
            {
                return 0.f;
            }
            else if (x == 1.f)
            {
                return 1.f;
            }
            else
            {
                constexpr f32 c4 = 2.f * pi / 3.f;
                return std::pow(2.f, -10.f * x) * std::sin((x * 10.f - 0.75f) * c4) + 1.f;
            }
        case easing_function::ease_out_bounce:
            return ease_out_bounce(x);
        default:
            return x;
        }
    }

    layout_state* create_state()
    {
        allocator* const allocator = get_global_allocator();

        auto* const memory = allocator->allocate(sizeof(layout_state), alignof(layout_state));

        if (!memory)
        {
            return nullptr;
        }

        layout_state* const state = new (memory) layout_state{};
        state->fonts = &state->ownedFonts;
        state->ownsFonts = true;

        if (!state->ownedFonts.init())
        {
            destroy_state(state);
            return nullptr;
        }

        return state;
    }

    layout_state* create_state_with_shared_fonts(font_cache& sharedFonts)
    {
        allocator* const allocator = get_global_allocator();
        auto* const memory = allocator->allocate(sizeof(layout_state), alignof(layout_state));

        if (!memory)
        {
            return nullptr;
        }

        layout_state* const state = new (memory) layout_state{};
        state->fonts = &sharedFonts;
        state->ownsFonts = false;
        return state;
    }

    void destroy_state(layout_state* state)
    {
        if (state)
        {
            if (state->ownsFonts)
            {
                state->ownedFonts.shutdown();
            }

            state->~layout_state();

            allocator* const allocator = get_global_allocator();
            allocator->deallocate(reinterpret_cast<byte*>(state), sizeof(layout_state), alignof(layout_state));
        }
    }

    expected<font_id> load_font_from_file(layout_state& state, cstring_view path)
    {
        return state.fonts->load_font_from_file(path);
    }

    expected<font_id> load_font_from_memory(layout_state& state, span<const byte> data)
    {
        return state.fonts->load_font_from_memory(data);
    }

    void begin_container(layout_state& state, const container_descriptor& desc)
    {
        auto& elements = state.elements;

        const u32 parentIndex =
            state.openContainerIdxStack.empty() ? invalid_index : state.openContainerIdxStack.back();

        const u32 index = elements.size32();

        auto& element = elements.push_back_default();
        element.transformIndex = state.transformStack.empty() ? 0u : state.transformStack.back();

        element.kind = layout_element_kind::container;
        element.elementId = desc.elementId;
        element.parentIndex = parentIndex;

        element.width = desc.width;
        element.height = desc.height;

        element.data.container = {
            .backgroundColor = desc.backgroundColor,
            .cornerRadius = desc.cornerRadius,
            .borderColor = desc.borderColor,
            .borderWidth = desc.borderWidth,
            .childGap = desc.childGap,
            .padding = desc.padding,
            .animation = desc.animation,
            .floating = desc.floating,
            .scrollOffset = desc.scrollOffset,
            .alignment = desc.alignment,
            .direction = desc.direction,
            .isFloating = desc.isFloating,
            .clipChildren = desc.clipChildren,
        };

        // A floating element is positioned absolutely (its parent skips it from the flow) and
        // draws on top. Its in-flow descendants stay within its layer (they inherit the parent's
        // accumulated zIndex) so the whole subtree renders above the normal flow.
        //
        // Crucially, a floating element opens a new layer strictly *above* its parent: it adds its
        // own zIndex on top of the parent's accumulated zIndex. This prevents a non-floating
        // descendant of a floating ancestor (e.g. a combo box living inside a floating tool window)
        // from inheriting a zIndex larger than its own floating child and wrongly covering it.
        element.isFloating = desc.isFloating;

        const z_order parentZ = parentIndex != invalid_index ? elements[parentIndex].zOrder : z_order{};

        if (desc.isFloating)
        {
            if (desc.floating.layer == draw_layer::inherit)
            {
                const u16 step = desc.floating.localOffset > 0 ? desc.floating.localOffset : u16{1};
                element.zOrder = {
                    .layer = parentZ.layer,
                    .group = parentZ.group,
                    .local = u16(parentZ.local + step),
                };
            }
            else
            {
                element.zOrder = {
                    .layer = desc.floating.layer,
                    .group = desc.floating.layerGroup,
                    .local = desc.floating.localOffset,
                };
            }
        }
        else
        {
            element.zOrder = parentZ;
        }

        finalize_append_child(state, parentIndex, index);

        state.openContainerIdxStack.push_back(index);
    }

    void end_container(layout_state& state)
    {
        OBLO_ASSERT(!state.openContainerIdxStack.empty());

        if (state.openContainerIdxStack.empty())
        {
            return;
        }

        const u32 index = state.openContainerIdxStack.back();
        state.openContainerIdxStack.pop_back();

        auto& elements = state.elements;
        auto& element = elements[index];

        const container_layout_data& desc = element.data.container;

        // Post-order: the children have already been measured, so the content size can be
        // accumulated. Percentage children contribute 0 here; they are expanded against
        // this element's size later, in resolve_element.
        f32 main = 0.f;
        f32 cross = 0.f;
        u32 childCount = 0;

        for (u32 child = element.firstChild; child != invalid_index; child = elements[child].nextSibling)
        {
            // Floating children don't take up space in their parent's flow.
            if (elements[child].isFloating)
            {
                continue;
            }

            const vec2 childSize = elements[child].effectiveRect.size();

            if (desc.direction == layout_direction::left_to_right)
            {
                main += childSize.x;
                cross = max(cross, childSize.y);
            }
            else
            {
                main += childSize.y;
                cross = max(cross, childSize.x);
            }

            ++childCount;
        }

        if (childCount > 1)
        {
            main += (childCount - 1) * desc.childGap;
        }

        const f32 mainPadding = desc.direction == layout_direction::left_to_right
            ? desc.padding.left + desc.padding.right
            : desc.padding.top + desc.padding.bottom;
        const f32 crossPadding = desc.direction == layout_direction::left_to_right
            ? desc.padding.top + desc.padding.bottom
            : desc.padding.left + desc.padding.right;

        main += mainPadding;
        cross += crossPadding;

        element.contentSize = desc.direction == layout_direction::left_to_right ? vec2{main, cross} : vec2{cross, main};

        // Resolve the final size for sizing kinds that don't depend on the parent.
        element.effectiveRect.width = resolve_axis_size(element.width, element.contentSize.x, 0.f);
        element.effectiveRect.height = resolve_axis_size(element.height, element.contentSize.y, 0.f);
    }

    z_order get_current_z_order(const layout_state& state)
    {
        return state.openContainerIdxStack.empty() ? z_order{}
                                                   : state.elements[state.openContainerIdxStack.back()].zOrder;
    }

    layout_id get_current_container_id(const layout_state& state)
    {
        for (usize i = state.openContainerIdxStack.size(); i-- > 0;)
        {
            const layout_id id = state.elements[state.openContainerIdxStack[i]].elementId;
            if (id != layout_id{})
            {
                return id;
            }
        }
        return {};
    }

    bool is_ancestor_or_self(const layout_state& state, layout_id ancestor, layout_id descendant)
    {
        if (ancestor == layout_id{} || descendant == layout_id{})
        {
            return false;
        }

        layout_id cur = descendant;
        u32 remaining = u32(state.previousElements.size());
        while (cur != layout_id{} && remaining-- > 0)
        {
            if (cur == ancestor)
            {
                return true;
            }
            const auto it = state.previousElementIndex.find(cur);
            if (it == state.previousElementIndex.end())
            {
                return false;
            }
            cur = state.previousElements[it->second].parentId;
        }

        return false;
    }

    bool get_current_clip_rect(const layout_state& state, rect& out)
    {
        bool hasClip = false;
        rect clip{};

        for (const u32 idx : state.openContainerIdxStack)
        {
            const auto& elem = state.elements[idx];
            if (elem.kind != layout_element_kind::container)
            {
                continue;
            }

            const auto& desc = elem.data.container;
            if (desc.isFloating && desc.floating.ignoreParentClip)
            {
                hasClip = false;
            }

            if (!desc.clipChildren)
            {
                continue;
            }

            if (!elem.elementId)
            {
                continue;
            }

            const auto it = state.previousElementIndex.find(elem.elementId);
            if (it == state.previousElementIndex.end())
            {
                continue;
            }

            const rect elemRect = state.previousElements[it->second].effectiveRect;
            clip = hasClip ? intersect_rects(clip, elemRect) : elemRect;
            hasClip = true;
        }

        if (hasClip)
        {
            out = clip;
        }
        return hasClip;
    }

    void add_text(layout_state& state, const text_descriptor& desc)
    {
        auto& elements = state.elements;

        const u32 parentIndex =
            state.openContainerIdxStack.empty() ? invalid_index : state.openContainerIdxStack.back();

        const u32 index = elements.size32();

        auto& element = elements.push_back_default();
        element.transformIndex = state.transformStack.empty() ? 0u : state.transformStack.back();

        // A text element is a leaf in the layout tree. It carries its own measured size
        // and is linked into the current open container like any other child.
        element.kind = layout_element_kind::text;
        element.elementId = desc.elementId;
        element.parentIndex = parentIndex;

        // Text never anchors itself, but inherits the parent's draw order so it renders on top
        // when nested inside a floating element. The parent may not be floating itself yet still
        // carry a positive zIndex inherited from a floating ancestor, so always take the parent's
        // accumulated zIndex (not just when the parent is floating).
        if (parentIndex != invalid_index)
        {
            element.zOrder = elements[parentIndex].zOrder;
        }

        // Just fit for now, not sure if we need to set size externally
        element.width = fit_size();
        element.height = fit_size();

        // Not sure if we really need to store the text, we may just need the glyphs
        const hashed_string_view storedText = store_text(state.frameAllocator, desc.text);
        const span<const shaped_glyph> storedGlyphs =
            text_to_glyphs(state.frameAllocator, *state.fonts, desc.font, desc.color, storedText);

        element.data.text = {
            .text = storedText,
            .glyphs = storedGlyphs,
            .color = desc.color,
            .font = desc.font,
            .fontSize = desc.fontSize,
        };

        const vec2 measured = measure_text(*state.fonts, desc.font, desc.fontSize, storedGlyphs);

        element.contentSize = measured;
        element.effectiveRect = {0.f, 0.f, measured.x, measured.y};

        finalize_append_child(state, parentIndex, index);
    }

    void add_icon(layout_state& state, const icon_descriptor& desc)
    {
        auto& elements = state.elements;

        const u32 parentIndex =
            state.openContainerIdxStack.empty() ? invalid_index : state.openContainerIdxStack.back();

        const u32 index = elements.size32();

        auto& element = elements.push_back_default();
        element.transformIndex = state.transformStack.empty() ? 0u : state.transformStack.back();

        element.kind = layout_element_kind::icon;
        element.elementId = desc.elementId;
        element.parentIndex = parentIndex;

        if (parentIndex != invalid_index)
        {
            element.zOrder = elements[parentIndex].zOrder;
        }

        element.width = fixed_size(desc.size);
        element.height = fixed_size(desc.size);

        element.data.icon = {
            .icon = desc.icon,
            .color = desc.color,
            .halfSize = desc.halfSize,
            .thickness = desc.thickness,
        };

        element.contentSize = {desc.size, desc.size};
        element.effectiveRect = {0.f, 0.f, desc.size, desc.size};

        finalize_append_child(state, parentIndex, index);
    }

    void add_rich_text(layout_state& state, const rich_text_descriptor& desc)
    {
        auto& elements = state.elements;

        const u32 parentIndex =
            state.openContainerIdxStack.empty() ? invalid_index : state.openContainerIdxStack.back();

        const u32 index = elements.size32();

        auto& element = elements.push_back_default();
        element.transformIndex = state.transformStack.empty() ? 0u : state.transformStack.back();

        element.kind = layout_element_kind::text;
        element.elementId = desc.elementId;
        element.parentIndex = parentIndex;

        if (parentIndex != invalid_index)
        {
            element.zOrder = elements[parentIndex].zOrder;
        }

        element.width = fit_size();
        element.height = fit_size();

        const span<const shaped_glyph> storedGlyphs =
            spans_to_glyphs(state.frameAllocator, *state.fonts, desc.defaultFont, desc.spans);

        element.data.text = {
            .text = {},
            .glyphs = storedGlyphs,
            .color = {1.f, 1.f, 1.f, 1.f},
            .font = desc.defaultFont,
            .fontSize = desc.fontSize,
        };

        const vec2 measured = measure_text(*state.fonts, desc.defaultFont, desc.fontSize, storedGlyphs);

        element.contentSize = measured;
        element.effectiveRect = {0.f, 0.f, measured.x, measured.y};

        finalize_append_child(state, parentIndex, index);
    }

    void add_fallback_font(layout_state& state, font_id primary, font_id fallback)
    {
        state.fonts->add_fallback_font(primary, fallback);
    }

    void set_layout_size(layout_state& state, vec2 size)
    {
        state.layoutSize = size;
    }

    void begin_frame(layout_state& state, time dt)
    {
        state.transforms.clear();
        state.transformStack.clear();
        state.transforms.push_back(transform_2d{});
        state.transformStack.push_back(0u);
        state.elements.clear();
        state.openContainerIdxStack.clear();

        state.animations.begin_frame(dt);

        state.frameAllocator.reset();
    }

    void end_frame(layout_state& state)
    {
        // Pass 1: resolve true targets top-down into effectiveRect and feed the
        // animation store. Parents are resolved before children so animation
        // targets are stable.
        for (u32 i = 0; i < state.elements.size(); ++i)
        {
            if (state.elements[i].parentIndex == invalid_index)
            {
                resolve_element(state, i, {}, state.layoutSize, 0.f, layout_direction::left_to_right, true, false);
            }
        }

        // Pass 2 (only when something is interpolating geometry): fit parents
        // measured bottom-up from the effective (animated where active, target
        // otherwise) child sizes, so they grow/shrink with what is actually
        // rendered. Then re-resolve positions top-down from those effective
        // sizes without touching the animation store again.
        bool needsAnimatedPass = false;

        for (const auto& record : state.animations.records())
        {
            if (!record.activeProperties.is_empty() &&
                (record.activeProperties.contains(animation_property::x) ||
                    record.activeProperties.contains(animation_property::y) ||
                    record.activeProperties.contains(animation_property::width) ||
                    record.activeProperties.contains(animation_property::height)))
            {
                needsAnimatedPass = true;
                break;
            }
        }

        if (needsAnimatedPass)
        {
            remeasure_contents(state);

            // Resolve every root. The root's parent is the layout itself: its size is the
            // available layout area and its origin is the layout origin.
            for (u32 i = 0; i < state.elements.size(); ++i)
            {
                if (state.elements[i].parentIndex == invalid_index)
                {
                    resolve_element(state, i, {}, state.layoutSize, 0.f, layout_direction::left_to_right, false, true);
                }
            }
        }

        // Snapshot the resolved elements for next frame's input hit-testing and for rendering.
        // Bake the animated color state so the copy is fully resolved and self-contained,
        // then drop the dangling animated pointer. Geometry needs no baking:
        // effectiveRect already holds the rendered box.
        state.previousElements.clear();

        for (u32 i = 0; i < state.elements.size(); ++i)
        {
            const auto& e = state.elements[i];

            layout_element snapshot = e;

            if (snapshot.hasAnimated)
            {
                snapshot.effectiveRect = snapshot.animated.boundingBox;

                if (snapshot.kind == layout_element_kind::container)
                {
                    snapshot.data.container.backgroundColor = snapshot.animated.backgroundColor;
                    snapshot.data.container.cornerRadius = snapshot.animated.cornerRadius;
                }
            }

            snapshot.hasAnimated = false;

            u32 parentIdx = e.parentIndex;
            while (parentIdx != invalid_index && state.elements[parentIdx].elementId == layout_id{})
            {
                parentIdx = state.elements[parentIdx].parentIndex;
            }
            snapshot.parentId = parentIdx != invalid_index ? state.elements[parentIdx].elementId : layout_id{};

            state.previousElements.push_back(snapshot);
        }

        // Draw (and hit-test) floating elements on top of the normal flow. A non-floating
        // descendant of a floating element inherits a positive zIndex, so group by zIndex > 0
        // (not by isFloating) to lift the whole floating subtree above the normal flow, then
        // order the lifted elements by zIndex, keeping a stable relative order otherwise.
        {
            dynamic_array<layout_element> reordered;
            reordered.reserve(state.previousElements.size());

            for (const auto& e : state.previousElements)
            {
                if (!e.zOrder.is_lifted())
                {
                    reordered.push_back(e);
                }
            }

            dynamic_array<layout_element> floating;
            floating.reserve(state.previousElements.size());

            for (const auto& e : state.previousElements)
            {
                if (e.zOrder.is_lifted())
                {
                    floating.push_back(e);
                }
            }

            // Stable insertion sort by zOrder.
            for (usize i = 1; i < floating.size(); ++i)
            {
                layout_element value = floating[i];

                usize j = i;

                while (j > 0 && floating[j - 1].zOrder > value.zOrder)
                {
                    floating[j] = floating[j - 1];
                    --j;
                }

                floating[j] = value;
            }

            for (const auto& e : floating)
            {
                reordered.push_back(e);
            }

            state.previousElements = std::move(reordered);
        }

        state.previousElementIndex.clear();
        state.previousElementIndex.reserve(state.previousElements.size());

        for (usize i = 0; i < state.previousElements.size(); ++i)
        {
            if (state.previousElements[i].elementId != layout_id{})
            {
                state.previousElementIndex.emplace(state.previousElements[i].elementId, i);
            }
        }

        state.animations.end_frame();
    }

    const layout_element* find_element(const layout_state& state, layout_id element)
    {
        if (element == layout_id{})
        {
            return nullptr;
        }

        for (const auto& e : state.elements)
        {
            if (e.elementId == element)
            {
                return &e;
            }
        }

        return nullptr;
    }

    layout_element* find_element(layout_state& state, layout_id element)
    {
        if (element == layout_id{})
        {
            return nullptr;
        }

        for (auto& e : state.elements)
        {
            if (e.elementId == element)
            {
                return &e;
            }
        }

        return nullptr;
    }

    bool is_popup_open(const layout_state& state, layout_id id)
    {
        // Read from last frame's snapshot (keyed by the existing previousElementIndex). This is
        // available before this frame's element is even declared, so it works regardless of call
        // order. No separate per-widget map is needed, and entries for removed widgets disappear
        // automatically when they stop being declared.
        const auto it = state.previousElementIndex.find(id);

        if (it != state.previousElementIndex.end())
        {
            return state.previousElements[it->second].popupOpen;
        }

        return false;
    }

    void set_popup_open(layout_state& state, layout_id id, bool open)
    {
        // Write into this frame's element; it is snapshotted at end_frame and read back next frame
        // by is_popup_open. A no-op when called before the element is declared (the open state can
        // only take effect once the widget exists).
        auto* const e = find_element(state, id);

        if (e)
        {
            e->popupOpen = open;
        }
    }

    const animated_values* update_element(layout_state& state,
        layout_id element,
        layout_id parent,
        vec2 parentOrigin,
        const animated_values& target,
        const animation_config& config)
    {
        if (element == layout_id{})
        {
            return nullptr;
        }

        return state.animations.update(element, parent, parentOrigin, target, config);
    }

    const animated_values* get_animated(const layout_state& state, layout_id element)
    {
        return state.animations.try_get(element);
    }

    layout_id hit_test(const layout_state& state, vec2 point)
    {
        // Later elements are drawn on top, so scan in reverse to report the topmost hit.
        for (u32 i = u32(state.previousElements.size()); i-- > 0;)
        {
            const auto& e = state.previousElements[i];

            if (!e.elementId)
            {
                continue;
            }

            if (e.hasClipRect && !e.clipRect.contains(point))
            {
                continue;
            }

            if (e.get_current_rect().contains(point))
            {
                return e.elementId;
            }
        }

        return layout_id{};
    }

    bool get_content_size(const layout_state& state, layout_id id, vec2& out)
    {
        if (id == layout_id{})
        {
            return false;
        }

        const auto it = state.previousElementIndex.find(id);
        if (it == state.previousElementIndex.end())
        {
            return false;
        }

        out = state.previousElements[it->second].contentSize;
        return true;
    }

    const rect* get_rect(const layout_state& state, layout_id id)
    {
        if (id == layout_id{})
        {
            return nullptr;
        }

        const auto it = state.previousElementIndex.find(id);

        if (it == state.previousElementIndex.end())
        {
            return nullptr;
        }

        return &state.previousElements[it->second].effectiveRect;
    }

    animation_record* animation_store::find_record(layout_id element) noexcept
    {
        for (auto& record : m_records)
        {
            if (record.elementId == element)
            {
                return &record;
            }
        }

        return nullptr;
    }

    const animation_record* animation_store::find_record(layout_id element) const noexcept
    {
        for (const auto& record : m_records)
        {
            if (record.elementId == element)
            {
                return &record;
            }
        }

        return nullptr;
    }

    void animation_store::begin_frame(time dt)
    {
        m_dt = dt;

        for (auto& record : m_records)
        {
            record.appearedThisFrame = false;
        }
    }

    void animation_store::snap_to_target(animation_record& record)
    {
        record.state = animation_state::idle;
        record.elapsedTime = time{};
        record.activeProperties = {};
        record.initial = record.target;
        record.current = record.target;
    }

    void animation_store::advance(animation_record& record, time dt)
    {
        if (record.duration <= time{})
        {
            snap_to_target(record);
            return;
        }

        // The elapsed time is used *before* adding this frame's dt, so the first frame of a
        // animation renders the initial state.
        const f32 t = min(to_f32_seconds(record.elapsedTime) / to_f32_seconds(record.duration), 1.f);
        const f32 u = ease(record.easing, t);

        interpolate(record.initial, record.target, u, record.activeProperties, record.current);

        record.elapsedTime.hns += dt.hns;

        if (t >= 1.f)
        {
            record.state = animation_state::idle;
            record.elapsedTime = time{};
            record.activeProperties = {};
            record.current = record.target;
        }
    }

    void animation_store::start_exit(animation_record& record)
    {
        OBLO_ASSERT(record.exitFinal);

        record.state = animation_state::exiting;
        record.initial = record.current;
        record.target = record.exitFinal(record.initial, record.properties);
        record.elapsedTime = time{};
        record.activeProperties = record.properties;
    }

    const animated_values* animation_store::update(layout_id element,
        layout_id parent,
        vec2 parentOrigin,
        const animated_values& target,
        const animation_config& config)
    {
        const vec2 newRelativePosition = target.boundingBox.position() - parentOrigin;

        auto* const record = find_record(element);

        if (!record)
        {
            auto& r = m_records.emplace_back();

            r.elementId = element;
            r.parentId = parent;
            r.oldRelativePosition = newRelativePosition;
            r.appearedThisFrame = true;
            r.declaredThisFrame = true;
            r.properties = config.properties;
            r.easing = config.easing;
            r.duration = config.duration;
            r.exitFinal = config.exit.setFinalState;
            r.animationOut = r.exitFinal != nullptr;
            r.target = target;

            const auto* const parentRecord = parent ? find_record(parent) : nullptr;
            const bool parentAppeared = parentRecord != nullptr && parentRecord->appearedThisFrame;
            const bool animateEnter =
                config.enter.setInitialState != nullptr && (config.enter.triggerOnFirstParentFrame || !parentAppeared);

            if (animateEnter && r.duration > time::from_seconds(0.f))
            {
                r.state = animation_state::entering;
                r.initial = config.enter.setInitialState(target, config.properties);
                r.current = r.initial;
                r.activeProperties = config.properties;
                return &r.current;
            }

            snap_to_target(r);
            return &r.current;
        }

        record->declaredThisFrame = true;

        if (record->state == animation_state::exiting)
        {
            // The element reappeared while it was animating out; snap to the new target and
            // let the change detection below animate towards it.
            record->state = animation_state::idle;
            record->current = record->target;
            record->activeProperties = {};
        }

        record->reparented = record->parentId != parent;
        record->parentId = parent;

        const auto oldTarget = record->target;
        const auto& props = config.properties;

        animation_properties newActive{};

        if (props.contains(animation_property::x) && !float_equal(oldTarget.boundingBox.x, target.boundingBox.x) &&
            (record->reparented || !float_equal(record->oldRelativePosition.x, newRelativePosition.x)))
        {
            newActive.set(animation_property::x);
        }

        if (props.contains(animation_property::y) && !float_equal(oldTarget.boundingBox.y, target.boundingBox.y) &&
            (record->reparented || !float_equal(record->oldRelativePosition.y, newRelativePosition.y)))
        {
            newActive.set(animation_property::y);
        }

        if (props.contains(animation_property::width) &&
            !float_equal(oldTarget.boundingBox.width, target.boundingBox.width))
        {
            newActive.set(animation_property::width);
        }

        if (props.contains(animation_property::height) &&
            !float_equal(oldTarget.boundingBox.height, target.boundingBox.height))
        {
            newActive.set(animation_property::height);
        }

        if (props.contains(animation_property::background_color) &&
            !float_equal(oldTarget.backgroundColor, target.backgroundColor))
        {
            newActive.set(animation_property::background_color);
        }

        if (props.contains(animation_property::overlay_color) &&
            !float_equal(oldTarget.overlayColor, target.overlayColor))
        {
            newActive.set(animation_property::overlay_color);
        }

        if (props.contains(animation_property::corner_radius) &&
            !float_equal(oldTarget.cornerRadius, target.cornerRadius))
        {
            newActive.set(animation_property::corner_radius);
        }

        record->oldRelativePosition = newRelativePosition;
        record->target = target;

        if (record->state == animation_state::idle)
        {
            if (newActive.is_empty())
            {
                record->initial = target;
                record->current = target;
                record->activeProperties = {};
                return &record->current;
            }

            // Start a animation from the last rendered state.
            record->state = animation_state::animationing;
            record->initial = record->current;
            record->activeProperties = newActive;
            record->elapsedTime = {};
        }
        else
        {
            // Already animating; re-target from the current interpolated values.
            if (!newActive.is_empty())
            {
                record->initial = record->current;
                record->elapsedTime = {};
                record->activeProperties |= newActive;
            }
        }

        advance(*record, m_dt);

        return &record->current;
    }

    void animation_store::end_frame()
    {
        for (usize i = 0; i < m_records.size();)
        {
            auto& record = m_records[i];

            if (record.declaredThisFrame)
            {
                record.declaredThisFrame = false;
                ++i;
                continue;
            }

            if (record.state == animation_state::exiting)
            {
                if (record.duration <= time{})
                {
                    m_records.erase_unordered(m_records.begin() + i);
                    continue;
                }

                const f32 t = min(to_f32_seconds(record.elapsedTime) / to_f32_seconds(record.duration), 1.f);
                const f32 u = ease(record.easing, t);

                interpolate(record.initial, record.target, u, record.activeProperties, record.current);

                record.elapsedTime.hns += m_dt.hns;

                if (t >= 1.f)
                {
                    m_records.erase_unordered(m_records.begin() + i);
                    continue;
                }

                ++i;
                continue;
            }

            if (record.animationOut)
            {
                start_exit(record);
                ++i;
                continue;
            }

            m_records.erase_unordered(m_records.begin() + i);
        }
    }

    animation_properties animation_store::get_active_properties(layout_id element) const noexcept
    {
        const auto* const record = find_record(element);

        if (!record || record->state == animation_state::idle)
        {
            return {};
        }

        return record->activeProperties;
    }

    const animated_values* animation_store::try_get(layout_id element) const
    {
        const auto* const record = find_record(element);
        return record ? &record->current : nullptr;
    }

    animated_values* animation_store::try_get(layout_id element)
    {
        auto* const record = find_record(element);
        return record ? &record->current : nullptr;
    }

    span<const animation_record> animation_store::records() const
    {
        return m_records;
    }

    span<animation_record> animation_store::records()
    {
        return m_records;
    }

    bool animation_store::empty() const noexcept
    {
        return m_records.empty();
    }

    usize animation_store::size() const noexcept
    {
        return m_records.size();
    }

    void animation_store::clear() noexcept
    {
        m_records.clear();
    }

    f32 measure_text_width(layout_state& state, const char* text, font_id font, u16 fontSize)
    {
        return text ? measure_text_width(state, string_view{text}, font, fontSize) : 0.f;
    }

    f32 measure_text_width(layout_state& state, string_view sv, font_id font, u16 fontSize)
    {
        if (sv.empty() || !font || fontSize == 0)
        {
            return 0.f;
        }

        f32 width = 0.f;

        for (const char *it = sv.data(), *end = sv.data() + sv.size(); it != end;)
        {
            const FT_ULong codepoint = utf8_next_codepoint(&it);
            const resolved_codepoint resolved = state.fonts->resolve_codepoint(font, u32(codepoint));
            if (resolved.glyphIndex == 0 || !resolved.face)
            {
                continue;
            }

            const auto glyph =
                state.fonts->get_or_add_glyph({resolved.font, fontSize, resolved.glyphIndex}, resolved.face);
            if (glyph)
            {
                width += glyph->advanceX;
            }
        }

        return width;
    }

    void wrap_text_lines(layout_state& state,
        string_view text,
        font_id font,
        u16 fontSize,
        f32 maxWidth,
        dynamic_array<string_view>& outLines)
    {
        outLines.clear();
        if (text.empty())
        {
            outLines.push_back({});
            return;
        }

        if (maxWidth <= 20.f || !font || fontSize == 0)
        {
            outLines.push_back(text);
            return;
        }

        const auto snap_utf8_boundary = [](string_view s, usize idx) -> usize
        {
            while (idx > 0 && idx < s.size() && (u8(s[idx]) & 0xC0u) == 0x80u)
            {
                --idx;
            }
            return idx;
        };

        usize pos = 0;
        while (pos < text.size())
        {
            const usize nl = text.find('\n', pos);
            const usize hardEnd = (nl == string_view::npos) ? text.size() : nl;
            string_view segment = text.substr(pos, hardEnd - pos);

            if (!segment.empty() && segment.back() == '\r')
            {
                segment = segment.substr(0, segment.size() - 1);
            }

            if (segment.empty())
            {
                outLines.push_back({});
            }
            else
            {
                usize segPos = 0;
                while (segPos < segment.size())
                {
                    const string_view remaining = segment.substr(segPos);
                    if (measure_text_width(state, remaining, font, fontSize) <= maxWidth)
                    {
                        outLines.push_back(remaining);
                        break;
                    }

                    usize lo = 1;
                    usize hi = remaining.size();
                    usize bestFit = 1;
                    while (lo <= hi)
                    {
                        const usize mid = lo + (hi - lo) / 2;
                        const usize snapped = max(usize{1}, snap_utf8_boundary(remaining, mid));
                        if (measure_text_width(state, remaining.substr(0, snapped), font, fontSize) <= maxWidth)
                        {
                            bestFit = snapped;
                            lo = mid + 1;
                        }
                        else
                        {
                            if (mid == 0)
                            {
                                break;
                            }
                            hi = mid - 1;
                        }
                    }

                    usize breakAt = bestFit;
                    if (bestFit < remaining.size())
                    {
                        const usize lastSpace = remaining.substr(0, bestFit).find_last_of(" \t");
                        if (lastSpace != string_view::npos && lastSpace > 0)
                        {
                            breakAt = lastSpace;
                        }
                    }

                    outLines.push_back(remaining.substr(0, breakAt));
                    segPos += breakAt;

                    while (segPos < segment.size() && (segment[segPos] == ' ' || segment[segPos] == '\t'))
                    {
                        ++segPos;
                    }
                }
            }

            if (nl == string_view::npos)
            {
                break;
            }
            pos = nl + 1;
        }
    }
}
