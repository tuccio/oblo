#pragma once

#include <oblo/core/deque.hpp>
#include <oblo/core/dynamic_array.hpp>
#include <oblo/core/flags.hpp>
#include <oblo/core/forward.hpp>
#include <oblo/core/handle.hpp>
#include <oblo/core/span.hpp>
#include <oblo/core/string/debug_label.hpp>
#include <oblo/gpu/enums.hpp>
#include <oblo/gpu/error.hpp>
#include <oblo/gpu/forward.hpp>

namespace oblo::gpu
{
    class gpu_instance
    {
    public:
        gpu_instance();

        gpu_instance(const gpu_instance&) = delete;
        gpu_instance(gpu_instance&&) = delete;

        virtual ~gpu_instance();

        gpu_instance& operator=(const gpu_instance&) = delete;
        gpu_instance& operator=(gpu_instance&&) = delete;

        virtual result<> init(const instance_descriptor& descriptor) = 0;
        virtual void shutdown() = 0;

        virtual result<> begin_frame();
        virtual result<> end_frame();

        virtual result<hptr<surface>> create_surface(hptr<native_window> nativeWindow) = 0;
        virtual void destroy(hptr<surface> surface) = 0;

        virtual result<> finalize_init(const device_descriptor& deviceDescriptor, hptr<surface> presentSurface) = 0;

        virtual bool is_raytracing_enabled() const = 0;

        virtual device_info get_device_info() = 0;

        virtual bool is_profiler_attached() const = 0;

        virtual h32<queue> get_universal_queue() = 0;

        virtual result<h32<swapchain>> create_swapchain(const swapchain_descriptor& descriptor) = 0;
        virtual void destroy(h32<swapchain> handle) = 0;

        virtual result<h32<fence>> create_fence(const fence_descriptor& descriptor) = 0;
        virtual void destroy(h32<fence> handle) = 0;

        virtual result<> wait_for_fences(const span<const h32<fence>> fences) = 0;
        virtual result<> reset_fences(const span<const h32<fence>> fences) = 0;

        virtual result<h32<semaphore>> create_semaphore(const semaphore_descriptor& descriptor) = 0;
        virtual void destroy(h32<semaphore> handle) = 0;
        virtual result<u64> read_timeline_semaphore(h32<semaphore> handle) = 0;

        virtual result<h32<image>> acquire_swapchain_image(h32<swapchain> handle, h32<semaphore> waitSemaphore) = 0;

        virtual result<h32<bind_group_layout>> create_bind_group_layout(
            const bind_group_layout_descriptor& descriptor) = 0;

        virtual void destroy(h32<bind_group_layout> handle) = 0;

        virtual result<hptr<bind_group>> acquire_transient_bind_group(h32<bind_group_layout> handle,
            span<const bind_group_data> data) = 0;

        virtual u32 get_max_bindless_images() const = 0;

        virtual result<> set_bindless_images(span<const bindless_image_descriptor> images, u32 first) = 0;

        virtual result<hptr<bind_group>> acquire_transient_bindless_images_bind_group(
            h32<bind_group_layout> handle, u32 binding, u32 count) = 0;

        virtual result<h32<command_buffer_pool>> create_command_buffer_pool(
            const command_buffer_pool_descriptor& descriptor) = 0;

        virtual result<> fetch_command_buffers(h32<command_buffer_pool> pool,
            span<hptr<command_buffer>> commandBuffers) = 0;

        virtual void destroy(h32<command_buffer_pool> commandBufferPool) = 0;

        virtual result<> reset_command_buffer_pool(h32<command_buffer_pool> commandBufferPool) = 0;

        virtual result<> begin_command_buffer(hptr<command_buffer> commandBuffer) = 0;
        virtual result<> end_command_buffer(hptr<command_buffer> commandBuffer) = 0;

        virtual result<h32<buffer>> create_buffer(const buffer_descriptor& descriptor) = 0;
        virtual void destroy(h32<buffer> bufferHandle) = 0;

        virtual u64 get_buffer_size(h32<buffer> handle) const = 0;

        virtual h64<device_address> get_device_address(h32<buffer> bufferHandle) = 0;
        virtual h64<device_address> get_device_address(buffer_range bufferWithOffset) = 0;

        virtual acceleration_structure_build_sizes get_acceleration_structure_build_sizes(
            const acceleration_structure_build_sizes_descriptor& descriptor) = 0;

