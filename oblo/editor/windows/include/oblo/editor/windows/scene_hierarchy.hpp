#pragma once

#include <oblo/core/types.hpp>
#include <oblo/ecs/forward.hpp>
#include <oblo/ui/ui.hpp>

namespace oblo::editor
{
    class editor_world;
    struct window_update_context;

    class scene_hierarchy final
    {
    public:
        ~scene_hierarchy();

        void init(const window_update_context& ctx);
        bool update(const window_update_context& ctx);

    private:
        struct entity_stack_entry
        {
            ecs::entity id;
            u32 ancestorsToPop;
            bool forceExpand;
        };

        editor_world* m_editorWorld{};
        u32 m_lastRefreshEvent{};
        vec2 m_contextMenuPos{};
        dynamic_array<entity_stack_entry> m_entityStack;

        ecs::entity m_renameEntity{};
        char m_renameBuffer[128]{};
        u32 m_renameLength{};
        bool m_renameNeedsFocus{false};
    };
}
