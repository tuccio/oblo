#include <oblo/renderer/nrd/nrd_runner.hpp>

#include <oblo/core/debug.hpp>
#include <oblo/core/utility.hpp>
#include <oblo/gpu/gpu_instance.hpp>
#include <oblo/gpu/structs.hpp>
#include <oblo/log/log.hpp>
#include <oblo/math/mat4.hpp>
#include <oblo/math/vec2u.hpp>

#include <cstring>

namespace oblo
{
    namespace
    {
        gpu::image_format convert_nrd_format(nrd::Format format)
        {
            switch (format)
            {
            case nrd::Format::R8_UNORM:
                return gpu::image_format::r8_unorm;
            case nrd::Format::R8_SNORM:
                return gpu::image_format::r8_snorm;
            case nrd::Format::R8_UINT:
                return gpu::image_format::r8_uint;
            case nrd::Format::R8_SINT:
                return gpu::image_format::r8_sint;
            case nrd::Format::RG8_UNORM:
                return gpu::image_format::r8g8_unorm;
            case nrd::Format::RG8_SNORM:
                return gpu::image_format::r8g8_snorm;
            case nrd::Format::RG8_UINT:
                return gpu::image_format::r8g8_uint;
            case nrd::Format::RG8_SINT:
                return gpu::image_format::r8g8_sint;
            case nrd::Format::RGBA8_UNORM:
                return gpu::image_format::r8g8b8a8_unorm;
            case nrd::Format::RGBA8_SNORM:
                return gpu::image_format::r8g8b8a8_snorm;
            case nrd::Format::RGBA8_UINT:
                return gpu::image_format::r8g8b8a8_uint;
            case nrd::Format::RGBA8_SINT:
                return gpu::image_format::r8g8b8a8_sint;
            case nrd::Format::RGBA8_SRGB:
                return gpu::image_format::r8g8b8a8_srgb;
            case nrd::Format::R16_UNORM:
                return gpu::image_format::r16_unorm;
            case nrd::Format::R16_SNORM:
                return gpu::image_format::r16_snorm;
            case nrd::Format::R16_UINT:
                return gpu::image_format::r16_uint;
            case nrd::Format::R16_SINT:
                return gpu::image_format::r16_sint;
            case nrd::Format::R16_SFLOAT:
                return gpu::image_format::r16_sfloat;
            case nrd::Format::RG16_UNORM:
                return gpu::image_format::r16g16_unorm;
            case nrd::Format::RG16_SNORM:
                return gpu::image_format::r16g16_snorm;
            case nrd::Format::RG16_UINT:
                return gpu::image_format::r16g16_uint;
            case nrd::Format::RG16_SINT:
                return gpu::image_format::r16g16_sint;
            case nrd::Format::RG16_SFLOAT:
                return gpu::image_format::r16g16_sfloat;
            case nrd::Format::RGBA16_UNORM:
                return gpu::image_format::r16g16b16a16_unorm;
            case nrd::Format::RGBA16_SNORM:
                return gpu::image_format::r16g16b16a16_snorm;
            case nrd::Format::RGBA16_UINT:
                return gpu::image_format::r16g16b16a16_uint;
            case nrd::Format::RGBA16_SINT:
                return gpu::image_format::r16g16b16a16_sint;
            case nrd::Format::RGBA16_SFLOAT:
                return gpu::image_format::r16g16b16a16_sfloat;
            case nrd::Format::R32_UINT:
                return gpu::image_format::r32_uint;
            case nrd::Format::R32_SINT:
                return gpu::image_format::r32_sint;
            case nrd::Format::R32_SFLOAT:
                return gpu::image_format::r32_sfloat;
            case nrd::Format::RG32_UINT:
                return gpu::image_format::r32g32_uint;
            case nrd::Format::RG32_SINT:
                return gpu::image_format::r32g32_sint;
            case nrd::Format::RG32_SFLOAT:
                return gpu::image_format::r32g32_sfloat;
            case nrd::Format::RGB32_UINT:
                return gpu::image_format::r32g32b32_uint;
            case nrd::Format::RGB32_SINT:
                return gpu::image_format::r32g32b32_sint;
            case nrd::Format::RGB32_SFLOAT:
                return gpu::image_format::r32g32b32_sfloat;
            case nrd::Format::RGBA32_UINT:
                return gpu::image_format::r32g32b32a32_uint;
            case nrd::Format::RGBA32_SINT:
                return gpu::image_format::r32g32b32a32_sint;
            case nrd::Format::RGBA32_SFLOAT:
                return gpu::image_format::r32g32b32a32_sfloat;
            case nrd::Format::R10_G10_B10_A2_UNORM:
                return gpu::image_format::a2b10g10r10_unorm_pack32;
            case nrd::Format::R10_G10_B10_A2_UINT:
                return gpu::image_format::a2b10g10r10_uint_pack32;
            case nrd::Format::R11_G11_B10_UFLOAT:
                return gpu::image_format::b10g11r11_ufloat_pack32;
            case nrd::Format::R9_G9_B9_E5_UFLOAT:
                return gpu::image_format::e5b9g9r9_ufloat_pack32;
            default:
                OBLO_ASSERT(false);
                return gpu::image_format::undefined;
            }
        }

