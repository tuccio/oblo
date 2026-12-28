#include <oblo/ui/docking.hpp>
#include <oblo/ui/ui.hpp>

#include <oblo/ui/layout_impl.hpp>

#include <oblo/input/input_event.hpp>

#include <gtest/gtest.h>

#include <cstring>

namespace oblo::ui
{
    namespace
    {
        const rect* rect_of(context& ctx, layout_id id)
        {
            for (const auto& e : ctx.get_layout().previousElements)
            {
                if (e.elementId == id)
                {
                    return &e.effectiveRect;
                }
            }

            return nullptr;
        }

        input_event ev_move(f32 x, f32 y)
        {
            input_event e{};
            e.kind = input_event_kind::mouse_move;
            e.mouseMove = {x, y};
            return e;
        }

        input_event ev_press(f32 x, f32 y)
        {
            input_event e{};
            e.kind = input_event_kind::mouse_press;
            e.mousePress = {mouse_key::left, x, y};
            return e;
        }

        input_event ev_release(f32 x, f32 y)
        {
            input_event e{};
            e.kind = input_event_kind::mouse_release;
            e.mouseRelease = {mouse_key::left, x, y};
            return e;
        }
        input_event ev_rpress(f32 x, f32 y)
        {
            input_event e{};
            e.kind = input_event_kind::mouse_press;
            e.mousePress = {mouse_key::right, x, y};
            return e;
        }
    }

    TEST(ui_game, button_click)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        const vec2 layoutSize{800, 600};

        ctx.begin_frame({}, time{}, layoutSize);
        {
            auto p = panel(ctx, {1});
            button(ctx, {2}, "OK");
        }
        ctx.end_frame();

        const rect* const b = rect_of(ctx, {2});
        ASSERT_NE(b, nullptr);

        const f32 cx = b->x + b->width * 0.5f;
        const f32 cy = b->y + b->height * 0.5f;

        const input_event frame2[] = {ev_move(cx, cy), ev_press(cx, cy)};
        ctx.begin_frame({frame2, 2}, time{}, layoutSize);
        {
            auto p = panel(ctx, {1});
            EXPECT_FALSE(button(ctx, {2}, "OK"));
        }
        ctx.end_frame();