        virtual usize get_acceleration_structure_instance_size() const = 0;

        virtual void write_acceleration_structure_instances(span<const acceleration_structure_instance> instances,
            span<byte> dst) const = 0;

        virtual result<h32<acceleration_structure>> create_acceleration_structure(
            const acceleration_structure_descriptor& descriptor) = 0;
        virtual void destroy(h32<acceleration_structure> handle) = 0;

        virtual result<h32<image>> create_image(const image_descriptor& descriptor) = 0;
        virtual void destroy(h32<image> imageHandle) = 0;

        virtual image_descriptor get_image_descriptor(h32<image> imageHandle) = 0;

        virtual result<h32<image_pool>> create_image_pool(span<const image_descriptor> descriptors,
            span<h32<image>> images) = 0;

        virtual void destroy(h32<image_pool> imagePoolHandle) = 0;

        virtual result<h32<shader_module>> create_shader_module(const shader_module_descriptor& descriptor) = 0;
        virtual void destroy(h32<shader_module> handle) = 0;

        virtual result<h32<graphics_pipeline>> create_graphics_pipeline(
            const graphics_pipeline_descriptor& descriptor) = 0;
        virtual void destroy(h32<graphics_pipeline> handle) = 0;

        virtual result<h32<compute_pipeline>> create_compute_pipeline(
            const compute_pipeline_descriptor& descriptor) = 0;
        virtual void destroy(h32<compute_pipeline> handle) = 0;

        virtual result<h32<raytracing_pipeline>> create_raytracing_pipeline(
            const raytracing_pipeline_descriptor& descriptor) = 0;
        virtual void destroy(h32<raytracing_pipeline> handle) = 0;

        virtual result<h32<sampler>> create_sampler(const sampler_descriptor& descriptor) = 0;
        virtual void destroy(h32<sampler> handle) = 0;

        virtual result<> begin_graphics_pass(hptr<command_buffer> cmdBuffer,
            h32<graphics_pipeline> pipeline,
            const graphics_pass_descriptor& descriptor) = 0;

        virtual result<> begin_graphics_pass(hptr<command_buffer> cmdBuffer,
            const graphics_pass_descriptor& descriptor,
            const debug_label& debugLabel = std::source_location::current()) = 0;

        virtual result<> cmd_bind_graphics_pipeline(hptr<command_buffer> cmdBuffer,
            h32<graphics_pipeline> pipeline) = 0;

        virtual void end_graphics_pass(hptr<command_buffer> cmdBuffer) = 0;

        virtual result<> begin_compute_pass(hptr<command_buffer> cmdBuffer, h32<compute_pipeline> pipeline) = 0;

        virtual void end_compute_pass(hptr<command_buffer> cmdBuffer) = 0;

        virtual result<> begin_raytracing_pass(hptr<command_buffer> cmdBuffer, h32<raytracing_pipeline> pipeline) = 0;

        virtual void end_raytracing_pass(hptr<command_buffer> cmdBuffer) = 0;

        virtual result<u64> submit(h32<queue> handle, const queue_submit_descriptor& descriptor) = 0;

        virtual result<> present(const present_descriptor& descriptor) = 0;

        virtual result<> wait_idle() = 0;

        u64 get_last_finished_submit() const;
        bool is_submit_done(u64 submitIndex) const;

        result<> wait_for_submit_completion(u64 submitIndex);

        void destroy_next_frame(h32<acceleration_structure> h);
        void destroy_next_frame(h32<bind_group_layout> h);
        void destroy_next_frame(h32<buffer> h);
        void destroy_next_frame(h32<command_buffer_pool> h);
        void destroy_next_frame(h32<compute_pipeline> h);
        void destroy_next_frame(h32<fence> h);
        void destroy_next_frame(h32<graphics_pipeline> h);
        void destroy_next_frame(h32<image> h);
        void destroy_next_frame(h32<image_pool> h);
        void destroy_next_frame(h32<raytracing_pipeline> h);
        void destroy_next_frame(h32<sampler> h);
        void destroy_next_frame(h32<semaphore> h);