        gpu::sampler_descriptor make_nrd_sampler_desc(nrd::Sampler sampler)
        {
            const auto filter =
                sampler == nrd::Sampler::LINEAR_CLAMP ? gpu::sampler_filter::linear : gpu::sampler_filter::nearest;

            return gpu::sampler_descriptor{
                .magFilter = filter,
                .minFilter = filter,
                .mipmapMode = gpu::sampler_mipmap_mode::nearest,
                .addressModeU = gpu::sampler_address_mode::clamp_to_edge,
                .addressModeV = gpu::sampler_address_mode::clamp_to_edge,
                .addressModeW = gpu::sampler_address_mode::clamp_to_edge,
                .maxLod = gpu::sampler_descriptor::lod_clamp_none,
            };
        }
    }

    vec2 make_nrd_half_res_jitter(u32 /*frameIndex*/, bool /*halfRes*/)
    {
        // Half-res passes sample a fixed top-left pixel per 2x2 block so depths, normals,
        // and motion vectors do not strobe on silhouettes/foliage when the camera is still.
        return {};
    }

    nrd::CommonSettings make_nrd_common_settings(vec2u resolution,
        const mat4& view,
        const mat4& projection,
        const mat4& prevView,
        const mat4& prevProjection,
        u32 frameIndex,
        bool resetHistory,
        f32 splitScreen,
        vec2 cameraJitter,
        vec2 cameraJitterPrev)
    {
        nrd::CommonSettings common{
            .motionVectorScale = {-0.5f, -0.5f, 0.0f},
            .cameraJitter = {cameraJitter.x, cameraJitter.y},
            .cameraJitterPrev = {cameraJitterPrev.x, cameraJitterPrev.y},
            .resourceSize = {u16(resolution.x), u16(resolution.y)},
            .resourceSizePrev = {u16(resolution.x), u16(resolution.y)},
            .rectSize = {u16(resolution.x), u16(resolution.y)},
            .rectSizePrev = {u16(resolution.x), u16(resolution.y)},
            .denoisingRange = 10000.f,
            .disocclusionThreshold = 0.02f,
            .splitScreen = splitScreen,
            .frameIndex = frameIndex,
            .accumulationMode =
                resetHistory ? nrd::AccumulationMode::CLEAR_AND_RESTART : nrd::AccumulationMode::CONTINUE,
            .isMotionVectorInWorldSpace = false,
        };

        mat4 nrdProj = projection;
        nrdProj.columns[1].y = -nrdProj.columns[1].y;

        mat4 nrdPrevProj = prevProjection;
        nrdPrevProj.columns[1].y = -nrdPrevProj.columns[1].y;

        std::memcpy(common.viewToClipMatrix, &nrdProj, sizeof(mat4));
        std::memcpy(common.viewToClipMatrixPrev, &nrdPrevProj, sizeof(mat4));
        std::memcpy(common.worldToViewMatrix, &view, sizeof(mat4));
        std::memcpy(common.worldToViewMatrixPrev, &prevView, sizeof(mat4));

        return common;
    }

