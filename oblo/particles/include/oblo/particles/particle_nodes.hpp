#pragma once

#include <oblo/core/string/cstring_view.hpp>
#include <oblo/core/uuid.hpp>

namespace oblo
{
    class node_graph_registry;
}

namespace oblo::particle_nodes
{
    // Event root nodes
    inline constexpr uuid on_spawn_id = "6c3cb646-48c4-4f17-b0e2-f3d2551ed80e"_uuid;
    inline constexpr uuid on_update_id = "26340ab1-6d35-4c4e-a0bb-f4cafcce3300"_uuid;

    // Convenience setup node
    inline constexpr uuid init_particle_id = "0c2d101c-710c-4659-85d0-cabbee67ac77"_uuid;

    // Attribute get nodes (pure)
    inline constexpr uuid get_position_id = "b22a7b4e-aefa-49a9-be0f-1c1cbf8830c3"_uuid;
    inline constexpr uuid get_velocity_id = "13c60631-3c71-4263-8feb-e48bd8e6c309"_uuid;
    inline constexpr uuid get_age_id = "c7c64b7f-e898-4a4b-a9bc-2a3f17473441"_uuid;
    inline constexpr uuid get_lifetime_id = "51b4032f-0193-47dd-8eed-29cf55f7fdda"_uuid;
    inline constexpr uuid get_normalized_age_id = "96e80155-1fee-4794-983c-101a868b71cc"_uuid;
    inline constexpr uuid get_size_id = "c2a61c31-c18f-4733-9560-b17bde142a5e"_uuid;
    inline constexpr uuid get_color_id = "1370b574-a9b7-452a-9599-3c696097da9f"_uuid;
    inline constexpr uuid get_rotation_id = "b248b43a-c631-43d9-ac2f-50be37e09741"_uuid;
    inline constexpr uuid get_emissive_id = "d73e2421-eb30-4f8e-a224-93d898ed764f"_uuid;

    // Attribute set nodes (mutating)
    inline constexpr uuid set_position_id = "12504c58-c242-44ac-9b93-f75c63089a0b"_uuid;
    inline constexpr uuid set_velocity_id = "bd80d068-1bfe-4338-bfb6-3640963b8c92"_uuid;
    inline constexpr uuid set_age_id = "0d5f1e34-f32c-45c0-95d5-d8ce35340d28"_uuid;
    inline constexpr uuid set_lifetime_id = "1bd64ccb-8ef1-4c8c-b613-f938dbf9443c"_uuid;
    inline constexpr uuid set_size_id = "9530d6dc-e859-43a2-adc6-966508ab7620"_uuid;
    inline constexpr uuid set_color_id = "e3549830-54b1-43d0-8fac-3a55f745b6b8"_uuid;
    inline constexpr uuid set_rotation_id = "2dcfe436-0e42-4124-9cd8-bdb4b4387ccf"_uuid;
    inline constexpr uuid set_emissive_id = "51ef9f52-9519-4ef3-9f63-433e476be39c"_uuid;

    // Force / motion helper nodes (mutating)
    inline constexpr uuid add_gravity_id = "afce503a-a5a9-4f1c-8d53-0ee7714ea6ad"_uuid;
    inline constexpr uuid apply_drag_id = "d8f5fbc2-bcef-4575-ad6e-0aa7081bb7e8"_uuid;
    inline constexpr uuid integrate_velocity_id = "b4f0791b-54bf-4528-9d57-b3d1dac5db36"_uuid;

    // Lifecycle nodes (mutating)
    inline constexpr uuid kill_particle_id = "dbb7cb48-402c-4c0c-8722-8975ff6d19e3"_uuid;
    inline constexpr uuid kill_if_id = "7fa2eefb-99fc-45f9-8787-91dd7b3d7fdb"_uuid;

    // Built-in input nodes (pure)
    inline constexpr uuid delta_time_id = "892c204e-a008-466b-9a43-0253d1b8f2d4"_uuid;
    inline constexpr uuid total_time_id = "dfcf6bd1-06af-4b27-86f8-18863f1c7f49"_uuid;
    inline constexpr uuid emitter_position_id = "4886d28d-e854-4f9c-a89d-5098a8dc23c6"_uuid;
    inline constexpr uuid random_float_id = "f1a7d8c1-5422-4a8a-8ecd-90705253e8a8"_uuid;

    // Comparison / logic helper nodes
    inline constexpr uuid less_than_f32_id = "2b33e614-6e33-4181-8d57-4a76214873b6"_uuid;
    inline constexpr uuid greater_than_f32_id = "eb592eea-489a-48ae-bd31-3383c3c05ddb"_uuid;

    // Color / vec4 nodes
    inline constexpr uuid color_constant_id = "640dd7f9-2002-4455-8d43-a196d4459218"_uuid;
    inline constexpr uuid make_vec4_id = "81840ea9-7984-486a-9770-04f20d344210"_uuid;

    void register_particle_nodes(node_graph_registry& registry);
}