        void destroy_deferred(h32<acceleration_structure> h, u64 submitIndex);
        void destroy_deferred(h32<bind_group_layout> h, u64 submitIndex);
        void destroy_deferred(h32<buffer> h, u64 submitIndex);
        void destroy_deferred(h32<command_buffer_pool> h, u64 submitIndex);
        void destroy_deferred(h32<compute_pipeline> h, u64 submitIndex);
        void destroy_deferred(h32<fence> h, u64 submitIndex);
        void destroy_deferred(h32<graphics_pipeline> h, u64 submitIndex);
        void destroy_deferred(h32<image> h, u64 submitIndex);
        void destroy_deferred(h32<image_pool> h, u64 submitIndex);
        void destroy_deferred(h32<raytracing_pipeline> h, u64 submitIndex);
        void destroy_deferred(h32<sampler> h, u64 submitIndex);
        void destroy_deferred(h32<semaphore> h, u64 submitIndex);

        // Memory mapping

        virtual result<void*> memory_map(h32<buffer> buffer) = 0;

        virtual result<> memory_unmap(h32<buffer> buffer) = 0;

        virtual result<> memory_invalidate(span<const h32<buffer>> buffers) = 0;

        // Transfer commands

        virtual void cmd_copy_buffer(
            hptr<command_buffer> cmd, h32<buffer> src, h32<buffer> dst, span<const buffer_copy_descriptor> copies) = 0;

        virtual void cmd_copy_buffer_to_image(hptr<command_buffer> cmd,
            h32<buffer> src,
            h32<image> dst,
            span<const buffer_image_copy_descriptor> copies) = 0;

        virtual void cmd_copy_image_to_buffer(hptr<command_buffer> cmd,
            h32<image> src,
            h32<buffer> dst,
            span<const buffer_image_copy_descriptor> copies) = 0;

        virtual void cmd_blit(hptr<command_buffer> cmd, h32<image> src, h32<image> dst, gpu::sampler_filter filter) = 0;

        virtual void cmd_clear_color_image(
            hptr<command_buffer> cmd, h32<image> dst, const gpu::clear_color_value& color) = 0;

        virtual void cmd_clear_depth_stencil_image(
            hptr<command_buffer> cmd, h32<image> dst, const gpu::clear_depth_stencil_value& value) = 0;

        // Barriers and synchronization

        virtual void cmd_apply_barriers(hptr<command_buffer> cmd, const memory_barrier_descriptor& descriptor) = 0;

        // Draw

        virtual void cmd_draw(
            hptr<command_buffer> cmd, u32 vertexCount, u32 instanceCount, u32 firstVertex, u32 firstInstance) = 0;

        virtual void cmd_draw_indexed(hptr<command_buffer> cmd,
            u32 indexCount,
            u32 instanceCount,
            u32 firstIndex,
            u32 vertexOffset,
            u32 firstInstance) = 0;

        virtual void cmd_draw_indirect(
            hptr<command_buffer> cmd, h32<buffer> buffer, u64 offset, u32 drawCount, u32 stride) = 0;

        virtual void cmd_draw_mesh_tasks_indirect_count(hptr<command_buffer> cmd,
            h32<buffer> drawBuffer,
            u64 drawOffset,
            h32<buffer> countBuffer,
            u64 countOffset,
            u32 maxDrawCount) = 0;

        virtual void cmd_dispatch_compute(hptr<command_buffer> cmd, u32 groupX, u32 groupY, u32 groupZ) = 0;

        virtual void cmd_dispatch_compute_indirect(hptr<command_buffer> cmd, h32<buffer> buffer, u64 offset) = 0;

        virtual void cmd_trace_rays(
            hptr<command_buffer> cmd, h32<raytracing_pipeline> currentPipeline, u32 width, u32 height, u32 depth) = 0;

        virtual void cmd_trace_rays_indirect(
            hptr<command_buffer> cmd, h32<raytracing_pipeline> currentPipeline, h32<buffer> buffer, u64 offset) = 0;

        virtual void cmd_build_acceleration_structures(hptr<command_buffer> cmd,
            span<const acceleration_structure_build_descriptor> builds) = 0;

        virtual void cmd_set_viewport(hptr<command_buffer> cmd,
            u32 firstViewport,
            span<const rectangle> viewports,
            f32 minDepth,
            f32 maxDepth) = 0;

        virtual void cmd_set_scissor(hptr<command_buffer> cmd, u32 firstScissor, span<const rectangle> scissors) = 0;

        virtual void cmd_bind_index_buffer(
            hptr<command_buffer> cmd, h32<buffer> buffer, u64 offset, gpu::mesh_index_type format) = 0;

