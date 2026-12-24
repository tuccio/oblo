#pragma once

#include <oblo/core/unique_ptr.hpp>

#include <cstdio>

namespace oblo::filesystem
{
    struct file_deleter
    {
        void operator()(FILE* f) const noexcept
        {
            std::fclose(f);
        }
    };

    using file_ptr = unique_ptr<FILE, file_deleter>;
}