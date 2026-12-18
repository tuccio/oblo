#ifdef _WIN32

    #include <oblo/core/filesystem/filesystem.hpp>
    #include <oblo/core/invoke/function_ref.hpp>
    #include <oblo/core/platform/platform_win32.hpp>
    #include <oblo/core/string/string_builder.hpp>

    #include <Windows.h>

namespace oblo::filesystem
{
    struct walk_entry::impl
    {
        WIN32_FIND_DATAW ffd{};
    };

    expected<> walk(cstring_view directory, walk_cb visit)
    {
        walk_entry::impl impl;

        wchar_t wDir[MAX_PATH];
        auto outIt = win32::convert_path(directory, wDir);

        constexpr wchar_t suffix[] = L"\\*";

        if (usize(outIt - wDir) < sizeof(suffix))
        {
            // Not enough space in the buffer
            return "Failed to access filesystem"_err;
        }

        std::memcpy(outIt, suffix, sizeof(suffix));

        HANDLE hFind = FindFirstFileW(wDir, &impl.ffd);

        if (hFind == INVALID_HANDLE_VALUE)
        {
            return "Failed to access filesystem"_err;
        }

        walk_entry entry;
        entry.m_impl = &impl;

        do
        {
            const wchar_t* const name = impl.ffd.cFileName;

            if (name[0] == L'.' && (name[1] == L'\0' || (name[1] == L'.' && name[2] == L'\0')))
            {
                continue;
            }

            const auto r = visit(entry);

            if (r == walk_result::stop)
            {
                break;
            }
        } while (FindNextFileW(hFind, &impl.ffd) != 0);

        const auto dwError = GetLastError();

        if (dwError != ERROR_NO_MORE_FILES)
        {
            return "Failed to access filesystem"_err;
        }

        FindClose(hFind);

        return no_error;
    }

    void walk_entry::append_filename(string_builder& out) const
    {
        out.append(m_impl->ffd.cFileName);
    }

    bool walk_entry::is_regular_file() const
    {
        OBLO_ASSERT(m_impl);
        return (m_impl->ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
    }

    bool walk_entry::is_directory() const
    {
        OBLO_ASSERT(m_impl);
        return (m_impl->ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    }
}

#endif