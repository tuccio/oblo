#include <oblo/renderer/nodes/postprocess/separable_blur.hpp>

#include <oblo/core/allocation_helpers.hpp>
#include <oblo/core/string/string_builder.hpp>
#include <oblo/math/vec2u.hpp>
#include <oblo/renderer/draw/binding_table.hpp>
#include <oblo/renderer/draw/compute_pass_initializer.hpp>
#include <oblo/renderer/graph/node_common.hpp>

namespace oblo
{
    template <separable_blur_config Config>
    void separable_blur<Config>::init(const frame_graph_init_context& ctx)
    {
        const auto& shaderName = Config::get_shader_name();

        string_builder shaderPath;
        shaderPath.append("./vulkan/shaders/postprocess/").append(shaderName).append(".slang");

        string_builder passName;
        passName.format("Blur {}", shaderName);

        blurPassHR8 = ctx.register_compute_pass({
            .name = passName.as<string>(),
            .shaderSourcePath = shaderPath.as<string>(),
            .entryPoint = "blur_h_r8",
        });

        blurPassVR8 = ctx.register_compute_pass({
            .name = passName.as<string>(),
            .shaderSourcePath = shaderPath.as<string>(),
            .entryPoint = "blur_v_r8",
        });

        blurPassHRG8 = ctx.register_compute_pass({
            .name = passName.as<string>(),
            .shaderSourcePath = shaderPath.as<string>(),
            .entryPoint = "blur_h_rg8",
        });

        blurPassVRG8 = ctx.register_compute_pass({
            .name = passName.as<string>(),
            .shaderSourcePath = shaderPath.as<string>(),
            .entryPoint = "blur_v_rg8",
        });
    }

    template <separable_blur_config Config>
    void separable_blur<Config>::build(const frame_graph_build_context& ctx)
    {
        const auto& sourceInitializer = ctx.get_current_initializer(inSource);

        auto& cfg = ctx.access(inConfig);

        auto& allocator = ctx.get_frame_allocator();
        dynamic_array<f32> kernelArray{&allocator};
        make_separable_blur_kernel(cfg, kernelArray);

        kernel = kernelArray;

        string_builder groupSizeDef;
        groupSizeDef.format("BLUR_GROUP_SIZE {}", groupSize);

        string_builder kernelData;
        kernelData.append("BLUR_KERNEL_DATA ").join(kernel.begin(), kernel.end(), ", ", "{:.10f}f");

        string_builder kernelSize;
        kernelSize.format("BLUR_KERNEL_DATA_SIZE {}", kernel.size());

        h32<compute_pass> passH{};
        h32<compute_pass> passV{};

        format = sourceInitializer->format;

        switch (sourceInitializer->format)
        {
        case gpu::image_format::r8_unorm:
            passH = blurPassHR8;
            passV = blurPassVR8;
            break;

        case gpu::image_format::r8g8_unorm:
            passH = blurPassHRG8;
            passV = blurPassVRG8;
            break;

        default:
            OBLO_ASSERT(false);
            break;
        }

        hashed_string_view defines[] = {
            groupSizeDef.as<hashed_string_view>(),
            kernelData.as<hashed_string_view>(),
            kernelSize.as<hashed_string_view>(),
        };

        {
            const auto pass = ctx.compute_pass(passH, {.defines = defines});
            passInstanceH = pass.get();
            pass.acquire(inSource, texture_usage::storage_read);

            pass.create(inOutIntermediate,
                {
                    .width = sourceInitializer->width,
                    .height = sourceInitializer->height,
                    .format = sourceInitializer->format,
                },
                texture_usage::storage_write);
        }

        {
            const auto pass = ctx.compute_pass(passV, {.defines = defines});
            passInstanceV = pass.get();

            pass.acquire(inOutIntermediate, texture_usage::storage_read);

            if (!ctx.has_source(outBlurred))
            {
                pass.create(outBlurred,
                    {
                        .width = sourceInitializer->width,
                        .height = sourceInitializer->height,
                        .format = sourceInitializer->format,
                    },
                    texture_usage::storage_write);
            }
            else
            {
                pass.acquire(outBlurred, texture_usage::storage_write);
            }
        }
    }

    template <separable_blur_config Config>
    void separable_blur<Config>::execute(const frame_graph_execute_context& ctx)
    {
        const vec2u resolution = ctx.get_resolution(inSource);

        binding_table bindingTable;

        const bool isRG8 = format == gpu::image_format::r8g8_unorm;
        const hashed_string_view inTexName = isRG8 ? "t_InSourceRG8"_hsv : "t_InSourceR8"_hsv;
        const hashed_string_view outTexName = isRG8 ? "t_OutBlurredRG8"_hsv : "t_OutBlurredR8"_hsv;

        if (const auto pass = ctx.begin_pass(passInstanceH))
        {
            bindingTable.clear();

            bindingTable.bind_textures({
                {inTexName, inSource},
                {outTexName, inOutIntermediate},
            });

            ctx.bind_descriptor_sets(bindingTable);
            ctx.dispatch_compute(round_up_div(resolution.x, groupSize), resolution.y, 1);

            ctx.end_pass();
        }

        if (const auto pass = ctx.begin_pass(passInstanceV))
        {
            bindingTable.clear();

            bindingTable.bind_textures({
                {inTexName, inOutIntermediate},
                {outTexName, outBlurred},
            });

            ctx.bind_descriptor_sets(bindingTable);
            ctx.dispatch_compute(resolution.x, round_up_div(resolution.y, groupSize), 1);

            ctx.end_pass();
        }
    }
}