    nrd_runner::~nrd_runner()
    {
        shutdown();
    }

    bool nrd_runner::init(gpu::gpu_instance& gpu, span<const nrd::DenoiserDesc> denoisers)
    {
        shutdown();

        m_gpu = &gpu;

        const nrd::InstanceCreationDesc creationDesc{
            .denoisers = denoisers.data(),
            .denoisersNum = u32(denoisers.size()),
        };

        if (const nrd::Result res = nrd::CreateInstance(creationDesc, m_instance); res != nrd::Result::SUCCESS)
        {
            log::error("NRD: failed to create instance (result={})", u32(res));
            return false;
        }

        const nrd::LibraryDesc* libDesc = nrd::GetLibraryDesc();
        const nrd::InstanceDesc* instDesc = nrd::GetInstanceDesc(*m_instance);
        const auto& offsets = libDesc->spirvBindingOffsets;

        m_samplers.reserve(instDesc->samplersNum);

        for (u32 i = 0; i < instDesc->samplersNum; ++i)
        {
            auto samplerRes = m_gpu->create_sampler(make_nrd_sampler_desc(instDesc->samplers[i]));

            if (!samplerRes)
            {
                log::error("NRD: failed to create sampler");
                shutdown();
                return false;
            }

            m_samplers.push_back(*samplerRes);
        }

        m_sameDescriptorSpace = instDesc->constantBufferAndSamplersSpaceIndex == instDesc->resourcesSpaceIndex;

        auto appendCommonBindings = [&](dynamic_array<gpu::bind_group_binding>& bindings, bool includeCb)
        {
            for (u32 i = 0; i < instDesc->samplersNum; ++i)
            {
                bindings.push_back({
                    .binding = offsets.samplerOffset + instDesc->samplersBaseRegisterIndex + i,
                    .count = 1,
                    .bindingKind = gpu::resource_binding_kind::sampler,
                    .shaderStages = gpu::shader_stage::compute,
                    .immutableSamplers = span{&m_samplers[i], 1},
                });
            }

            if (includeCb)
            {
                bindings.push_back({
                    .binding = offsets.constantBufferOffset + instDesc->constantBufferRegisterIndex,
                    .count = 1,
                    .bindingKind = gpu::resource_binding_kind::uniform,
                    .shaderStages = gpu::shader_stage::compute,
                });
            }
        };

        if (!m_sameDescriptorSpace)
        {
            dynamic_array<gpu::bind_group_binding> commonBindings;
            appendCommonBindings(commonBindings, true);

            auto layoutRes = m_gpu->create_bind_group_layout({
                .bindings = commonBindings,
            });

            if (!layoutRes)
            {
                log::error("NRD: failed to create common bind group layout");
                shutdown();
                return false;
            }

            m_commonLayout = *layoutRes;
        }

        m_pipelines.reserve(instDesc->pipelinesNum);

        dynamic_array<u32> alignedSpirv;
        alignedSpirv.reserve(1u << 20);

        for (u32 i = 0; i < instDesc->pipelinesNum; ++i)
        {
            const nrd::PipelineDesc& pDesc = instDesc->pipelines[i];

            alignedSpirv.clear();
            alignedSpirv.resize_default(usize(pDesc.computeShaderSPIRV.size) / sizeof(u32));
            std::memcpy(alignedSpirv.data(), pDesc.computeShaderSPIRV.bytecode, usize(pDesc.computeShaderSPIRV.size));

            auto shaderRes = m_gpu->create_shader_module({
                .format = gpu::shader_module_format::spirv,
                .data = as_bytes(span{alignedSpirv}),
            });

            if (!shaderRes)
            {
                log::error("NRD: failed to create shader module for '{}'", pDesc.shaderIdentifier);
                shutdown();
                return false;
            }

            dynamic_array<gpu::bind_group_binding> bindings;

            if (m_sameDescriptorSpace)
            {
                appendCommonBindings(bindings, pDesc.hasConstantData);
            }

            u32 texIndex = 0;
            u32 uavIndex = 0;

            for (u32 r = 0; r < pDesc.resourceRangesNum; ++r)
            {
                const nrd::ResourceRangeDesc& range = pDesc.resourceRanges[r];
                const bool isStorage = range.descriptorType == nrd::DescriptorType::STORAGE_TEXTURE;

                for (u32 d = 0; d < range.descriptorsNum; ++d)
                {
                    const u32 reg = isStorage
                        ? (offsets.storageTextureAndBufferOffset + instDesc->resourcesBaseRegisterIndex + uavIndex++)
                        : (offsets.textureOffset + instDesc->resourcesBaseRegisterIndex + texIndex++);

                    bindings.push_back({
                        .binding = reg,
                        .count = 1,
                        .bindingKind = isStorage ? gpu::resource_binding_kind::storage_image
                                                 : gpu::resource_binding_kind::sampled_image,
                        .shaderStages = gpu::shader_stage::compute,
                    });
                }
            }

            auto resLayoutRes = m_gpu->create_bind_group_layout({
                .bindings = bindings,
            });

            if (!resLayoutRes)
            {
                m_gpu->destroy(*shaderRes);
                log::error("NRD: failed to create bind group layout for '{}'", pDesc.shaderIdentifier);
                shutdown();
                return false;
            }

            h32<gpu::bind_group_layout> layouts[2]{};
            u32 layoutCount = 0;

            if (m_sameDescriptorSpace)
            {
                layouts[0] = *resLayoutRes;
                layoutCount = 1;
            }
            else
            {
                layouts[instDesc->constantBufferAndSamplersSpaceIndex] = m_commonLayout;
                layouts[instDesc->resourcesSpaceIndex] = *resLayoutRes;
                layoutCount = 2;
            }

            auto pipelineRes = m_gpu->create_compute_pipeline({
                .computeShader = *shaderRes,
                .bindGroupLayouts = span{layouts, layoutCount},
                .entryFunction = instDesc->shaderEntryPoint,
                .debugLabel = pDesc.shaderIdentifier,
            });

            if (!pipelineRes)
            {
                m_gpu->destroy(*resLayoutRes);
                m_gpu->destroy(*shaderRes);
                log::error("NRD: failed to create compute pipeline for '{}'", pDesc.shaderIdentifier);
                shutdown();
                return false;
            }

            m_pipelines.push_back({
                .shader = *shaderRes,
                .resourceLayout = *resLayoutRes,
                .pipeline = *pipelineRes,
                .hasConstantData = pDesc.hasConstantData,
            });
        }

        constexpr u32 kMinUniformAlign = 256;
        m_constantBufferStride = round_up_multiple(max(instDesc->constantBufferMaxDataSize, 1u), kMinUniformAlign);
        m_constantBufferMaxSlots = 256;
        m_constantBufferCursor = 0;

        auto cbRes = m_gpu->create_buffer({
            .size = u64(m_constantBufferStride) * m_constantBufferMaxSlots,
            .alignment = kMinUniformAlign,
            .memoryProperties = {gpu::memory_usage::cpu_to_gpu},
            .usages = gpu::buffer_usage::uniform,
        });

        if (!cbRes)
        {
            log::error("NRD: failed to create constant buffer");
            shutdown();
            return false;
        }

        m_constantBuffer = *cbRes;

        auto mappedRes = m_gpu->memory_map(m_constantBuffer);

        if (!mappedRes)
        {
            log::error("NRD: failed to map constant buffer");
            shutdown();
            return false;
        }

        m_constantBufferMapped = static_cast<byte*>(*mappedRes);
        return true;
    }

