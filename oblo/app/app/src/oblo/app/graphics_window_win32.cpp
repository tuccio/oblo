#include <oblo/app/graphics_engine.hpp>
#include <oblo/app/graphics_window.hpp>
#include <oblo/app/graphics_window_context.hpp>
#include <oblo/app/window_event_processor.hpp>
#include <oblo/core/unreachable.hpp>
#include <oblo/input/input_queue.hpp>
#include <oblo/modules/module_manager.hpp>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN

#include <Windows.h>
#include <Windowsx.h>

#include <dwmapi.h>

#pragma comment(lib, "dwmapi.lib")

namespace oblo
{
    struct win32_window_access
    {
        static u16& high_surrogate(graphics_window& w) noexcept
        {
            return w.m_highSurrogate;
        }
    };

    namespace
    {
        // This is used to handle WM_MOVE when moving maximized windows across different monitors
        bool g_MaybeMovingToNewMonitor = false;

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

        // DWMWA_USE_IMMERSIVE_DARK_MODE, available since Windows 10 20H1 (build 18985)
        constexpr DWORD DWMWA_USE_IMMERSIVE_DARK_MODE = 20;

        constexpr UINT_PTR k_modal_loop_timer_id = 1u;

        // Applies the immersive dark mode to the non-client area (title bar, caption buttons, menus) of the window,
        // matching the system color setting. Without this a top-level window always gets a white title bar on
        // Windows 11.
        void apply_dark_title_bar(HWND hWnd)
        {
            DWORD lightTheme = 1;
            DWORD size = sizeof(lightTheme);

            // SystemUsesLightTheme (0 = dark) controls the title bar appearance on Windows 11.
            if (RegGetValueA(HKEY_CURRENT_USER,
                    "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                    "SystemUsesLightTheme",
                    RRF_RT_REG_DWORD,
                    nullptr,
                    &lightTheme,
                    &size) != ERROR_SUCCESS)
            {
                return;
            }

            const BOOL useDarkMode = lightTheme == 0 ? TRUE : FALSE;

            DwmSetWindowAttribute(hWnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &useDarkMode, sizeof(useDarkMode));
        }

        // DWMWA_WINDOW_CORNER_PREFERENCE, available since Windows 11 (build 22000). Fails harmlessly on older systems.
        constexpr DWORD DWMWA_WINDOW_CORNER_PREFERENCE = 33;
        constexpr DWORD DWMWCP_DONOTROUND = 1;
        constexpr DWORD DWMWCP_ROUND = 2;

        void apply_corner_preference(HWND hWnd, bool isMaximized)
        {
            const DWORD preference = isMaximized ? DWMWCP_DONOTROUND : DWMWCP_ROUND;
            DwmSetWindowAttribute(hWnd, DWMWA_WINDOW_CORNER_PREFERENCE, &preference, sizeof(preference));
        }

        bool is_app_style_borderless(DWORD style)
        { // Check whether we have window_style::app borderless (i.e. WS_CAPTION should not be set, but
            // WS_POPUP | WS_THICKFRAME should be)
            constexpr auto expected = WS_POPUP | WS_THICKFRAME;
            constexpr auto check = expected | WS_CAPTION;

            return (style & check) == expected;
        }

        constexpr mouse_key win32_map_mouse_key(u8 key)
        {
            switch (key)
            {
            case VK_LBUTTON:
                return mouse_key::left;

            case VK_RBUTTON:
                return mouse_key::right;

            case VK_MBUTTON:
                return mouse_key::middle;

            default:
                return mouse_key::enum_max;
            }
        }

