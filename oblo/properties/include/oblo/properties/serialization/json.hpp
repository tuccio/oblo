#pragma once

#include <oblo/core/expected.hpp>
#include <oblo/core/string/cstring_view.hpp>
#include <oblo/core/string/string_view.hpp>

namespace oblo
{
    class data_document;
    class string_builder;
}

namespace oblo::json
{
    expected<> read(data_document& doc, cstring_view source);
    expected<> read_string(data_document& doc, string_view jsonText);

    expected<> write(const data_document& doc, cstring_view destination);
    expected<> write_string(const data_document& doc, string_builder& outJson);
}