        virtual void cmd_bind_groups(hptr<command_buffer> cmd,
            h32<graphics_pipeline> pipeline,
            u32 firstGroup,
            span<const hptr<bind_group>> bindGroups) = 0;

        virtual void cmd_bind_groups(hptr<command_buffer> cmd,
            h32<compute_pipeline> pipeline,
            u32 firstGroup,
            span<const hptr<bind_group>> bindGroups) = 0;

        virtual void cmd_bind_groups(hptr<command_buffer> cmd,
            h32<raytracing_pipeline> pipeline,
            u32 firstGroup,
            span<const hptr<bind_group>> bindGroups) = 0;

        virtual void cmd_push_constants(hptr<command_buffer> cmd,
            h32<graphics_pipeline> pipeline,
            flags<shader_stage> shaderStages,
            u32 offset,
            span<const byte> data) = 0;

        virtual void cmd_push_constants(hptr<command_buffer> cmd,
            h32<compute_pipeline> pipeline,
            flags<shader_stage> shaderStages,
            u32 offset,
            span<const byte> data) = 0;

        virtual void cmd_push_constants(hptr<command_buffer> cmd,
            h32<raytracing_pipeline> pipeline,
            flags<shader_stage> shaderStages,
            u32 offset,
            span<const byte> data) = 0;

        // Debugging and profiling

        virtual void cmd_label_begin(hptr<command_buffer> cmd, cstring_view label) = 0;
        virtual void cmd_label_end(hptr<command_buffer> cmd) = 0;

        virtual result<hptr<profiling_context>> cmd_profile_begin(hptr<command_buffer> cmd, cstring_view label) = 0;
        virtual void cmd_profile_end(hptr<command_buffer> cmd, hptr<profiling_context> context) = 0;

        virtual void cmd_profile_collect_metrics(hptr<command_buffer> cmd) = 0;

        virtual bool has_pipeline_executables_info() const = 0;

        virtual result<> query_pipeline_executables(h32<graphics_pipeline> handle,
            dynamic_array<pipeline_executable_info>& outExecutables) const = 0;

        virtual result<> query_pipeline_executables(h32<compute_pipeline> handle,
            dynamic_array<pipeline_executable_info>& outExecutables) const = 0;

        virtual result<> query_pipeline_executables(h32<raytracing_pipeline> handle,
            dynamic_array<pipeline_executable_info>& outExecutables) const = 0;

        virtual void request_frame_capture() = 0;
        virtual bool is_frame_capture_active() const = 0;
        virtual frame_capture_state get_frame_capture_state() const = 0;
        virtual result<> read_frame_capture(dynamic_array<gpu_pass_timing>& outTimings) = 0;

        virtual bool is_performance_query_enabled() const = 0;
        virtual u32 get_performance_counter_count() const = 0;

    protected:
        struct submit_info;
        struct disposable_object;

        result<> init_tracked_queue_context();
        void shutdown_tracked_queue_context();

        void destroy_tracked_queue_resources_until(u64 lastCompletedSubmit);

        result<> begin_tracked_queue_submit();
        void end_tracked_queue_submit();

        h32<fence> get_tracked_queue_fence();

        template <typename T>
        void destroy_next_frame_impl(h32<T> handle);

        template <typename T>
        void destroy_deferred_impl(h32<T> handle, u64 submitIndex);

    private:
        void flush_deferred_disposal(u64 submitIndex);

    protected:
        // We want the submit index to start from more than 0, which is the starting value of the semaphore
        u64 m_submitIndex{1};
        u64 m_lastFinishedSubmit{};

        h32<semaphore> m_timelineSemaphore{};
        h32<queue> m_queue{};

        dynamic_array<submit_info> m_submitInfo;
        deque<disposable_object> m_objectsToDispose;
        deque<disposable_object> m_objectsToDisposeNextFrame;
    };

    inline u64 gpu_instance::get_last_finished_submit() const
    {
        return m_lastFinishedSubmit;
    }

    inline bool gpu_instance::is_submit_done(u64 submitIndex) const
    {
        return m_lastFinishedSubmit >= submitIndex;
    }

    /// @brief To be used to offset device address, to keep track where we make the assumptions on how to offset
    /// addresses.
    inline h64<device_address> offset_device_address(h64<device_address> address, u64 offset)
    {
        return {address.value + offset};
    }
}