    void nrd_runner::shutdown()
    {
        if (!m_gpu)
        {
            return;
        }

        destroy_pools();

        if (m_constantBuffer)
        {
            if (m_constantBufferMapped)
            {
                (void) m_gpu->memory_unmap(m_constantBuffer);
                m_constantBufferMapped = nullptr;
            }

            m_gpu->destroy_next_frame(m_constantBuffer);
            m_constantBuffer = {};
        }

        for (const auto& entry : m_pipelines)
        {
            if (entry.pipeline)
            {
                m_gpu->destroy_next_frame(entry.pipeline);
            }

            if (entry.resourceLayout)
            {
                m_gpu->destroy_next_frame(entry.resourceLayout);
            }

            if (entry.shader)
            {
                m_gpu->destroy(entry.shader);
            }
        }

        m_pipelines.clear();

        if (m_commonLayout)
        {
            m_gpu->destroy_next_frame(m_commonLayout);
            m_commonLayout = {};
        }

        for (const auto sampler : m_samplers)
        {
            m_gpu->destroy_next_frame(sampler);
        }

        m_samplers.clear();

        if (m_instance)
        {
            nrd::DestroyInstance(*m_instance);
            m_instance = nullptr;
        }

        m_resolution = {};
        m_gpu = nullptr;
    }

