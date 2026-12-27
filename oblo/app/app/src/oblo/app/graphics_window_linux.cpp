#include <oblo/app/graphics_engine.hpp>
#include <oblo/app/graphics_window.hpp>
#include <oblo/app/graphics_window_context.hpp>
#include <oblo/app/window_event_processor.hpp>
#include <oblo/input/input_queue.hpp>
#include <oblo/modules/module_manager.hpp>

#include <SDL.h>

namespace oblo
{
    namespace
    {
        graphics_window_context* get_graphics_window_context(graphics_window* w);
        const hit_test_fn& get_graphics_window_hit_test(graphics_window* w);

        template <auto Ctx, auto Hit>
        struct private_accessor
        {
            friend graphics_window_context* get_graphics_window_context(graphics_window* w)
            {
                return w->*Ctx;
            }

            friend const hit_test_fn& get_graphics_window_hit_test(graphics_window* w)
            {
                return w->*Hit;
            }
        };

        template struct private_accessor<&graphics_window::m_graphicsContext, &graphics_window::m_hitTest>;

        constexpr mouse_key sdl_map_mouse_key(u8 button)
        {
            switch (button)
            {
            case SDL_BUTTON_LEFT:
                return mouse_key::left;

            case SDL_BUTTON_RIGHT:
                return mouse_key::right;

            case SDL_BUTTON_MIDDLE:
                return mouse_key::middle;

            default:
                return mouse_key::enum_max;
            }
        }

        keyboard_key sdl_map_keyboard_key(SDL_Keycode key)
        {
            if (key >= SDLK_a && key <= SDLK_z)
            {
                return keyboard_key(u32(keyboard_key::a) + (key - SDLK_a));
            }

            switch (key)
            {
            case SDLK_LCTRL:
                return keyboard_key::left_ctrl;
            case SDLK_LSHIFT:
                return keyboard_key::left_shift;
            }

            return keyboard_key::enum_max;
        }

        time sdl_convert_time(Uint32 timestamp)
        {
            return time::from_milliseconds(i64(timestamp));
        }

        graphics_window* find_window(SDL_Window* sdlWindow)
        {
            return static_cast<graphics_window*>(SDL_GetWindowData(sdlWindow, "oblo::graphics_window"));
        }
    }

    graphics_window::graphics_window() = default;

    graphics_window::graphics_window(graphics_window&& other) noexcept
    {
        m_impl = other.m_impl;
        m_graphicsContext = other.m_graphicsContext;
        m_inputQueue = other.m_inputQueue;
        m_hitTest = other.m_hitTest;
        m_modalLoopCallback = other.m_modalLoopCallback;
        m_isMoving = other.m_isMoving;
        m_justFinishedMoving = other.m_justFinishedMoving;
        m_inModalLoopCallback = other.m_inModalLoopCallback;
        m_capturedButtons = other.m_capturedButtons;

        other.m_impl = nullptr;
        other.m_graphicsContext = nullptr;
        other.m_inputQueue = nullptr;
        other.m_hitTest = {};
        other.m_modalLoopCallback = {};
        other.m_isMoving = false;
        other.m_justFinishedMoving = false;
        other.m_inModalLoopCallback = false;
        other.m_capturedButtons = {};

        if (m_impl)
        {
            SDL_SetWindowData(static_cast<SDL_Window*>(m_impl), "oblo::graphics_window", this);
        }
    }

    graphics_window::~graphics_window()
    {
        destroy();
    }

    graphics_window& graphics_window::operator=(graphics_window&& other) noexcept
    {
        if (this == &other)
        {
            return *this;
        }

        destroy();

        m_impl = other.m_impl;
        m_graphicsContext = other.m_graphicsContext;
        m_inputQueue = other.m_inputQueue;
        m_hitTest = other.m_hitTest;
        m_modalLoopCallback = other.m_modalLoopCallback;
        m_isMoving = other.m_isMoving;
        m_justFinishedMoving = other.m_justFinishedMoving;
        m_inModalLoopCallback = other.m_inModalLoopCallback;
        m_capturedButtons = other.m_capturedButtons;

        other.m_impl = nullptr;
        other.m_graphicsContext = nullptr;
        other.m_inputQueue = nullptr;
        other.m_hitTest = {};
        other.m_modalLoopCallback = {};
        other.m_isMoving = false;
        other.m_justFinishedMoving = false;
        other.m_inModalLoopCallback = false;
        other.m_capturedButtons = {};

        if (m_impl)
        {
            SDL_SetWindowData(static_cast<SDL_Window*>(m_impl), "oblo::graphics_window", this);
        }

        return *this;
    }