        keyboard_key win32_map_keyboard_key(WPARAM key)
        {
            if (key >= 'A' && key <= 'Z')
            {
                return keyboard_key(u32(keyboard_key::a) + (key - 'A'));
            }

            if (key >= '0' && key <= '9')
            {
                return keyboard_key(u32(keyboard_key::num_0) + (key - '0'));
            }

            switch (key)
            {
            case VK_CONTROL:
                return keyboard_key::left_ctrl;
            case VK_SHIFT:
                return keyboard_key::left_shift;
            case VK_LWIN:
                return keyboard_key::left_super;
            case VK_RWIN:
                return keyboard_key::right_super;
            case VK_BACK:
                return keyboard_key::backspace;
            case VK_DELETE:
                return keyboard_key::del;
            case VK_ESCAPE:
                return keyboard_key::escape;
            case VK_RETURN:
                return keyboard_key::enter;
            case VK_SPACE:
                return keyboard_key::space;
            case VK_LEFT:
                return keyboard_key::left;
            case VK_RIGHT:
                return keyboard_key::right;
            case VK_UP:
                return keyboard_key::up;
            case VK_DOWN:
                return keyboard_key::down;
            case VK_TAB:
                return keyboard_key::tab;
            case VK_HOME:
                return keyboard_key::home;
            case VK_END:
                return keyboard_key::end;
            case VK_OEM_MINUS:
                return keyboard_key::minus;
            case VK_OEM_PERIOD:
                return keyboard_key::period;
            case VK_F1:
                return keyboard_key::f1;
            case VK_F2:
                return keyboard_key::f2;
            case VK_F3:
                return keyboard_key::f3;
            case VK_F4:
                return keyboard_key::f4;
            case VK_F5:
                return keyboard_key::f5;
            case VK_F6:
                return keyboard_key::f6;
            case VK_F7:
                return keyboard_key::f7;
            case VK_F8:
                return keyboard_key::f8;
            case VK_F9:
                return keyboard_key::f9;
            case VK_F10:
                return keyboard_key::f10;
            case VK_F11:
                return keyboard_key::f11;
            case VK_F12:
                return keyboard_key::f12;
            }

            return keyboard_key::enum_max;
        }

        time win32_convert_time(DWORD time)
        {
            return time::from_milliseconds(i64(time));
        }

        LRESULT CALLBACK WindowProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
        {
            // Not sure yet if this can be obtained somehow from the Win32 API, maybe dwmapi has something
            static constexpr i32 invisibleBorderSize = 7;

            graphics_window* const window = std::bit_cast<graphics_window*>(GetWindowLongPtrW(hWnd, GWLP_USERDATA));

            switch (uMsg)
            {
            case WM_GETMINMAXINFO:
                if (const auto style = GetWindowStyle(hWnd); is_app_style_borderless(style))
                {
                    // Clamp the size of our borderless window to the work area, this way we don't render the window
                    // over the task bar, which is not desirable in the app style.
                    const HMONITOR monitor = MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST);

                    MONITORINFO monitorInfo{
                        .cbSize = sizeof(MONITORINFO),
                    };

                    RECT rect;

                    if (GetMonitorInfoA(monitor, &monitorInfo))
                    {
                        rect = monitorInfo.rcWork;
                    }
                    else
                    {
                        SystemParametersInfoA(SPI_GETWORKAREA, sizeof(RECT), &rect, 0);
                    }

                    auto* const minMaxInfo = reinterpret_cast<MINMAXINFO*>(lParam);
                    const UINT dpi = GetDpiForWindow(hWnd);
                    const i32 pad = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                    const i32 frameX = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + pad;
                    const i32 frameY = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + pad;

                    minMaxInfo->ptMaxPosition.x = rect.left - monitorInfo.rcMonitor.left - frameX;
                    minMaxInfo->ptMaxPosition.y = rect.top - monitorInfo.rcMonitor.top - frameY;
                    minMaxInfo->ptMaxSize.x = (rect.right - rect.left) + frameX * 2;
                    minMaxInfo->ptMaxSize.y = (rect.bottom - rect.top) + frameY * 2;
                    return 0;
                }

                break;

            case WM_MOVE: {
                // When moving the window between different monitors using windows key + arrow, we want to make sure we
                // resize the window to match the screen size.
                // In order to do it we process WM_MOVE, but with extra care to avoid reprocessing WM_MOVE recursively,
                // using a global flag.
                if (const auto style = GetWindowStyle(hWnd);
                    !g_MaybeMovingToNewMonitor && window && is_app_style_borderless(style) && IsZoomed(hWnd))
                {
                    g_MaybeMovingToNewMonitor = true;
                    window->restore();
                    window->maximize();
                    g_MaybeMovingToNewMonitor = false;
                }
                break;
            }

            case WM_SIZE:
                if (is_app_style_borderless(GetWindowStyle(hWnd)))
                {
                    // Square corners when maximized, rounded otherwise (Windows 11)
                    apply_corner_preference(hWnd, wParam == SIZE_MAXIMIZED);
                }

                if (window && get_graphics_window_context(window))
                {
                    const UINT width = LOWORD(lParam);
                    const UINT height = HIWORD(lParam);

                    graphics_window_context* const graphicsCtx = get_graphics_window_context(window);
                    graphicsCtx->on_resize(width, height);
                }
                return 0;

            case WM_CLOSE:
                if (window)
                {
                    window->destroy();
                }
                return 0;

            case WM_ENTERSIZEMOVE:
                if (window)
                {
                    SetTimer(hWnd, k_modal_loop_timer_id, 16, nullptr);
                }
                return 0;

            case WM_EXITSIZEMOVE:
                if (window)
                {
                    KillTimer(hWnd, k_modal_loop_timer_id);
                    window->set_moving(false);
                }
                return 0;

            case WM_MOVING:
                if (window)
                {
                    window->set_moving(true);
                    window->invoke_modal_loop_callback();
                }
                break;

            case WM_TIMER:
                if (wParam == k_modal_loop_timer_id)
                {
                    if (window)
                    {
                        window->invoke_modal_loop_callback();
                    }
                    return 0;
                }
                break;

            case WM_DWMCOLORIZATIONCOLORCHANGED:
                if (window)
                {
                    apply_dark_title_bar(hWnd);
                }
                break;

            case WM_NCCALCSIZE: {

                if (const auto style = GetWindowStyle(hWnd); is_app_style_borderless(style))
                {
                    // Our borderless windows have an invisible frame in order to be resizable and enable the Windows
                    // aero snap features. When maximized we make the client area match the monitor work area exactly,
                    // so the content is neither clipped by the invisible border nor drawn over the task bar.
                    if (IsZoomed(hWnd) && wParam)
                    {
                        NCCALCSIZE_PARAMS* const params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);

                        const HMONITOR monitor = MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST);

                        MONITORINFO monitorInfo{
                            .cbSize = sizeof(MONITORINFO),
                        };

                        if (GetMonitorInfoA(monitor, &monitorInfo))
                        {
                            params->rgrc[0] = monitorInfo.rcWork;
                        }
                        else
                        {
                            params->rgrc[0].left += invisibleBorderSize;
                            params->rgrc[0].top += invisibleBorderSize;
                        }
                    }

                    return 0;
                }