    void nrd_runner::destroy_pools()
    {
        if (!m_gpu)
        {
            return;
        }

        for (const auto img : m_permanentPool)
        {
            if (img)
            {
                m_gpu->destroy_next_frame(img);
            }
        }

        m_permanentPool.clear();
        m_permanentPoolStates.clear();

        for (const auto img : m_transientPool)
        {
            if (img)
            {
                m_gpu->destroy_next_frame(img);
            }
        }

        m_transientPool.clear();
        m_transientPoolStates.clear();
    }

    bool nrd_runner::create_pools(vec2u resolution)
    {
        const nrd::InstanceDesc* instDesc = nrd::GetInstanceDesc(*m_instance);

        auto allocatePool = [&](const nrd::TextureDesc* descs,
                                u32 count,
                                dynamic_array<h32<gpu::image>>& images,
                                dynamic_array<gpu::image_resource_state>& states) -> bool
        {
            images.reserve(count);
            states.reserve(count);

            for (u32 i = 0; i < count; ++i)
            {
                const u32 w = max(1u, round_up_div(resolution.x, u32(descs[i].downsampleFactor)));
                const u32 h = max(1u, round_up_div(resolution.y, u32(descs[i].downsampleFactor)));

                auto imgRes = m_gpu->create_image({
                    .format = convert_nrd_format(descs[i].format),
                    .width = w,
                    .height = h,
                    .depth = 1,
                    .mipLevels = 1,
                    .arrayLayers = 1,
                    .type = gpu::image_type::plain_2d,
                    .samples = gpu::samples_count::one,
                    .memoryUsage = gpu::memory_usage::gpu_only,
                    .usages = gpu::image_usage::shader_sample | gpu::image_usage::storage,
                });

                if (!imgRes)
                {
                    return false;
                }

                images.push_back(*imgRes);
                states.push_back(gpu::image_resource_state::undefined);
            }

            return true;
        };

        if (!allocatePool(instDesc->permanentPool,
                instDesc->permanentPoolSize,
                m_permanentPool,
                m_permanentPoolStates) ||
            !allocatePool(instDesc->transientPool, instDesc->transientPoolSize, m_transientPool, m_transientPoolStates))
        {
            destroy_pools();
            return false;
        }

        m_resolution = resolution;
        return true;
    }

    void nrd_runner::resize(vec2u resolution)
    {
        if (!m_instance || (resolution.x == m_resolution.x && resolution.y == m_resolution.y) || resolution.x == 0 ||
            resolution.y == 0)
        {
            return;
        }

        destroy_pools();
        create_pools(resolution);
    }

    bool nrd_runner::set_common_settings(const nrd::CommonSettings& settings)
    {
        if (!m_instance)
        {
            return false;
        }

        const nrd::Result res = nrd::SetCommonSettings(*m_instance, settings);

        if (res != nrd::Result::SUCCESS)
        {
            log::error("NRD: SetCommonSettings failed (result={})", u32(res));
            return false;
        }

        return true;
    }

    bool nrd_runner::set_denoiser_settings(nrd::Identifier id, const void* settings)
    {
        if (!m_instance)
        {
            return false;
        }

        const nrd::Result res = nrd::SetDenoiserSettings(*m_instance, id, settings);

        if (res != nrd::Result::SUCCESS)
        {
            log::error("NRD: SetDenoiserSettings failed (result={})", u32(res));
            return false;
        }

        return true;
    }