    bool graphics_window::create(const graphics_window_initializer& initializer)
    {
        OBLO_ASSERT(!m_impl);

        const u32 w = initializer.windowWidth ? initializer.windowWidth : 1280;
        const u32 h = initializer.windowHeight ? initializer.windowHeight : 720;

        u32 flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE;

        if (initializer.isHidden)
        {
            flags |= SDL_WINDOW_HIDDEN;
        }

        if (initializer.isBorderless)
        {
            flags |= SDL_WINDOW_BORDERLESS;
        }

        if (initializer.isMaximized)
        {
            flags |= SDL_WINDOW_MAXIMIZED;
        }

        const int posX = initializer.hasPosition ? initializer.windowX : SDL_WINDOWPOS_CENTERED;
        const int posY = initializer.hasPosition ? initializer.windowY : SDL_WINDOWPOS_CENTERED;

        SDL_Window* const sdlWindow = SDL_CreateWindow(initializer.title.c_str(), posX, posY, i32(w), i32(h), flags);

        if (!sdlWindow)
        {
            return false;
        }

        SDL_SetWindowData(sdlWindow, "oblo::graphics_window", this);

        m_impl = sdlWindow;

        return true;
    }

    void graphics_window::destroy()
    {
        if (m_graphicsContext)
        {
            m_graphicsContext->on_destroy();
            m_graphicsContext = nullptr;
        }

        if (m_impl)
        {
            SDL_DestroyWindow(static_cast<SDL_Window*>(m_impl));
            m_impl = nullptr;
        }
    }

    bool graphics_window::initialize_graphics()
    {
        if (!is_open())
        {
            return false;
        }

        auto* const gfxEngine = module_manager::get().find_unique_service<graphics_engine>();

        if (!gfxEngine)
        {
            return false;
        }

        const auto [w, h] = get_size();
        m_graphicsContext = gfxEngine->create_context(get_native_handle(), w, h);

        return m_graphicsContext != nullptr;
    }

    bool graphics_window::is_ready() const
    {
        return m_impl && m_graphicsContext;
    }

    bool graphics_window::is_open() const
    {
        return m_impl;
    }

    bool graphics_window::is_maximized() const
    {
        return (SDL_GetWindowFlags(static_cast<SDL_Window*>(m_impl)) & SDL_WINDOW_MAXIMIZED) != 0;
    }

    bool graphics_window::is_minimized() const
    {
        return (SDL_GetWindowFlags(static_cast<SDL_Window*>(m_impl)) & SDL_WINDOW_MINIMIZED) != 0;
    }

    void graphics_window::maximize()
    {
        SDL_MaximizeWindow(static_cast<SDL_Window*>(m_impl));
    }

    void graphics_window::minimize()
    {
        SDL_MinimizeWindow(static_cast<SDL_Window*>(m_impl));
    }

    void graphics_window::restore()
    {
        SDL_RestoreWindow(static_cast<SDL_Window*>(m_impl));
    }

    void graphics_window::bring_to_front()
    {
        if (auto* win = static_cast<SDL_Window*>(m_impl))
        {
            SDL_RaiseWindow(win);
        }
    }

    bool graphics_window::is_hidden() const
    {
        return (SDL_GetWindowFlags(static_cast<SDL_Window*>(m_impl)) & SDL_WINDOW_HIDDEN) != 0;
    }

    void graphics_window::set_hidden(bool hide)
    {
        SDL_Window* const sdlWindow = static_cast<SDL_Window*>(m_impl);

        if (hide)
        {
            SDL_HideWindow(sdlWindow);
        }
        else
        {
            SDL_ShowWindow(sdlWindow);
        }
    }

