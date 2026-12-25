#pragma once

#include <oblo/core/any.hpp>
#include <oblo/core/forward.hpp>
#include <oblo/core/type_id.hpp>
#include <oblo/core/uuid.hpp>

namespace oblo
{
    class cstring_view;
    class data_document;

    using create_resource_fn = void* (*) ();
    using destroy_resource_fn = void (*)(void*);
    using load_resource_fn = expected<> (*)(void* resource, cstring_view source, const any& userdata);
    using apply_resource_override_fn = expected<> (*)(
        cstring_view baseArtifactPath, cstring_view outputArtifactPath, const data_document& patch, const any& userdata);

    struct resource_type_descriptor
    {
        type_id typeId;
        uuid typeUuid;
        create_resource_fn create;
        destroy_resource_fn destroy;
        load_resource_fn load;
        apply_resource_override_fn applyOverride{};
        any userdata;
    };
}