    void nrd_runner::execute(hptr<gpu::command_buffer> cmd,
        span<const nrd::Identifier> identifiers,
        span<const nrd_resource_binding> externalResources,
        const char* profileName)
    {
        if (!m_instance || !m_gpu || m_resolution.x == 0 || m_resolution.y == 0)
        {
            return;
        }

        const nrd::DispatchDesc* dispatches{};
        u32 dispatchCount{};

        if (const nrd::Result res = nrd::GetComputeDispatches(*m_instance,
                identifiers.data(),
                u32(identifiers.size()),
                dispatches,
                dispatchCount);
            res != nrd::Result::SUCCESS)
        {
            log::error("NRD: GetComputeDispatches failed (result={})", u32(res));
            return;
        }

        const nrd::LibraryDesc* libDesc = nrd::GetLibraryDesc();
        const nrd::InstanceDesc* instDesc = nrd::GetInstanceDesc(*m_instance);
        const auto& offsets = libDesc->spirvBindingOffsets;

        dynamic_array<gpu::image_resource_state> externalStates;
        externalStates.reserve(externalResources.size());

        for (const auto& ext : externalResources)
        {
            externalStates.push_back(ext.state);
        }

        auto findExternal = [&](nrd::ResourceType type) -> i32
        {
            for (u32 i = 0; i < externalResources.size(); ++i)
            {
                if (externalResources[i].type == type)
                {
                    return i32(i);
                }
            }

            return -1;
        };

        const auto nrdProfile = m_gpu->cmd_profile_begin(cmd, profileName);

        dynamic_array<gpu::image_state_transition> transitions;
        dynamic_array<gpu::bind_group_data> bindData;
        u64 lastCbOffset = 0;

        for (u32 d = 0; d < dispatchCount; ++d)
        {
            const nrd::DispatchDesc& dispatch = dispatches[d];
            const pipeline_entry& pEntry = m_pipelines[dispatch.pipelineIndex];

            if (pEntry.hasConstantData && dispatch.constantBufferData && dispatch.constantBufferDataSize > 0)
            {
                if (d == 0 || !dispatch.constantBufferDataMatchesPreviousDispatch)
                {
                    const u32 slot = m_constantBufferCursor;
                    m_constantBufferCursor = (m_constantBufferCursor + 1) % m_constantBufferMaxSlots;
                    lastCbOffset = u64(slot) * m_constantBufferStride;
                    std::memcpy(m_constantBufferMapped + lastCbOffset,
                        dispatch.constantBufferData,
                        dispatch.constantBufferDataSize);
                }
            }

            transitions.clear();
            bindData.clear();

            if (m_sameDescriptorSpace && pEntry.hasConstantData)
            {
                bindData.push_back({
                    .binding = offsets.constantBufferOffset + instDesc->constantBufferRegisterIndex,
                    .bindingKind = gpu::resource_binding_kind::uniform,
                    .object = gpu::make_bindable_object(gpu::buffer_range{
                        .buffer = m_constantBuffer,
                        .offset = lastCbOffset,
                        .size = dispatch.constantBufferDataSize,
                    }),
                });
            }

            u32 texIndex = 0;
            u32 uavIndex = 0;

            for (u32 r = 0; r < dispatch.resourcesNum; ++r)
            {
                const nrd::ResourceDesc& res = dispatch.resources[r];
                const bool isStorage = res.descriptorType == nrd::DescriptorType::STORAGE_TEXTURE;
                const gpu::image_resource_state requiredState =
                    isStorage ? gpu::image_resource_state::storage_write : gpu::image_resource_state::shader_read;

                h32<gpu::image> img{};
                gpu::image_resource_state* trackedState{};

                if (res.type == nrd::ResourceType::PERMANENT_POOL)
                {
                    img = m_permanentPool[res.indexInPool];
                    trackedState = &m_permanentPoolStates[res.indexInPool];
                }
                else if (res.type == nrd::ResourceType::TRANSIENT_POOL)
                {
                    img = m_transientPool[res.indexInPool];
                    trackedState = &m_transientPoolStates[res.indexInPool];
                }
                else
                {
                    const i32 extIdx = findExternal(res.type);
                    OBLO_ASSERT(extIdx >= 0);

                    if (extIdx < 0)
                    {
                        continue;
                    }

                    img = externalResources[extIdx].image;
                    trackedState = &externalStates[extIdx];
                }

                if (*trackedState != requiredState)
                {
                    transitions.push_back({
                        .image = img,
                        .previousPipelines = gpu::pipeline_sync_stage::compute,
                        .previousState = *trackedState,
                        .nextPipelines = gpu::pipeline_sync_stage::compute,
                        .nextState = requiredState,
                    });

                    *trackedState = requiredState;
                }

                const u32 reg = isStorage
                    ? (offsets.storageTextureAndBufferOffset + instDesc->resourcesBaseRegisterIndex + uavIndex++)
                    : (offsets.textureOffset + instDesc->resourcesBaseRegisterIndex + texIndex++);

                bindData.push_back({
                    .binding = reg,
                    .bindingKind = isStorage ? gpu::resource_binding_kind::storage_image
                                             : gpu::resource_binding_kind::sampled_image,
                    .object = gpu::make_bindable_object(gpu::bindable_image{
                        .image = img,
                        .state = requiredState,
                    }),
                });
            }

            const gpu::global_memory_barrier computeBarrier{
                .previousPipelines = gpu::pipeline_sync_stage::compute,
                .previousAccesses = gpu::memory_access_type::any_write,
                .nextPipelines = gpu::pipeline_sync_stage::compute,
                .nextAccesses = gpu::memory_access_type::any_read | gpu::memory_access_type::any_write,
            };

            m_gpu->cmd_apply_barriers(cmd,
                {
                    .images = transitions,
                    .memory = span{&computeBarrier, 1},
                });

            if (m_gpu->begin_compute_pass(cmd, pEntry.pipeline))
            {
                if (m_sameDescriptorSpace)
                {
                    if (auto bg = m_gpu->acquire_transient_bind_group(pEntry.resourceLayout, bindData))
                    {
                        const hptr<gpu::bind_group> groups[] = {*bg};
                        m_gpu->cmd_bind_groups(cmd, pEntry.pipeline, 0, groups);
                    }
                }
                else
                {
                    const gpu::bind_group_data cbBinding[] = {
                        {
                            .binding = offsets.constantBufferOffset + instDesc->constantBufferRegisterIndex,
                            .bindingKind = gpu::resource_binding_kind::uniform,
                            .object = gpu::make_bindable_object(gpu::buffer_range{
                                .buffer = m_constantBuffer,
                                .offset = lastCbOffset,
                                .size = dispatch.constantBufferDataSize,
                            }),
                        },
                    };

                    auto commonBg = m_gpu->acquire_transient_bind_group(m_commonLayout,
                        pEntry.hasConstantData ? span{cbBinding} : span<const gpu::bind_group_data>{});
                    auto resBg = m_gpu->acquire_transient_bind_group(pEntry.resourceLayout, bindData);

                    if (commonBg && resBg)
                    {
                        hptr<gpu::bind_group> groups[2]{};
                        groups[instDesc->constantBufferAndSamplersSpaceIndex] = *commonBg;
                        groups[instDesc->resourcesSpaceIndex] = *resBg;
                        m_gpu->cmd_bind_groups(cmd, pEntry.pipeline, 0, groups);
                    }
                }

                m_gpu->cmd_dispatch_compute(cmd, dispatch.gridWidth, dispatch.gridHeight, 1);
                m_gpu->end_compute_pass(cmd);
            }
        }

        transitions.clear();

        for (u32 i = 0; i < externalResources.size(); ++i)
        {
            if (externalStates[i] != externalResources[i].state)
            {
                transitions.push_back({
                    .image = externalResources[i].image,
                    .previousPipelines = gpu::pipeline_sync_stage::compute,
                    .previousState = externalStates[i],
                    .nextPipelines = gpu::pipeline_sync_stage::compute,
                    .nextState = externalResources[i].state,
                });
            }
        }

        if (!transitions.empty())
        {
            m_gpu->cmd_apply_barriers(cmd, {.images = transitions});
        }

        if (nrdProfile)
        {
            m_gpu->cmd_profile_end(cmd, *nrdProfile);
        }
    }
}