    void graphics_window::set_custom_hit_test(const hit_test_fn& f)
    {
        m_hitTest = f;
    }

    void graphics_window::set_modal_loop_callback(const modal_loop_fn& f)
    {
        m_modalLoopCallback = f;
    }

    void graphics_window::invoke_modal_loop_callback()
    {
        if (m_modalLoopCallback && !m_inModalLoopCallback)
        {
            m_inModalLoopCallback = true;
            m_modalLoopCallback();
            m_inModalLoopCallback = false;
        }
    }

    vec2i graphics_window::get_position() const
    {
        int x{};
        int y{};
        if (m_impl)
        {
            SDL_GetWindowPosition(static_cast<SDL_Window*>(m_impl), &x, &y);
        }
        return {x, y};
    }

    void graphics_window::set_position(vec2i pos)
    {
        if (m_impl)
        {
            SDL_SetWindowPosition(static_cast<SDL_Window*>(m_impl), pos.x, pos.y);
        }
    }

    vec2i graphics_window::client_to_screen(vec2i clientPos) const
    {
        const vec2i pos = get_position();
        return {pos.x + clientPos.x, pos.y + clientPos.y};
    }

    vec2i graphics_window::screen_to_client(vec2i screenPos) const
    {
        const vec2i pos = get_position();
        return {screenPos.x - pos.x, screenPos.y - pos.y};
    }

    bool graphics_window::is_moving() const
    {
        return m_isMoving;
    }

    vec2i graphics_window::get_cursor_screen_position()
    {
        int x{};
        int y{};
        SDL_GetGlobalMouseState(&x, &y);
        return {x, y};
    }

    bool graphics_window::is_left_mouse_down()
    {
        return (SDL_GetGlobalMouseState(nullptr, nullptr) & SDL_BUTTON(SDL_BUTTON_LEFT)) != 0;
    }

    void graphics_window::clamp_to_visible_monitor(vec2i&, vec2u&, u32, vec2i) {}

    string_view graphics_window::get_clipboard_text(dynamic_array<char>& outBuffer)
    {
        outBuffer.clear();
        if (char* text = SDL_GetClipboardText())
        {
            const string_view sv{text};
            outBuffer.assign(sv.begin(), sv.end());
            SDL_free(text);
        }
        return {outBuffer.data(), outBuffer.size()};
    }

    void graphics_window::set_clipboard_text(string_view text)
    {
        string z;
        z.assign(text);
        SDL_SetClipboardText(z.c_str());
    }

    void graphics_window::set_cursor_shape(window_cursor_shape) {}

    void graphics_window::set_cursor_captured(bool) {}

    void graphics_window::set_output(h32<frame_graph_subgraph> sg, string_view output)
    {
        if (m_graphicsContext)
        {
            m_graphicsContext->set_output(sg, output);
        }
    }

    vec2u graphics_window::get_size() const
    {
        int w{};
        int h{};

        SDL_GetWindowSize(static_cast<SDL_Window*>(m_impl), &w, &h);

        return {u32(w), u32(h)};
    }

    f32 graphics_window::get_dpi_scale() const
    {
        return 1.f;
    }

    native_window_handle graphics_window::get_native_handle() const
    {
        return m_impl;
    }

    void graphics_window::set_icon(u32 w, u32 h, span<const byte> data)
    {
        SDL_Window* const sdlWindow = static_cast<SDL_Window*>(m_impl);

        // Our pixel data is laid out as BGRA in memory, i.e. little-endian value b | (g << 8) | (r << 16) | (a << 24)
        SDL_Surface* const surface = SDL_CreateRGBSurfaceFrom(const_cast<byte*>(data.data()),
            i32(w),
            i32(h),
            32,
            i32(w * 4),
            0x00FF0000,
            0x0000FF00,
            0x000000FF,
            0xFF000000);

        if (!surface)
        {
            return;
        }

        SDL_SetWindowIcon(sdlWindow, surface);
        SDL_FreeSurface(surface);
    }

    void graphics_window::set_input_queue(input_queue* inputQueue)
    {
        m_inputQueue = inputQueue;
    }