                break;
            }

            case WM_NCMOUSEMOVE: {
                // Keep the UI hover state in sync while the cursor is over the custom caption area, and ask for a
                // leave notification so we can clear it afterwards.
                if (window)
                {
                    if (input_queue* const inputQueue = window->get_input_queue())
                    {
                        POINT p = {.x = GET_X_LPARAM(lParam), .y = GET_Y_LPARAM(lParam)};
                        ScreenToClient(hWnd, &p);

                        inputQueue->push({
                            .kind = input_event_kind::mouse_move,
                            .timestamp = win32_convert_time(GetMessageTime()),
                            .mouseMove = {.x = f32(p.x), .y = f32(p.y)},
                        });
                    }

                    TRACKMOUSEEVENT track{
                        .cbSize = sizeof(TRACKMOUSEEVENT),
                        .dwFlags = TME_LEAVE | TME_NONCLIENT,
                        .hwndTrack = hWnd,
                    };

                    TrackMouseEvent(&track);
                }

                break;
            }

            case WM_NCMOUSELEAVE: {
                if (!window)
                {
                    break;
                }

                POINT pt{};
                RECT rc{};
                if (GetCursorPos(&pt) && ScreenToClient(hWnd, &pt) && GetClientRect(hWnd, &rc) && PtInRect(&rc, pt))
                {
                    break;
                }

                if (input_queue* const inputQueue = window->get_input_queue())
                {
                    inputQueue->push({
                        .kind = input_event_kind::mouse_move,
                        .timestamp = win32_convert_time(GetMessageTime()),
                        .mouseMove = {.x = -10000.f, .y = -10000.f},
                    });
                }

                break;
            }

            case WM_NCHITTEST: {
                // Let the default procedure handle resizing areas
                const LRESULT hit = DefWindowProcW(hWnd, uMsg, wParam, lParam);
                switch (hit)
                {
                case HTNOWHERE:
                case HTRIGHT:
                case HTLEFT:
                case HTTOPLEFT:
                case HTTOP:
                case HTTOPRIGHT:
                case HTBOTTOMRIGHT:
                case HTBOTTOM:
                case HTBOTTOMLEFT: {
                    return hit;
                }
                }

                if (window)
                {
                    if (auto& hitTest = get_graphics_window_hit_test(window))
                    {
                        POINT p = {
                            .x = GET_X_LPARAM(lParam),
                            .y = GET_Y_LPARAM(lParam),
                        };

                        ScreenToClient(hWnd, &p);

                        if (p.x < 0 || p.y < 0)
                        {
                            return hit;
                        }

                        switch (hitTest({u32(p.x), u32(p.y)}))
                        {
                        case hit_test_result::normal:
                            return HTCLIENT;
                        case hit_test_result::draggable:
                            return HTCAPTION;
                        case hit_test_result::resize_top_left:
                            return HTTOPLEFT;
                        case hit_test_result::resize_top:
                            return HTTOP;
                        case hit_test_result::resize_top_right:
                            return HTTOPRIGHT;
                        case hit_test_result::resize_right:
                            return HTRIGHT;
                        case hit_test_result::resize_bottom_right:
                            return HTBOTTOMRIGHT;
                        case hit_test_result::resize_bottom:
                            return HTBOTTOM;
                        case hit_test_result::resize_bottom_left:
                            return HTBOTTOMLEFT;
                        case hit_test_result::resize_left:
                            return HTLEFT;
                        case hit_test_result::maximize_button:
                            return HTMAXBUTTON;
                        }
                    }
                }

                return HTCLIENT;
            }

