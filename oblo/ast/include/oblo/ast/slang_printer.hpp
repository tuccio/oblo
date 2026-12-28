#pragma once

#include <oblo/core/expected.hpp>
#include <oblo/core/string/hashed_string_view.hpp>
#include <oblo/core/string/string_builder.hpp>

namespace oblo
{
    class abstract_syntax_tree;

    struct slang_printer_options
    {
        string_view indent{"    "};
    };

    class slang_printer
    {
    public:
        expected<> emit(
            const abstract_syntax_tree& ast, string_builder& out, const slang_printer_options& options = {}) const;

        static string_view map_type_name(hashed_string_view typeName);
    };
}