    input_queue* graphics_window::get_input_queue() const
    {
        return m_inputQueue;
    }

    void window_event_processor::set_event_dispatcher(const window_event_dispatcher& dispatcher)
    {
        m_windowEventDispatcher = dispatcher;
    }

    bool window_event_processor::process_events() const
    {
        SDL_Event event;

        while (SDL_PollEvent(&event))
        {
            switch (event.type)
            {
            case SDL_QUIT:
                return false;

            case SDL_WINDOWEVENT: {
                SDL_Window* const sdlWindow = SDL_GetWindowFromID(event.window.windowID);
                graphics_window* const window = sdlWindow ? find_window(sdlWindow) : nullptr;

                if (!window)
                {
                    break;
                }

                switch (event.window.event)
                {
                case SDL_WINDOWEVENT_RESIZED:
                case SDL_WINDOWEVENT_SIZE_CHANGED:
                    if (graphics_window_context* const ctx = get_graphics_window_context(window))
                    {
                        ctx->on_resize(u32(event.window.data1), u32(event.window.data2));
                    }
                    break;

                case SDL_WINDOWEVENT_CLOSE:
                    window->destroy();
                    break;
                }

                break;
            }

            case SDL_MOUSEBUTTONDOWN:
            case SDL_MOUSEBUTTONUP: {
                graphics_window* const window = find_window(SDL_GetWindowFromID(event.button.windowID));
                input_queue* const inputQueue = window ? window->get_input_queue() : nullptr;

                if (inputQueue)
                {
                    const bool pressed = event.type == SDL_MOUSEBUTTONDOWN;

                    if (pressed)
                    {
                        inputQueue->push({
                            .kind = input_event_kind::mouse_press,
                            .timestamp = sdl_convert_time(event.button.timestamp),
                            .mousePress =
                                {
                                    .key = sdl_map_mouse_key(event.button.button),
                                    .x = f32(event.button.x),
                                    .y = f32(event.button.y),
                                },
                        });
                    }
                    else
                    {
                        inputQueue->push({
                            .kind = input_event_kind::mouse_release,
                            .timestamp = sdl_convert_time(event.button.timestamp),
                            .mouseRelease =
                                {
                                    .key = sdl_map_mouse_key(event.button.button),
                                    .x = f32(event.button.x),
                                    .y = f32(event.button.y),
                                },
                        });
                    }
                }

                break;
            }

            case SDL_MOUSEMOTION: {
                graphics_window* const window = find_window(SDL_GetWindowFromID(event.motion.windowID));
                input_queue* const inputQueue = window ? window->get_input_queue() : nullptr;

                if (inputQueue)
                {
                    inputQueue->push({
                        .kind = input_event_kind::mouse_move,
                        .timestamp = sdl_convert_time(event.motion.timestamp),
                        .mouseMove =
                            {
                                .x = f32(event.motion.x),
                                .y = f32(event.motion.y),
                            },
                    });
                }

                break;
            }

            case SDL_KEYDOWN:
            case SDL_KEYUP: {
                graphics_window* const window = find_window(SDL_GetWindowFromID(event.key.windowID));
                input_queue* const inputQueue = window ? window->get_input_queue() : nullptr;

                if (inputQueue)
                {
                    const bool pressed = event.type == SDL_KEYDOWN;

                    if (pressed)
                    {
                        inputQueue->push({
                            .kind = input_event_kind::keyboard_press,
                            .timestamp = sdl_convert_time(event.key.timestamp),
                            .keyboardPress =
                                {
                                    .key = sdl_map_keyboard_key(event.key.keysym.sym),
                                },
                        });
                    }
                    else
                    {
                        inputQueue->push({
                            .kind = input_event_kind::keyboard_release,
                            .timestamp = sdl_convert_time(event.key.timestamp),
                            .keyboardRelease =
                                {
                                    .key = sdl_map_keyboard_key(event.key.keysym.sym),
                                },
                        });
                    }
                }

                break;
            }
            }

            if (m_windowEventDispatcher.dispatch)
            {
                m_windowEventDispatcher.dispatch(&event);
            }
        }

        return true;
    }
}