            case WM_LBUTTONDOWN:
            case WM_RBUTTONDOWN:
            case WM_MBUTTONDOWN: {
                if (!window)
                {
                    break;
                }

                const WPARAM key = uMsg == WM_LBUTTONDOWN ? VK_LBUTTON
                    : uMsg == WM_RBUTTONDOWN              ? VK_RBUTTON
                                                          : VK_MBUTTON;
                const mouse_key mouseKey = win32_map_mouse_key(key);
                window->set_captured_button(mouseKey, true);

                if (GetCapture() != hWnd)
                {
                    SetCapture(hWnd);
                }

                if (input_queue* const inputQueue = window->get_input_queue())
                {
                    inputQueue->push({
                        .kind = input_event_kind::mouse_press,
                        .timestamp = win32_convert_time(GetMessageTime()),
                        .mousePress =
                            {
                                .key = mouseKey,
                                .x = f32(GET_X_LPARAM(lParam)),
                                .y = f32(GET_Y_LPARAM(lParam)),
                            },
                    });
                }
                break;
            }

            case WM_LBUTTONUP:
            case WM_RBUTTONUP:
            case WM_MBUTTONUP: {
                const WPARAM key = uMsg == WM_LBUTTONUP ? VK_LBUTTON : uMsg == WM_RBUTTONUP ? VK_RBUTTON : VK_MBUTTON;
                const mouse_key mouseKey = win32_map_mouse_key(key);

                if (window)
                {
                    window->set_captured_button(mouseKey, false);
                }

                if (GetCapture() == hWnd && (wParam & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON)) == 0)
                {
                    ReleaseCapture();
                }

                if (!window)
                {
                    break;
                }

