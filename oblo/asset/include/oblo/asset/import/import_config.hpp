#pragma once

#include <oblo/asset/import/artifact_target.hpp>
#include <oblo/core/string/cstring_view.hpp>
#include <oblo/core/string/string.hpp>
#include <oblo/properties/serialization/data_document.hpp>

namespace oblo
{
    struct import_config
    {
        string sourceFile;
        data_document settings;
        cstring_view workDir;
        artifact_target target{};
        bool skipSourceFiles = false;
    };
}