#pragma once

#include <oblo/core/type_id.hpp>
#include <oblo/core/types.hpp>
#include <oblo/ecs/forward.hpp>
#include <oblo/modules/utility/provider_service.hpp>

namespace oblo::ui
{
    class context;
}

namespace oblo::editor
{
    class service_context;

    struct inspector_extension_context
    {
        ui::context& ui;
        const service_context& services;
        ecs::entity entity{};
        byte* data{};
    };

    struct inspector_extension_descriptor
    {
        type_id componentType{};
        bool (*draw)(const inspector_extension_context& ctx){};
    };

    using inspector_extension_provider = provider_service<inspector_extension_descriptor>;
}
