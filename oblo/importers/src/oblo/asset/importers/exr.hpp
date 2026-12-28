#pragma once

#include <oblo/asset/import/file_importer.hpp>
#include <oblo/asset/import/import_artifact.hpp>

#include <oblo/core/string/string.hpp>

namespace oblo::importers
{
    class exr final : public file_importer
    {
    public:
        bool init(const import_config& config, import_preview& preview) override;
        bool import(import_context context) override;
        file_import_results get_results() override;

    private:
        string m_source;
        import_artifact m_result{};
    };
}