                if (input_queue* const inputQueue = window->get_input_queue())
                {
                    inputQueue->push({
                        .kind = input_event_kind::mouse_release,
                        .timestamp = win32_convert_time(GetMessageTime()),
                        .mouseRelease =
                            {
                                .key = mouseKey,
                                .x = f32(GET_X_LPARAM(lParam)),
                                .y = f32(GET_Y_LPARAM(lParam)),
                            },
                    });
                }
                break;
            }

            case WM_CAPTURECHANGED: {
                if (!window || std::bit_cast<HWND>(lParam) == hWnd)
                {
                    break;
                }

                const flags<mouse_key> heldButtons = window->consume_captured_buttons();

                if (heldButtons != flags<mouse_key>{})
                {
                    if (input_queue* const inputQueue = window->get_input_queue())
                    {
                        POINT pt{};
                        GetCursorPos(&pt);
                        ScreenToClient(hWnd, &pt);
                        const time ts = win32_convert_time(GetMessageTime());

                        for (const mouse_key key : {mouse_key::left, mouse_key::right, mouse_key::middle})
                        {
                            if (heldButtons.contains(key))
                            {
                                inputQueue->push({
                                    .kind = input_event_kind::mouse_release,
                                    .timestamp = ts,
                                    .mouseRelease =
                                        {
                                            .key = key,
                                            .x = f32(pt.x),
                                            .y = f32(pt.y),
                                        },
                                });
                            }
                        }
                    }
                }
                break;
            }

            case WM_MOUSEMOVE: {
                if (!window)
                {
                    break;
                }
                if (input_queue* const inputQueue = window->get_input_queue())
                {
                    inputQueue->push({
                        .kind = input_event_kind::mouse_move,
                        .timestamp = win32_convert_time(GetMessageTime()),
                        .mouseMove =
                            {
                                .x = f32(GET_X_LPARAM(lParam)),
                                .y = f32(GET_Y_LPARAM(lParam)),
                            },
                    });
                }
                break;
            }

            case WM_KEYDOWN: {
                if (!window)
                {
                    break;
                }
                if (input_queue* const inputQueue = window->get_input_queue())
                {
                    inputQueue->push({
                        .kind = input_event_kind::keyboard_press,
                        .timestamp = win32_convert_time(GetMessageTime()),
                        .keyboardPress =
                            {
                                .key = win32_map_keyboard_key(wParam),
                            },
                    });
                }
                break;
            }

            case WM_KEYUP: {
                if (!window)
                {
                    break;
                }
                if (input_queue* const inputQueue = window->get_input_queue())
                {
                    inputQueue->push({
                        .kind = input_event_kind::keyboard_release,
                        .timestamp = win32_convert_time(GetMessageTime()),
                        .keyboardRelease =
                            {
                                .key = win32_map_keyboard_key(wParam),
                            },
                    });
                }
                break;
            }

            case WM_CHAR: {
                if (!window)
                {
                    break;
                }

                u16& highSurrogate = win32_window_access::high_surrogate(*window);
                const u32 unit = u32(wParam);
                u32 codepoint = 0;

                if (unit >= 0xD800u && unit <= 0xDBFFu)
                {
                    highSurrogate = u16(unit);
                    break;
                }
                else if (unit >= 0xDC00u && unit <= 0xDFFFu)
                {
                    if (highSurrogate != 0)
                    {
                        codepoint = 0x10000u + (((u32(highSurrogate) - 0xD800u) << 10) | (unit - 0xDC00u));
                        highSurrogate = 0;
                    }
                    else
                    {
                        break;
                    }
                }
                else
                {
                    highSurrogate = 0;
                    if (unit < 0x20u || unit == 0x7Fu)
                    {
                        break;
                    }
                    codepoint = unit;
                }

                if (input_queue* const inputQueue = window->get_input_queue())
                {
                    inputQueue->push({
                        .kind = input_event_kind::text_input,
                        .timestamp = win32_convert_time(GetMessageTime()),
                        .textInput =
                            {
                                .codepoint = codepoint,
                            },
                    });
                }
                break;
            }

            case WM_MOUSEWHEEL: {
                if (!window)
                {
                    break;
                }

                if (input_queue* const inputQueue = window->get_input_queue())
                {
                    POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                    ScreenToClient(hWnd, &pt);
                    inputQueue->push({
                        .kind = input_event_kind::mouse_wheel,
                        .timestamp = win32_convert_time(GetMessageTime()),
                        .mouseWheel =
                            {
                                .deltaX = 0.f,
                                .deltaY = f32(GET_WHEEL_DELTA_WPARAM(wParam)) / f32(WHEEL_DELTA),
                                .x = f32(pt.x),
                                .y = f32(pt.y),
                            },
                    });
                }
                break;
            }
            }

            return DefWindowProcW(hWnd, uMsg, wParam, lParam);
        }

        class win32_window_class
        {
        public:
            static constexpr const wchar_t* class_name = L"oblo::graphics_window";

            inline static ATOM class_atom{};

            win32_window_class()
            {
                m_wc = {
                    .lpfnWndProc = WindowProc,
                    .hInstance = GetModuleHandleW(nullptr),
                    .hCursor = LoadCursor(nullptr, IDC_ARROW),
                    .lpszClassName = class_name,
                };

                SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
                class_atom = RegisterClassW(&m_wc);
            }

            ~win32_window_class()
            {
                UnregisterClassW(m_wc.lpszClassName, m_wc.hInstance);
            }

        private:
            WNDCLASSW m_wc{};
        };

        static win32_window_class g_wndClass;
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
        m_highSurrogate = other.m_highSurrogate;

        other.m_impl = nullptr;
        other.m_graphicsContext = nullptr;
        other.m_inputQueue = nullptr;
        other.m_hitTest = {};
        other.m_modalLoopCallback = {};
        other.m_isMoving = false;
        other.m_justFinishedMoving = false;
        other.m_inModalLoopCallback = false;
        other.m_capturedButtons = {};
        other.m_highSurrogate = 0;

        if (m_impl)
        {
            SetWindowLongPtrW(static_cast<HWND>(m_impl), GWLP_USERDATA, std::bit_cast<LONG_PTR>(this));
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
        m_highSurrogate = other.m_highSurrogate;

        other.m_impl = nullptr;
        other.m_graphicsContext = nullptr;
        other.m_inputQueue = nullptr;
        other.m_hitTest = {};
        other.m_modalLoopCallback = {};
        other.m_isMoving = false;
        other.m_justFinishedMoving = false;
        other.m_inModalLoopCallback = false;
        other.m_capturedButtons = {};
        other.m_highSurrogate = 0;

        if (m_impl)
        {
            SetWindowLongPtrW(static_cast<HWND>(m_impl), GWLP_USERDATA, std::bit_cast<LONG_PTR>(this));
        }

        return *this;
    }

    bool graphics_window::create(const graphics_window_initializer& initializer)
    {
        OBLO_ASSERT(!m_impl);

        DWORD style;

        if (initializer.isBorderless)
        {
            switch (initializer.style)
            {
            case window_style::app:
                style = WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_THICKFRAME;
                break;

            default:
                style = WS_POPUP;
            }
        }
        else
        {
            style = WS_OVERLAPPEDWINDOW;
        }

        if (initializer.isMaximized)
        {
            style |= WS_MAXIMIZE;
        }

        const auto w = initializer.windowWidth ? initializer.windowWidth : 1280;
        const auto h = initializer.windowHeight ? initializer.windowHeight : 720;

        const int defaultPos = initializer.isBorderless ? 0 : CW_USEDEFAULT;
        const int x = initializer.hasPosition ? initializer.windowX : defaultPos;
        const int y = initializer.hasPosition ? initializer.windowY : defaultPos;

        wchar_t wideTitle[256]{};
        if (!initializer.title.empty())
        {
            MultiByteToWideChar(CP_UTF8,
                0,
                initializer.title.c_str(),
                int(initializer.title.size()),
                wideTitle,
                int(std::size(wideTitle) - 1));
        }

        const HWND hWnd = CreateWindowExW(0,
            g_wndClass.class_name,
            wideTitle,
            style,
            x,
            y,
            w,
            h,
            nullptr,
            nullptr,
            GetModuleHandleW(nullptr),
            nullptr);

        if (!hWnd)
        {
            return false;
        }

        SetWindowLongPtrW(hWnd, GWLP_USERDATA, std::bit_cast<LONG_PTR>(this));

        m_impl = hWnd;

        apply_dark_title_bar(hWnd);

        if (initializer.isBorderless && initializer.style == window_style::app)
        {
            // Gives the borderless window a drop shadow
            const MARGINS margins{0, 0, 0, 1};
            DwmExtendFrameIntoClientArea(hWnd, &margins);

            apply_corner_preference(hWnd, initializer.isMaximized);
        }

        set_hidden(initializer.isHidden);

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
            const HWND hWnd = std::bit_cast<HWND>(m_impl);
            SetWindowLongPtrW(hWnd, GWLP_USERDATA, 0);
            DestroyWindow(hWnd);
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
        return IsZoomed(std::bit_cast<HWND>(m_impl)) != 0;
    }

    bool graphics_window::is_minimized() const
    {
        return IsIconic(std::bit_cast<HWND>(m_impl)) != 0;
    }

    void graphics_window::maximize()
    {
        ShowWindow(std::bit_cast<HWND>(m_impl), SW_MAXIMIZE);
    }

    void graphics_window::minimize()
    {
        ShowWindow(std::bit_cast<HWND>(m_impl), SW_MINIMIZE);
    }

    void graphics_window::restore()
    {
        ShowWindow(std::bit_cast<HWND>(m_impl), SW_RESTORE);
    }

    void graphics_window::bring_to_front()
    {
        const HWND hwnd = std::bit_cast<HWND>(m_impl);

        if (!hwnd)
        {
            return;
        }

        if (IsIconic(hwnd))
        {
            ShowWindow(hwnd, SW_RESTORE);
        }

        BringWindowToTop(hwnd);
        SetForegroundWindow(hwnd);
    }

    bool graphics_window::is_hidden() const
    {
        return IsWindowVisible(std::bit_cast<HWND>(m_impl)) == 0;
    }

    void graphics_window::set_hidden(bool hide)
    {
        ShowWindow(std::bit_cast<HWND>(m_impl), hide ? SW_HIDE : SW_SHOW);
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

    vec2u graphics_window::get_size() const
    {
        RECT rect;
        GetClientRect(std::bit_cast<HWND>(m_impl), &rect);
        return {static_cast<u32>(rect.right - rect.left), static_cast<u32>(rect.bottom - rect.top)};
    }

    vec2i graphics_window::get_position() const
    {
        RECT rect{};
        GetWindowRect(std::bit_cast<HWND>(m_impl), &rect);
        return {i32(rect.left), i32(rect.top)};
    }

    void graphics_window::set_position(vec2i pos)
    {
        if (m_impl)
        {
            SetWindowPos(std::bit_cast<HWND>(m_impl),
                nullptr,
                pos.x,
                pos.y,
                0,
                0,
                SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    vec2i graphics_window::client_to_screen(vec2i clientPos) const
    {
        POINT pt{clientPos.x, clientPos.y};
        if (m_impl)
        {
            ClientToScreen(std::bit_cast<HWND>(m_impl), &pt);
        }
        return {i32(pt.x), i32(pt.y)};
    }

    vec2i graphics_window::screen_to_client(vec2i screenPos) const
    {
        POINT pt{screenPos.x, screenPos.y};
        if (m_impl)
        {
            ScreenToClient(std::bit_cast<HWND>(m_impl), &pt);
        }
        return {i32(pt.x), i32(pt.y)};
    }

    bool graphics_window::is_moving() const
    {
        return m_isMoving;
    }

    vec2i graphics_window::get_cursor_screen_position()
    {
        POINT pt{};
        GetCursorPos(&pt);
        return {i32(pt.x), i32(pt.y)};
    }

    bool graphics_window::is_left_mouse_down()
    {
        const int vk = GetSystemMetrics(SM_SWAPBUTTON) != 0 ? VK_RBUTTON : VK_LBUTTON;
        return (GetAsyncKeyState(vk) & 0x8000) != 0;
    }

    void graphics_window::clamp_to_visible_monitor(
        vec2i& screenPos, vec2u& size, u32 titleBarHeight, vec2i fallbackScreenPos)
    {
        const i32 tbH = max(1, i32(titleBarHeight));
        const RECT titleBarRect{
            screenPos.x,
            screenPos.y,
            screenPos.x + max(1, i32(size.x)),
            screenPos.y + tbH,
        };

        HMONITOR mon = MonitorFromRect(&titleBarRect, MONITOR_DEFAULTTONULL);
        if (!mon)
        {
            const POINT pt{fallbackScreenPos.x, fallbackScreenPos.y};
            mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
        }

        MONITORINFO mi{.cbSize = sizeof(mi)};
        if (mon && GetMonitorInfoW(mon, &mi))
        {
            const RECT& work = mi.rcWork;
            const i32 workW = max(1, i32(work.right - work.left));
            const i32 workH = max(1, i32(work.bottom - work.top));

            const i32 clampedW = min(max(1, i32(size.x)), workW);
            const i32 clampedH = min(max(1, i32(size.y)), workH);
            size = {u32(clampedW), u32(clampedH)};

            screenPos.x = min(max(screenPos.x, i32(work.left)), i32(work.right) - clampedW);
            screenPos.y = min(max(screenPos.y, i32(work.top)), i32(work.bottom) - clampedH);
        }
    }

    string_view graphics_window::get_clipboard_text(dynamic_array<char>& outBuffer)
    {
        outBuffer.clear();
        if (!OpenClipboard(nullptr))
        {
            return {};
        }

        if (HANDLE data = GetClipboardData(CF_UNICODETEXT))
        {
            if (const auto* wstr = static_cast<const wchar_t*>(GlobalLock(data)))
            {
                const int needed = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
                if (needed > 1)
                {
                    outBuffer.resize(usize(needed - 1));
                    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, outBuffer.data(), needed - 1, nullptr, nullptr);
                }
                GlobalUnlock(data);
            }
        }

        CloseClipboard();
        return {outBuffer.data(), outBuffer.size()};
    }

    void graphics_window::set_clipboard_text(string_view text)
    {
        if (!OpenClipboard(nullptr))
        {
            return;
        }

        EmptyClipboard();
        const int wlen =
            text.empty() ? 1 : MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0) + 1;
        if (wlen > 0)
        {
            if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, usize(wlen) * sizeof(wchar_t)))
            {
                if (auto* dst = static_cast<wchar_t*>(GlobalLock(mem)))
                {
                    if (!text.empty())
                    {
                        MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), dst, wlen - 1);
                    }
                    dst[wlen - 1] = L'\0';
                    GlobalUnlock(mem);
                    if (!SetClipboardData(CF_UNICODETEXT, mem))
                    {
                        GlobalFree(mem);
                    }
                }
                else
                {
                    GlobalFree(mem);
                }
            }
        }

        CloseClipboard();
    }

    void graphics_window::set_cursor_shape(window_cursor_shape shape)
    {
        LPCTSTR idc = IDC_ARROW;
        switch (shape)
        {
        case window_cursor_shape::arrow:
            idc = IDC_ARROW;
            break;
        case window_cursor_shape::ibeam:
            idc = IDC_IBEAM;
            break;
        case window_cursor_shape::hand:
            idc = IDC_HAND;
            break;
        case window_cursor_shape::resize_ew:
            idc = IDC_SIZEWE;
            break;
        case window_cursor_shape::resize_ns:
            idc = IDC_SIZENS;
            break;
        case window_cursor_shape::resize_nesw:
            idc = IDC_SIZENESW;
            break;
        case window_cursor_shape::resize_nwse:
            idc = IDC_SIZENWSE;
            break;
        case window_cursor_shape::move:
            idc = IDC_SIZEALL;
            break;
        }
        SetCursor(LoadCursor(nullptr, idc));
    }

    void graphics_window::set_cursor_captured(bool captured)
    {
        static bool s_captured = false;
        const HWND hWnd = std::bit_cast<HWND>(m_impl);

        if (captured == s_captured)
        {
            if (captured && hWnd)
            {
                RECT rc{};
                if (GetClientRect(hWnd, &rc))
                {
                    POINT tl{rc.left, rc.top};
                    POINT br{rc.right, rc.bottom};
                    ClientToScreen(hWnd, &tl);
                    ClientToScreen(hWnd, &br);
                    RECT clip{tl.x, tl.y, br.x, br.y};
                    ClipCursor(&clip);
                }
            }
            return;
        }

        s_captured = captured;
        if (captured)
        {
            if (hWnd)
            {
                RECT rc{};
                if (GetClientRect(hWnd, &rc))
                {
                    POINT center{(rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2};
                    ClientToScreen(hWnd, &center);
                    SetCursorPos(center.x, center.y);

                    POINT tl{rc.left, rc.top};
                    POINT br{rc.right, rc.bottom};
                    ClientToScreen(hWnd, &tl);
                    ClientToScreen(hWnd, &br);
                    RECT clip{tl.x, tl.y, br.x, br.y};
                    ClipCursor(&clip);
                }
            }
            SetCursor(nullptr);
            while (ShowCursor(FALSE) >= 0)
            {
            }
        }
        else
        {
            ClipCursor(nullptr);
            while (ShowCursor(TRUE) < 0)
            {
            }
            SetCursor(LoadCursor(nullptr, IDC_ARROW));
        }
    }

    void graphics_window::set_output(h32<frame_graph_subgraph> sg, string_view output)
    {
        if (m_graphicsContext)
        {
            m_graphicsContext->set_output(sg, output);
        }
    }

    f32 graphics_window::get_dpi_scale() const
    {
        const HWND hWnd = std::bit_cast<HWND>(m_impl);
        const UINT dpi = hWnd ? GetDpiForWindow(hWnd) : USER_DEFAULT_SCREEN_DPI;
        return dpi > 0u ? f32(dpi) / f32(USER_DEFAULT_SCREEN_DPI) : 1.f;
    }

    native_window_handle graphics_window::get_native_handle() const
    {
        return m_impl;
    }

    void graphics_window::set_icon(u32 w, u32 h, span<const byte> data)
    {
        using bitmap_ptr = unique_ptr<HBITMAP__, decltype([](HBITMAP h) { DeleteObject(h); })>;

        const HWND hWnd = std::bit_cast<HWND>(m_impl);

        dynamic_array<u32> pixels;
        pixels.resize_default(data.size() / 4);

        for (u32 i = 0, j = 0; i < data.size(); ++j, i += 4)
        {
            const u32 r = u32(data[i]);
            const u32 g = u32(data[i + 1]);
            const u32 b = u32(data[i + 2]);
            const u32 a = u32(data[i + 3]);
            pixels[j] = b | (g << 8) | (r << 16) | (a << 24);
        }

        BITMAPV5HEADER bi = {
            .bV5Size = sizeof(BITMAPV5HEADER),
            .bV5Width = static_cast<LONG>(w),
            .bV5Height = -static_cast<LONG>(h), // Negative for top-down DI
            .bV5Planes = 1,
            .bV5BitCount = 32,
            .bV5Compression = BI_RGB,
        };

        const HDC hDC = GetDC(nullptr);

        if (!hDC)
        {
            return;
        }

        const bitmap_ptr hColor{CreateDIBitmap(hDC,
            reinterpret_cast<BITMAPINFOHEADER*>(&bi),
            CBM_INIT,
            pixels.data(),
            reinterpret_cast<BITMAPINFO*>(&bi),
            DIB_RGB_COLORS)};

        ReleaseDC(nullptr, hDC);

        const bitmap_ptr hMask{CreateBitmap(w, h, 1, 1, nullptr)};

        if (!hColor || !hMask)
        {
            return;
        }

        ICONINFO iconInfo = {
            .fIcon = TRUE,
            .hbmMask = hMask.get(),
            .hbmColor = hColor.get(),
        };

        HICON hIcon = CreateIconIndirect(&iconInfo);

        if (hIcon)
        {
            SendMessage(hWnd, WM_SETICON, ICON_SMALL, (LPARAM) hIcon);
            SendMessage(hWnd, WM_SETICON, ICON_BIG, (LPARAM) hIcon);
        }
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
        MSG msg;

        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT)
            {
                return false;
            }

            TranslateMessage(&msg);
            DispatchMessageW(&msg);

            if (m_windowEventDispatcher.dispatch)
            {
                m_windowEventDispatcher.dispatch(&msg);
            }
        }

        return true;
    }
}