        const input_event frame3[] = {ev_move(cx, cy), ev_release(cx, cy)};
        ctx.begin_frame({frame3, 2}, time{}, layoutSize);
        {
            auto p = panel(ctx, {1});
            EXPECT_TRUE(button(ctx, {2}, "OK"));
        }
        ctx.end_frame();
    }

    TEST(ui_game, button_ignores_release_outside)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        const vec2 layoutSize{800, 600};

        ctx.begin_frame({}, time{}, layoutSize);
        {
            auto p = panel(ctx, {1});
            button(ctx, {2}, "OK");
        }
        ctx.end_frame();

        const rect* const b = rect_of(ctx, {2});
        ASSERT_NE(b, nullptr);

        const f32 cx = b->x + b->width * 0.5f;
        const f32 cy = b->y + b->height * 0.5f;

        const input_event frame2[] = {ev_move(cx, cy), ev_press(cx, cy)};
        ctx.begin_frame({frame2, 2}, time{}, layoutSize);
        {
            auto p = panel(ctx, {1});
            button(ctx, {2}, "OK");
        }
        ctx.end_frame();

        const input_event frame3[] = {ev_move(0.f, 0.f), ev_release(0.f, 0.f)};
        ctx.begin_frame({frame3, 2}, time{}, layoutSize);
        {
            auto p = panel(ctx, {1});
            EXPECT_FALSE(button(ctx, {2}, "OK"));
        }
        ctx.end_frame();
    }

    TEST(ui_game, checkbox_toggle)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        const vec2 layoutSize{800, 600};

        ctx.begin_frame({}, time{}, layoutSize);
        {
            auto p = panel(ctx, {1});
            bool checked = false;
            checkbox(ctx, {4}, checked, "On", {});
        }
        ctx.end_frame();

        const rect* const c = rect_of(ctx, {4});
        ASSERT_NE(c, nullptr);

        const f32 cx = c->x + c->width * 0.5f;
        const f32 cy = c->y + c->height * 0.5f;

        const input_event frame2[] = {ev_move(cx, cy), ev_press(cx, cy)};
        ctx.begin_frame({frame2, 2}, time{}, layoutSize);
        {
            auto p = panel(ctx, {1});
            bool checked = false;
            checkbox(ctx, {4}, checked, "On", {});
        }
        ctx.end_frame();

        const input_event frame3[] = {ev_move(cx, cy), ev_release(cx, cy)};
        ctx.begin_frame({frame3, 2}, time{}, layoutSize);
        {
            auto p = panel(ctx, {1});
            bool checked = false;
            EXPECT_TRUE(checkbox(ctx, {4}, checked, "On", {}));
            EXPECT_TRUE(checked);
        }
        ctx.end_frame();
    }

    TEST(ui_game, click_within_single_frame)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        const vec2 layoutSize{800, 600};

        ctx.begin_frame({}, time{}, layoutSize);
        {
            auto p = panel(ctx, {1});
            button(ctx, {2}, "OK");
        }
        ctx.end_frame();
    }

    TEST(ui_game, floating_popup_zorder)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        const vec2 layoutSize{800, 600};

        ctx.begin_frame({}, time{}, layoutSize);
        {
            auto p = panel(ctx, {1});

            auto combo = container_builder{}.id({2}).direction(layout_direction::top_to_bottom).build(ctx.get_layout());
            button(ctx, {3}, "Header");

            auto popup = container_builder{}
                             .id({4})
                             .direction(layout_direction::top_to_bottom)
                             .floating(floating_config{.layer = draw_layer::popup})
                             .build(ctx.get_layout());

            button(ctx, {5}, "Item0");
            button(ctx, {6}, "Item1");
        }
        ctx.end_frame();

        const auto& els = ctx.get_layout().previousElements;

        i32 idxCombo = -1, idxHeader = -1, idxPopup = -1, idxItem0 = -1, idxItem1 = -1;

        for (i32 i = 0; i < i32(els.size()); ++i)
        {
            const layout_id id = els[i].elementId;

            if (id == layout_id{2})
                idxCombo = i;
            else if (id == layout_id{3})
                idxHeader = i;
            else if (id == layout_id{4})
                idxPopup = i;
            else if (id == layout_id{5})
                idxItem0 = i;
            else if (id == layout_id{6})
                idxItem1 = i;

            if (id == layout_id{4} || id == layout_id{5} || id == layout_id{6})
            {
                EXPECT_TRUE(els[i].zOrder.is_lifted()) << "element " << id.value << " zOrder";
            }
        }

        ASSERT_NE(idxCombo, -1);
        ASSERT_NE(idxHeader, -1);
        ASSERT_NE(idxPopup, -1);
        ASSERT_NE(idxItem0, -1);
        ASSERT_NE(idxItem1, -1);

        EXPECT_GT(idxPopup, idxCombo);
        EXPECT_GT(idxItem0, idxPopup);
        EXPECT_GT(idxItem1, idxPopup);
    }

    TEST(ui_game, real_combo_popup_zorder)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        const vec2 layoutSize{800, 600};

        // Establish the open state on frame 1 (the popup-open flag lives on the layout element and
        // is carried across frames), then read it back on frame 2.
        ctx.begin_frame({}, time{}, layoutSize);
        {
            auto p = panel(ctx, {100});
            container_builder{}.id({1}).direction(layout_direction::top_to_bottom).build(ctx.get_layout());
            ctx.set_popup_open({1}, true);
        }
        ctx.end_frame();

        ctx.begin_frame({}, time{}, layoutSize);
        {
            auto p = panel(ctx, {100});

            auto combo = combo_box_builder{ctx, {1}, ""_hsv, combo_style{.width = fixed_size(200.f)}};
            combo.add_item({101}, "Apple");
            combo.add_item({102}, "Banana");
            combo.add_item({103}, "Cherry");
        }
        ctx.end_frame();

        const auto& els = ctx.get_layout().previousElements;

        i32 idxHeader = -1, idxItem0 = -1, idxItem1 = -1, idxItem2 = -1;
        i32 countFloating = 0;

        for (i32 i = 0; i < i32(els.size()); ++i)
        {
            const layout_id id = els[i].elementId;

            if (id == layout_id{1})
                idxHeader = i; // the combo's own id is its header
            else if (id == layout_id{101})
                idxItem0 = i;
            else if (id == layout_id{102})
                idxItem1 = i;
            else if (id == layout_id{103})
                idxItem2 = i;

            if (els[i].zOrder.is_lifted())
            {
                ++countFloating;
            }
        }

        ASSERT_NE(idxHeader, -1);
        ASSERT_NE(idxItem0, -1);
        ASSERT_NE(idxItem1, -1);
        ASSERT_NE(idxItem2, -1);

        // The popup (and its items) are floating, so they are emitted after the non-floating
        // header in paint order.
        EXPECT_GT(idxItem0, idxHeader);
        EXPECT_GT(idxItem1, idxHeader);
        EXPECT_GT(idxItem2, idxHeader);
        EXPECT_GT(idxItem1, idxItem0);
        EXPECT_GT(idxItem2, idxItem1);

        // The popup, its three entry buttons, the three entry labels, plus the floating chevron
        // container and icon should all be lifted above the normal flow.
        EXPECT_EQ(countFloating, 9);
    }

    TEST(ui_game, combo_item_click)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        const vec2 layoutSize{800, 600};

        i32 selected = -1;

        // Open the popup.
        ctx.begin_frame({}, time{}, layoutSize);
        {
            auto p = panel(ctx, {100});
            container_builder{}.id({1}).direction(layout_direction::top_to_bottom).build(ctx.get_layout());
            ctx.set_popup_open({1}, true);
        }
        ctx.end_frame();

        // Render the popup so item geometry is resolved.
        ctx.begin_frame({}, time{}, layoutSize);
        {
            auto p = panel(ctx, {100});
            auto combo = combo_box_builder{ctx, {1}, ""_hsv, combo_style{.width = fixed_size(200.f)}};
            combo.add_item({101}, "Apple");
            combo.add_item({102}, "Banana");
        }
        ctx.end_frame();

        const rect* const itemRect = rect_of(ctx, {101});
        ASSERT_NE(itemRect, nullptr);

        const f32 cx = itemRect->x + itemRect->width * 0.5f;
        const f32 cy = itemRect->y + itemRect->height * 0.5f;

        // Press on the item.
        const input_event pressFrame[] = {ev_move(cx, cy), ev_press(cx, cy)};
        ctx.begin_frame({pressFrame, 2}, time{}, layoutSize);
        {
            auto p = panel(ctx, {100});
            auto combo = combo_box_builder{ctx, {1}, ""_hsv, combo_style{.width = fixed_size(200.f)}};
            combo.add_item({101}, "Apple");
            combo.add_item({102}, "Banana");
        }
        ctx.end_frame();

        // Release on the item -> should be detected as a click.
        const input_event releaseFrame[] = {ev_move(cx, cy), ev_release(cx, cy)};
        bool itemClicked = false;
        ctx.begin_frame({releaseFrame, 2}, time{}, layoutSize);
        {
            auto p = panel(ctx, {100});
            auto combo = combo_box_builder{ctx, {1}, ""_hsv, combo_style{.width = fixed_size(200.f)}};
            itemClicked = combo.add_item({101}, "Apple");

            if (itemClicked)
                selected = 0;

            combo.add_item({102}, "Banana");
        }
        ctx.end_frame();

        EXPECT_TRUE(itemClicked);
        EXPECT_EQ(selected, 0);
    }

    TEST(ui_game, floating_ancestor_does_not_cover_popup)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        const vec2 layoutSize{800, 600};

        ctx.begin_frame({}, time{}, layoutSize);
        {
            // A floating ancestor (e.g. a tool window).
            auto outer = container_builder{}
                             .id({1})
                             .floating(floating_config{.layer = draw_layer::floating, .layerGroup = 1})
                             .build(ctx.get_layout());

            // Non-floating descendant (the combo box) — must NOT end up above its own popup.
            auto inner = container_builder{}.id({2}).direction(layout_direction::top_to_bottom).build(ctx.get_layout());
            button(ctx, {3}, "Header");

            auto popup = container_builder{}
                             .id({4})
                             .direction(layout_direction::top_to_bottom)
                             .floating(floating_config{.layer = draw_layer::popup})
                             .build(ctx.get_layout());

            button(ctx, {5}, "Item0");
            button(ctx, {6}, "Item1");
        }
        ctx.end_frame();

        const auto& els = ctx.get_layout().previousElements;

        i32 idxInner = -1, idxPopup = -1, idxItem0 = -1, idxItem1 = -1;

        for (i32 i = 0; i < i32(els.size()); ++i)
        {
            const layout_id id = els[i].elementId;

            if (id == layout_id{2})
            {
                idxInner = i;
            }
            else if (id == layout_id{4})
            {
                idxPopup = i;
            }
            else if (id == layout_id{5})
            {
                idxItem0 = i;
            }
            else if (id == layout_id{6})
            {
                idxItem1 = i;
            }
        }

        ASSERT_NE(idxInner, -1);
        ASSERT_NE(idxPopup, -1);
        ASSERT_NE(idxItem0, -1);
        ASSERT_NE(idxItem1, -1);

        // The popup (and its entries) must be drawn after the combo box, even though the combo
        // inherited a high zIndex from the floating ancestor.
        EXPECT_GT(idxPopup, idxInner);
        EXPECT_GT(idxItem0, idxInner);
        EXPECT_GT(idxItem1, idxInner);
        EXPECT_GT(idxItem0, idxPopup);
        EXPECT_GT(idxItem1, idxPopup);
    }

    TEST(ui_game, rich_label_emits_per_span_colors)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        const color red{1.f, 0.f, 0.f, 1.f};
        const color green{0.f, 1.f, 0.f, 1.f};

        const text_span spans[] = {
            {.text = "Hi", .color = red},
            {.text = "Ok", .color = green},
        };

        ctx.begin_frame({}, time{}, {800, 600});
        {
            auto p = panel(ctx, {1});
            rich_label(ctx, {2}, spans);
        }
        ctx.end_frame();

        u32 redGlyphs = 0;
        u32 greenGlyphs = 0;
        for (const draw_command& cmd : ctx.get_draw_commands())
        {
            if (cmd.kind == draw_command_kind::textured_rect)
            {
                if (cmd.fill.r > 0.5f && cmd.fill.g < 0.5f)
                {
                    ++redGlyphs;
                }
                else if (cmd.fill.g > 0.5f && cmd.fill.r < 0.5f)
                {
                    ++greenGlyphs;
                }
            }
        }

        EXPECT_EQ(redGlyphs, 2u);
        EXPECT_EQ(greenGlyphs, 2u);
    }

    TEST(ui_game, measure_text_width_handles_utf8)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        const font_id defaultFont{1};
        const f32 asciiWidth = measure_text_width(ctx.get_layout(), "AB", defaultFont, 14);
        EXPECT_GT(asciiWidth, 0.f);

        // Multi-byte UTF-8 ("é" = 0xC3 0xA9): width should match a single glyph, not 2 raw bytes.
        const f32 utf8Width = measure_text_width(ctx.get_layout(), "\xC3\xA9", defaultFont, 14);
        EXPECT_GT(utf8Width, 0.f);
        EXPECT_LT(utf8Width, asciiWidth);
    }

    TEST(ui_game, hierarchical_id_stack)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        ctx.begin_frame({}, time{}, {800, 600});
        const layout_id rootA = ctx.make_id("btn");
        EXPECT_TRUE(bool(rootA));

        ctx.push_id("panel_a");
        const layout_id panelABtn = ctx.make_id("btn");
        ctx.pop_id();

        ctx.push_id("panel_b");
        const layout_id panelBBtn = ctx.make_id("btn");
        ctx.pop_id();

        EXPECT_NE(rootA, panelABtn);
        EXPECT_NE(rootA, panelBBtn);
        EXPECT_NE(panelABtn, panelBBtn);
        EXPECT_EQ(ctx.make_id("btn"), rootA);
        ctx.end_frame();
    }

    TEST(ui_game, dpi_scale_scales_draw_commands)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        ctx.begin_frame({}, time{}, {800, 600}, 2.f);
        {
            auto p = panel(ctx, {1}, panel_style{.width = fixed_size(100.f), .height = fixed_size(50.f)});
        }
        ctx.end_frame();

        bool foundRect = false;
        for (const draw_command& cmd : ctx.get_draw_commands())
        {
            if (cmd.kind == draw_command_kind::rect)
            {
                EXPECT_FLOAT_EQ(cmd.rect.bounds.width, 200.f);
                EXPECT_FLOAT_EQ(cmd.rect.bounds.height, 100.f);
                foundRect = true;
            }
        }
        EXPECT_TRUE(foundRect);
    }

    TEST(ui_game, scroll_area_scrolls_and_clamps)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        const layout_id scrollId{50};
        const layout_id firstChildId{51};

        auto build = [&]()
        {
            auto s =
                scroll_area(ctx, scrollId, scroll_area_style{.width = fixed_size(200.f), .height = fixed_size(60.f)});
            for (u32 i = 0; i < 10; ++i)
            {
                button(ctx, layout_id{firstChildId.value + i}, "Row"_hsv, button_style{.height = fixed_size(24.f)});
            }
        };

        // Frame 1: resolve initial geometry.
        ctx.begin_frame({}, time{}, {800, 600});
        build();
        ctx.end_frame();

        const rect* const r0 = rect_of(ctx, firstChildId);
        ASSERT_NE(r0, nullptr);
        const f32 initialY = r0->y;

        // Frame 2: wheel down over the scroll area.
        input_event wheel{};
        wheel.kind = input_event_kind::mouse_wheel;
        wheel.mouseWheel = {.deltaX = 0.f, .deltaY = -2.f, .x = 20.f, .y = 20.f};

        ctx.begin_frame({&wheel, 1}, time{}, {800, 600});
        build();
        ctx.end_frame();

        EXPECT_GT(ctx.get_scroll_offset(scrollId).y, 0.f);
        const rect* const r1 = rect_of(ctx, firstChildId);
        ASSERT_NE(r1, nullptr);
        EXPECT_LT(r1->y, initialY);
    }

    TEST(ui_game, popup_opens_and_closes_on_escape)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        const layout_id popupId{77};

        ctx.begin_frame({}, time{}, {800, 600});
        open_popup(ctx, popupId);
        ASSERT_TRUE(begin_popup(ctx, popupId, {100.f, 100.f}));
        label(ctx, {78}, "Hello popup"_hsv);
        end_popup(ctx);
        ctx.end_frame();

        EXPECT_TRUE(ctx.is_popup_open(popupId));

        input_event esc{};
        esc.kind = input_event_kind::keyboard_press;
        esc.keyboardPress = {.key = keyboard_key::escape};

        ctx.begin_frame({&esc, 1}, time{}, {800, 600});
        EXPECT_FALSE(begin_popup(ctx, popupId, {100.f, 100.f}));
        ctx.end_frame();

        EXPECT_FALSE(ctx.is_popup_open(popupId));
    }

    TEST(ui_game, submenu_clamped_to_viewport)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        constexpr vec2 viewport{400.f, 300.f};
        const layout_id popupId{170};
        const layout_id menuId{171};
        const layout_id submenuPopupId = [&]
        {
            ctx.push_id(menuId.value);
            const layout_id popup = ctx.make_id("popup");
            ctx.pop_id();
            return popup;
        }();

        auto build = [&]()
        {
            if (begin_popup(ctx, popupId, {350.f, 260.f}))
            {
                if (begin_menu(ctx, menuId, "New"_hsv, menu_placement::right))
                {
                    menu_item(ctx, {172}, "Folder"_hsv);
                    menu_item(ctx, {173}, "Material"_hsv);
                    end_menu(ctx);
                }

                end_popup(ctx);
            }
        };

        // Frame 1: open popup near the bottom-right edge and resolve item geometry.
        ctx.begin_frame({}, time{}, viewport);
        open_popup(ctx, popupId);
        build();
        ctx.end_frame();

        const rect* const menuRectPtr = rect_of(ctx, menuId);
        ASSERT_NE(menuRectPtr, nullptr);
        const vec2 hoverPos{menuRectPtr->x + 10.f, menuRectPtr->y + 10.f};

        // Frame 2: hover menu item to open its right-placed submenu.
        const input_event moveEv[] = {ev_move(hoverPos.x, hoverPos.y)};
        ctx.begin_frame({moveEv, 1}, time{}, viewport);
        build();
        ctx.end_frame();

        const rect* const subRect = rect_of(ctx, submenuPopupId);
        ASSERT_NE(subRect, nullptr);
        EXPECT_GE(subRect->x, 0.f);
        EXPECT_GE(subRect->y, 0.f);
        EXPECT_LE(subRect->x + subRect->width, viewport.x + 0.01f);
        EXPECT_LE(subRect->y + subRect->height, viewport.y + 0.01f);
    }

    TEST(ui_game, drag_and_drop_delivers_payload)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        const layout_id srcId{80};
        const layout_id dstId{81};
        u32 receivedValue = 0;

        auto build = [&]()
        {
            auto p = panel(ctx, {79}, panel_style{.direction = layout_direction::left_to_right, .gap = 10.f});
            button(ctx, srcId, "DragMe"_hsv, button_style{.width = fixed_size(100.f), .height = fixed_size(40.f)});
            if (ctx.begin_drag_drop_source(srcId))
            {
                const u32 val = 42u;
                ctx.set_drag_drop_payload("ASSET"_hsv, as_bytes(span{&val, 1}));
            }

            button(ctx, dstId, "DropHere"_hsv, button_style{.width = fixed_size(100.f), .height = fixed_size(40.f)});
            if (ctx.begin_drag_drop_target(dstId))
            {
                const auto payload = ctx.accept_drag_drop_payload("ASSET"_hsv);
                if (payload.size() == sizeof(u32))
                {
                    std::memcpy(&receivedValue, payload.data(), sizeof(u32));
                }
            }
        };

        // Frame 1: resolve rects.
        ctx.begin_frame({}, time{}, {800, 600});
        build();
        ctx.end_frame();

        const rect* const srcRectPtr = rect_of(ctx, srcId);
        const rect* const dstRectPtr = rect_of(ctx, dstId);
        ASSERT_NE(srcRectPtr, nullptr);
        ASSERT_NE(dstRectPtr, nullptr);
        const rect srcRect = *srcRectPtr;
        const rect dstRect = *dstRectPtr;

        // Frame 2: press on source.
        const input_event pressEv[] = {ev_press(srcRect.x + 10.f, srcRect.y + 10.f)};
        ctx.begin_frame({pressEv, 1}, time{}, {800, 600});
        build();
        ctx.end_frame();

        // Frame 3: drag over target (>4px).
        const input_event moveEv[] = {ev_move(dstRect.x + 10.f, dstRect.y + 10.f)};
        ctx.begin_frame({moveEv, 1}, time{}, {800, 600});
        build();
        ctx.end_frame();
        EXPECT_TRUE(ctx.is_dragging());

        // Frame 4: release on target.
        const input_event relEv[] = {ev_release(dstRect.x + 10.f, dstRect.y + 10.f)};
        ctx.begin_frame({relEv, 1}, time{}, {800, 600});
        build();
        ctx.end_frame();

        EXPECT_EQ(receivedValue, 42u);
        EXPECT_FALSE(ctx.is_dragging());
    }

    TEST(ui_game, text_input_accepts_utf8_and_clipboard)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        static string_view fakeClipboard = "World";
        ctx.set_clipboard_callbacks({
            .get = [](void*) -> string_view { return fakeClipboard; },
            .set = [](void*, string_view text) { fakeClipboard = text; },
        });

        char buf[64]{};
        u32 len = 0;
        ctx.focus_text_input({90});

        input_event chars[2]{};
        chars[0].kind = input_event_kind::text_input;
        chars[0].textInput.codepoint = 'H';
        chars[1].kind = input_event_kind::text_input;
        chars[1].textInput.codepoint = 'i';

        ctx.begin_frame({chars, 2}, time{}, {800, 600});
        EXPECT_TRUE(text_input(ctx, {90}, buf, len, sizeof(buf) - 1));
        EXPECT_TRUE(ctx.want_capture_keyboard());
        ctx.end_frame();

        EXPECT_EQ(string_view(buf, len), "Hi");

        // Ctrl+V paste "World"
        input_event pasteEv[2]{};
        pasteEv[0].kind = input_event_kind::keyboard_press;
        pasteEv[0].keyboardPress.key = keyboard_key::left_ctrl;
        pasteEv[1].kind = input_event_kind::keyboard_press;
        pasteEv[1].keyboardPress.key = keyboard_key::v;

        ctx.begin_frame({pasteEv, 2}, time{}, {800, 600});
        EXPECT_TRUE(text_input(ctx, {90}, buf, len, sizeof(buf) - 1));
        ctx.end_frame();

        EXPECT_EQ(string_view(buf, len), "HiWorld");
    }

    TEST(ui_game, tree_node_and_table_layout)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        const layout_id treeId{100};
        const layout_id tableId{101};

        ctx.set_tree_open(treeId, true);

        ctx.begin_frame({}, time{}, {800, 600});
        {
            auto p = panel(ctx, {99}, panel_style{.width = fixed_size(400.f)});
            if (tree_node(ctx, treeId, "Root"_hsv))
            {
                tree_node(ctx, {102}, "Child"_hsv, {.leaf = true});
                tree_pop(ctx);
            }

            if (begin_table(ctx, tableId, 2))
            {
                table_setup_column(ctx, 0, "Name"_hsv, 1.f);
                table_setup_column(ctx, 1, "Value"_hsv, 1.f);
                table_headers_row(ctx);

                table_next_row(ctx);
                table_set_column_index(ctx, 0);
                label(ctx, {103}, "Speed"_hsv);
                table_set_column_index(ctx, 1);
                f32 val = 3.5f;
                drag_float(ctx, {104}, val);

                end_table(ctx);
            }
        }
        ctx.end_frame();

        const rect* const childRect = rect_of(ctx, {102});
        const rect* const tableRect = rect_of(ctx, tableId);
        ASSERT_NE(childRect, nullptr);
        ASSERT_NE(tableRect, nullptr);
        EXPECT_GT(tableRect->height, 0.f);
        EXPECT_GT(childRect->x, 0.f);
    }

    TEST(ui_game, dock_space_split_move_and_prune)
    {
        dock_space dock;
        const h32<dock_node> rootLeaf = dock.add_panel({200}, "Viewport"_hsv);
        EXPECT_EQ(dock.count_live_leaves(), 1u);

        const h32<dock_node> leftLeaf = dock.add_panel({201}, "Hierarchy"_hsv, rootLeaf, dock_zone::left);
        EXPECT_EQ(dock.count_live_leaves(), 2u);
        EXPECT_EQ(dock.find_panel_leaf({201}), leftLeaf);

        // Add Inspector as a tab in the same leaf as Hierarchy.
        const h32<dock_node> tabLeaf = dock.add_panel({202}, "Inspector"_hsv, leftLeaf, dock_zone::center);
        EXPECT_EQ(tabLeaf, leftLeaf);
        EXPECT_EQ(dock.count_live_leaves(), 2u);

        // Move Inspector to the bottom of Viewport.
        const h32<dock_node> vpLeaf = dock.find_panel_leaf({200});
        EXPECT_TRUE(dock.move_panel({202}, vpLeaf, dock_zone::bottom));
        EXPECT_EQ(dock.count_live_leaves(), 3u);

        // Close Hierarchy -> its leaf becomes empty and is pruned.
        EXPECT_TRUE(dock.close_panel({201}));
        EXPECT_EQ(dock.count_live_leaves(), 2u);
        EXPECT_EQ(dock.find_panel_leaf({201}), h32<dock_node>{});

        // Render dock_space and verify visible panels.
        context ctx;
        ASSERT_TRUE(ctx.init());
        ctx.begin_frame({}, time{}, {1000, 600});
        dock.begin_dock_space(ctx, {0.f, 0.f, 1000.f, 600.f});
        EXPECT_EQ(dock.get_visible_panels().size(), 2u);
        dock.end_dock_space(ctx);
        ctx.end_frame();
    }

    TEST(ui_game, card_grid_right_click_hits_each_card)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        const vec2 layoutSize{800, 600};

        auto draw = [&](span<const input_event> events)
        {
            ctx.begin_frame(events, time{}, layoutSize);
            {
                auto p = panel(ctx, {1}, {.width = percent_size(1.f), .height = percent_size(1.f)});

                auto scroll = scroll_area(ctx, {10}, {.height = percent_size(1.f)});

                id_scope cardScope{ctx, "cards"};
                for (u32 i = 1; i <= 5; ++i)
                {
                    auto card = container_builder{}
                                    .id(ctx.make_id(i))
                                    .width(fixed_size(116.f))
                                    .height(fixed_size(92.f))
                                    .background_color({0.2f, 0.2f, 0.2f, 1.f})
                                    .build(ctx.get_layout());
                }
            }
            ctx.end_frame();
        };

        draw({});

        auto makeCardId = [&](u32 i)
        {
            const id_scope cardScope{ctx, "cards"};
            return ctx.make_id(i);
        };

        for (u32 i = 1; i <= 5; ++i)
        {
            const layout_id cardId = makeCardId(i);
            const rect* const card = rect_of(ctx, cardId);
            ASSERT_NE(card, nullptr) << "card " << i;

            const rect cardRect = *card;
            const f32 cx = cardRect.x + cardRect.width * 0.5f;
            const f32 cy = cardRect.y + cardRect.height * 0.5f;

            const input_event events[] = {ev_move(cx, cy), ev_rpress(cx, cy)};
            draw({events, 2});

            EXPECT_EQ(ctx.right_pressed_id(), cardId) << "card " << i;
        }
    }

    TEST(ui_game, floating_window_local_overlays_stay_below_higher_window)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        ctx.begin_frame({}, time{}, {800.f, 600.f});
        {
            {
                auto win0 = container_builder{}
                                .id({1})
                                .width(fixed_size(200.f))
                                .height(fixed_size(200.f))
                                .floating(floating_config{.layer = draw_layer::floating, .layerGroup = 0})
                                .build(ctx.get_layout());

                auto localOverlay = container_builder{}
                                        .id({2})
                                        .width(fixed_size(10.f))
                                        .height(fixed_size(100.f))
                                        .floating(floating_config{})
                                        .build(ctx.get_layout());

                auto nestedOverlay = container_builder{}
                                         .id({3})
                                         .width(fixed_size(10.f))
                                         .height(fixed_size(20.f))
                                         .floating(floating_config{})
                                         .build(ctx.get_layout());
            }

            {
                auto win1 = container_builder{}
                                .id({4})
                                .width(fixed_size(200.f))
                                .height(fixed_size(200.f))
                                .floating(floating_config{.layer = draw_layer::floating, .layerGroup = 1})
                                .build(ctx.get_layout());
            }
        }
        ctx.end_frame();

        const auto& els = ctx.get_layout().previousElements;
        i32 idxWin0 = -1, idxLocal = -1, idxNested = -1, idxWin1 = -1;

        for (i32 i = 0; i < i32(els.size()); ++i)
        {
            if (els[i].elementId == layout_id{1})
                idxWin0 = i;
            else if (els[i].elementId == layout_id{2})
                idxLocal = i;
            else if (els[i].elementId == layout_id{3})
                idxNested = i;
            else if (els[i].elementId == layout_id{4})
                idxWin1 = i;
        }

        ASSERT_NE(idxWin0, -1);
        ASSERT_NE(idxLocal, -1);
        ASSERT_NE(idxNested, -1);
        ASSERT_NE(idxWin1, -1);

        EXPECT_LT(idxWin0, idxLocal);
        EXPECT_LT(idxLocal, idxNested);
        EXPECT_LT(idxNested, idxWin1);
    }

    TEST(ui_game, layout_icon_and_drag_accent_use_current_frame_positions)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        const layout_id treeId{101};
        const layout_id dragId{102};
        const color accent{1.f, 0.f, 0.f, 1.f};
        f32 value = 1.5f;

        auto drawFrame = [&](f32 topSpacerHeight)
        {
            ctx.begin_frame({}, time{}, {800.f, 600.f});
            {
                auto root = panel(ctx,
                    {1},
                    {
                        .padding = {0.f, 0.f, 0.f, 0.f},
                        .direction = layout_direction::top_to_bottom,
                        .width = fixed_size(400.f),
                        .height = fixed_size(400.f),
                    });

                if (topSpacerHeight > 0.f)
                {
                    auto spacer = container_builder{}
                                      .width(fixed_size(100.f))
                                      .height(fixed_size(topSpacerHeight))
                                      .build(ctx.get_layout());
                }

                if (tree_node(ctx, treeId, "Root"_hsv))
                {
                    tree_pop(ctx);
                }

                drag_float(ctx, dragId, value, 0.1f, 0.f, 0.f, fixed_size(120.f), accent);
            }
            ctx.end_frame();
        };

        auto findAccentRect = [&]() -> const draw_command*
        {
            for (const draw_command& cmd : ctx.get_draw_commands())
            {
                if (cmd.kind == draw_command_kind::rect && cmd.fill.r == accent.r && cmd.fill.g == accent.g &&
                    cmd.fill.b == accent.b && cmd.fill.a == accent.a)
                {
                    return &cmd;
                }
            }
            return nullptr;
        };

        auto countChevronLinesNear = [&](const rect& rowRect) -> u32
        {
            u32 count = 0;
            for (const draw_command& cmd : ctx.get_draw_commands())
            {
                if (cmd.kind == draw_command_kind::line && cmd.line.p0.y >= rowRect.y &&
                    cmd.line.p0.y <= rowRect.max().y && cmd.line.p1.y >= rowRect.y &&
                    cmd.line.p1.y <= rowRect.max().y && cmd.line.p0.x >= rowRect.x &&
                    cmd.line.p0.x <= rowRect.x + 24.f)
                {
                    ++count;
                }
            }
            return count;
        };

        // Frame 1: both chevron (icon layout element) and drag_float accent (floating child container)
        // must draw at their current-frame positions even with no previous frame.
        drawFrame(0.f);
        const rect* treeRectPtr1 = rect_of(ctx, treeId);
        const rect* dragRectPtr1 = rect_of(ctx, dragId);
        ASSERT_NE(treeRectPtr1, nullptr);
        ASSERT_NE(dragRectPtr1, nullptr);
        const rect treeRect1 = *treeRectPtr1;
        const rect dragRect1 = *dragRectPtr1;

        const draw_command* accent1 = findAccentRect();
        ASSERT_NE(accent1, nullptr);
        const rect accentRect1 = accent1->rect.bounds;
        EXPECT_FLOAT_EQ(accentRect1.width, 3.f);
        EXPECT_GE(accentRect1.x, dragRect1.x);
        EXPECT_LE(accentRect1.max().x, dragRect1.max().x);
        EXPECT_GE(accentRect1.y, dragRect1.y);
        EXPECT_LE(accentRect1.max().y, dragRect1.max().y);
        EXPECT_EQ(countChevronLinesNear(treeRect1), 2u);

        // Frame 2: shift both widgets down and verify both decorations move immediately with zero lag.
        drawFrame(48.f);
        const rect* treeRectPtr2 = rect_of(ctx, treeId);
        const rect* dragRectPtr2 = rect_of(ctx, dragId);
        ASSERT_NE(treeRectPtr2, nullptr);
        ASSERT_NE(dragRectPtr2, nullptr);
        const rect treeRect2 = *treeRectPtr2;
        const rect dragRect2 = *dragRectPtr2;
        ASSERT_GT(dragRect2.y, dragRect1.y);

        const draw_command* accent2 = findAccentRect();
        ASSERT_NE(accent2, nullptr);
        const rect accentRect2 = accent2->rect.bounds;
        EXPECT_FLOAT_EQ(accentRect2.y - accentRect1.y, dragRect2.y - dragRect1.y);
        EXPECT_EQ(countChevronLinesNear(treeRect2), 2u);
    }

    TEST(ui_game, custom_registered_icon_draws_with_current_rect)
    {
        context ctx;
        ASSERT_TRUE(ctx.init());

        u32 drawCount = 0;
        auto drawCustom = [&](const icon_draw_context& drawCtx, dynamic_array<draw_command>& out)
        {
            ++drawCount;
            draw_command cmd{};
            cmd.kind = draw_command_kind::rect;
            cmd.fill = drawCtx.color;
            cmd.rect = {.bounds = drawCtx.bounds};
            out.push_back(cmd);
        };
        const icon_id customIcon = ctx.register_icon(drawCustom);

        ASSERT_TRUE(customIcon);

        const layout_id iconElemId{201};
        const color tint{0.2f, 0.8f, 0.4f, 1.f};

        ctx.begin_frame({}, time{}, {800.f, 600.f});
        {
            auto root = panel(ctx,
                {1},
                {
                    .padding = {10.f, 10.f, 12.f, 12.f},
                    .width = fixed_size(200.f),
                    .height = fixed_size(200.f),
                });

            add_icon(ctx.get_layout(),
                {
                    .elementId = iconElemId,
                    .icon = customIcon,
                    .color = tint,
                    .size = 16.f,
                });
        }
        ctx.end_frame();

        EXPECT_EQ(drawCount, 1u);
        const rect* iconRect = rect_of(ctx, iconElemId);
        ASSERT_NE(iconRect, nullptr);

        bool found = false;
        for (const draw_command& cmd : ctx.get_draw_commands())
        {
            if (cmd.kind == draw_command_kind::rect && cmd.fill.r == tint.r && cmd.fill.g == tint.g &&
                cmd.fill.b == tint.b && cmd.fill.a == tint.a)
            {
                EXPECT_FLOAT_EQ(cmd.rect.bounds.x, iconRect->x);
                EXPECT_FLOAT_EQ(cmd.rect.bounds.y, iconRect->y);
                EXPECT_FLOAT_EQ(cmd.rect.bounds.width, 16.f);
                EXPECT_FLOAT_EQ(cmd.rect.bounds.height, 16.f);
                found = true;
            }
        }
        EXPECT_TRUE(found);
    }

    TEST(ui_game, dock_space_maximize_and_restore)
    {
        dock_space dock;
        const h32<dock_node> root = dock.root();
        const layout_id viewportId{301};
        const layout_id hierarchyId{302};
        const layout_id floatingId{303};

        dock.add_panel(viewportId, "Viewport"_hsv, root, dock_zone::center);
        dock.add_panel(hierarchyId, "Hierarchy"_hsv, root, dock_zone::left);
        dock.add_panel(floatingId, "Floating"_hsv, root, dock_zone::center);
        dock.undock_panel(floatingId, {50.f, 50.f, 200.f, 150.f});

        context ctx;
        ASSERT_TRUE(ctx.init());

        const rect bounds{0.f, 0.f, 1000.f, 600.f};

        // Maximizing a floating panel is a no-op.
        dock.toggle_maximized_panel(floatingId);
        EXPECT_FALSE(dock.maximized_panel());

        // Maximizing a docked panel shows only that panel filling the full dock_space bounds.
        dock.toggle_maximized_panel(viewportId);
        EXPECT_EQ(dock.maximized_panel(), viewportId);

        ctx.begin_frame({}, time{}, {1000.f, 600.f});
        dock.begin_dock_space(ctx, bounds);
        ASSERT_EQ(dock.get_visible_panels().size(), 1u);
        EXPECT_EQ(dock.get_visible_panels()[0].panelId, viewportId);
        EXPECT_FLOAT_EQ(dock.get_visible_panels()[0].contentRect.x, bounds.x);
        EXPECT_FLOAT_EQ(dock.get_visible_panels()[0].contentRect.y, bounds.y);
        EXPECT_FLOAT_EQ(dock.get_visible_panels()[0].contentRect.width, bounds.width);
        EXPECT_FLOAT_EQ(dock.get_visible_panels()[0].contentRect.height, bounds.height);
        dock.end_dock_space(ctx);
        ctx.end_frame();

        // Toggling again restores all panels (2 docked + 1 floating).
        dock.toggle_maximized_panel(viewportId);
        EXPECT_FALSE(dock.maximized_panel());

        ctx.begin_frame({}, time{}, {1000.f, 600.f});
        dock.begin_dock_space(ctx, bounds);
        EXPECT_EQ(dock.get_visible_panels().size(), 3u);
        dock.end_dock_space(ctx);
        ctx.end_frame();

        // Closing the maximized panel clears maximized state.
        dock.toggle_maximized_panel(viewportId);
        EXPECT_EQ(dock.maximized_panel(), viewportId);
        EXPECT_TRUE(dock.close_panel(viewportId));
        EXPECT_FALSE(dock.maximized_panel());
    }
}
