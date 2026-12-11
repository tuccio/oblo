#include <gtest/gtest.h>

#include <oblo/core/finally.hpp>
#include <oblo/core/random_generator.hpp>
#include <oblo/gpu/gpu_instance.hpp>
#include <oblo/gpu/staging_buffer.hpp>
#include <oblo/gpu/structs.hpp>

#include <oblo/gpu/vulkan/vulkan_instance.hpp>

#include <array>
#include <numeric>

namespace oblo::gpu
{
    namespace
    {
        unique_ptr<gpu_instance> create_instance(const char* name)
        {
            auto gpu = allocate_unique<vk::vulkan_instance>();

            if (!gpu->init({.application = name, .engine = "oblo"}))
            {
                return {};
            }

            return gpu;
        }
    }

    TEST(staging_buffer, staging_buffer)
    {
        constexpr u32 bufferSize{64u};
        constexpr u32 stagingBufferSize{128u};
        constexpr u32 buffersCount{4};

        unique_ptr gpu = create_instance("staging_buffer_test");

        const auto cleanup = finally([&] { gpu->shutdown(); });

        ASSERT_TRUE(gpu->finalize_init(
            {
                .requireHardwareRaytracing = false,
            },
            {}));

        staging_buffer stagingBuffer;
        ASSERT_TRUE(stagingBuffer.init(*gpu, stagingBufferSize));

        const h32 universalQueue = gpu->get_universal_queue();

        const h32 pool = gpu->create_command_buffer_pool(command_buffer_pool_descriptor{
                                                             .queue = universalQueue,
                                                             .numCommandBuffers = 1,
                                                         })
                             .value_or({});

        ASSERT_TRUE(pool);

        // Create the buffers
        h32<buffer> buffers[buffersCount];
        void* mappings[buffersCount];

        for (u32 index = 0u; index < buffersCount; ++index)
        {
            buffers[index] = gpu->create_buffer({
                                                    .size = bufferSize,
                                                    .memoryProperties = {memory_usage::gpu_to_cpu},
                                                    .usages = buffer_usage::transfer_destination,
                                                })
                                 .value_or({});

            mappings[index] = gpu->memory_map(buffers[index]).value_or({});

            ASSERT_TRUE(buffers[index]);
            ASSERT_TRUE(mappings[index]);
        }

        const auto testCleanup = finally(
            [&]
            {
                ASSERT_TRUE(gpu->wait_idle());

                gpu->destroy(pool);

                for (auto buffer : buffers)
                {
                    ASSERT_TRUE(gpu->memory_unmap(buffer));
                    gpu->destroy(buffer);
                }
            });

        using data_array = std::array<i32, bufferSize / sizeof(i32)>;

        data_array data;
        std::iota(std::begin(data), std::end(data), 0);

        const span dataSpan = as_bytes(span{data});

        u64 lastSubmitIndex{};

        ASSERT_TRUE(gpu->begin_frame());

        {
            // The first 2 uploads will work, after that we need to flush because we used the whole staging buffer

            const expected<staging_buffer_span> staged[] = {
                stagingBuffer.stage(dataSpan),
                stagingBuffer.stage(dataSpan),
                stagingBuffer.stage(dataSpan),
                stagingBuffer.stage(dataSpan),
            };

            ASSERT_TRUE(staged[0]);
            ASSERT_TRUE(staged[1]);
            ASSERT_FALSE(staged[2]);
            ASSERT_FALSE(staged[3]);

            hptr<command_buffer> commandBuffer;
            ASSERT_TRUE(gpu->fetch_command_buffers(pool, {&commandBuffer, 1}));

            ASSERT_TRUE(gpu->begin_command_buffer(commandBuffer));

            stagingBuffer.upload(commandBuffer, *staged[0], buffers[0], 0);
            stagingBuffer.upload(commandBuffer, *staged[1], buffers[1], 0);

            ASSERT_TRUE(gpu->end_command_buffer(commandBuffer));

            const queue_submit_descriptor submit{
                .commandBuffers = {&commandBuffer, 1},
                .isLastOfFrame = true,
            };

            const expected submitRes = gpu->submit(universalQueue, submit);
            ASSERT_TRUE(submitRes);

            lastSubmitIndex = *submitRes;
            stagingBuffer.end_submit(lastSubmitIndex);
        }

        ASSERT_TRUE(gpu->end_frame());

        ASSERT_TRUE(gpu->begin_frame());
        ASSERT_TRUE(gpu->wait_for_submit_completion(lastSubmitIndex));

        ASSERT_TRUE(gpu->memory_invalidate({buffers, buffersCount}));

        auto readbackBuffer = [](void* mapping)
        {
            data_array readback;
            std::memcpy(&readback, mapping, sizeof(readback));
            return readback;
        };

        ASSERT_EQ(readbackBuffer(mappings[0]), data);
        ASSERT_EQ(readbackBuffer(mappings[1]), data);

        {
            stagingBuffer.notify_finished_frames(lastSubmitIndex);
            ASSERT_TRUE(gpu->reset_command_buffer_pool(pool));

            const expected<staging_buffer_span> staged[] = {
                stagingBuffer.stage(dataSpan),
                stagingBuffer.stage(dataSpan),
                stagingBuffer.stage(dataSpan),
                stagingBuffer.stage(dataSpan),
            };

            // The first uploads will work, after that we need to flush because we used the whole staging buffer
            ASSERT_TRUE(staged[0]);
            ASSERT_TRUE(staged[1]);
            ASSERT_FALSE(staged[2]);
            ASSERT_FALSE(staged[3]);

            hptr<command_buffer> commandBuffer;
            ASSERT_TRUE(gpu->fetch_command_buffers(pool, {&commandBuffer, 1}));

            ASSERT_TRUE(gpu->begin_command_buffer(commandBuffer));

            stagingBuffer.upload(commandBuffer, *staged[0], buffers[2], 0);
            stagingBuffer.upload(commandBuffer, *staged[1], buffers[3], 0);

            ASSERT_TRUE(gpu->end_command_buffer(commandBuffer));

            const queue_submit_descriptor submit{
                .commandBuffers = {&commandBuffer, 1},
                .isLastOfFrame = true,
            };

            const expected submitRes = gpu->submit(universalQueue, submit);
            ASSERT_TRUE(submitRes);

            lastSubmitIndex = *submitRes;
            stagingBuffer.end_submit(lastSubmitIndex);
        }

        ASSERT_TRUE(gpu->end_frame());

        ASSERT_TRUE(gpu->begin_frame());
        ASSERT_TRUE(gpu->wait_for_submit_completion(lastSubmitIndex));
        ASSERT_TRUE(gpu->memory_invalidate({buffers, buffersCount}));

        ASSERT_EQ(readbackBuffer(mappings[2]), data);
        ASSERT_EQ(readbackBuffer(mappings[3]), data);

        // Prepare some data to overwrite the buffers with
        std::array<i32, data_array{}.size() / 2> halfSizeData;
        std::fill(std::begin(halfSizeData), std::end(halfSizeData), 42);

        const auto newDataSpan = as_bytes(span{halfSizeData});

        data_array newExpected = data;
        std::copy(halfSizeData.begin(), halfSizeData.end(), newExpected.begin());

        {
            // Now upload different data to 0, 1 and 2, check that 3 is still the same as before and the others are
            // updated
            stagingBuffer.notify_finished_frames(lastSubmitIndex);
            ASSERT_TRUE(gpu->reset_command_buffer_pool(pool));

            const expected<staging_buffer_span> staged[] = {
                stagingBuffer.stage(newDataSpan),
                stagingBuffer.stage(newDataSpan),
                stagingBuffer.stage(newDataSpan),
            };

            ASSERT_TRUE(staged[0]);
            ASSERT_TRUE(staged[1]);
            ASSERT_TRUE(staged[2]);

            hptr<command_buffer> commandBuffer{};
            ASSERT_TRUE(gpu->fetch_command_buffers(pool, {&commandBuffer, 1}));

            ASSERT_TRUE(gpu->begin_command_buffer(commandBuffer));

            stagingBuffer.upload(commandBuffer, *staged[0], buffers[0], 0);
            stagingBuffer.upload(commandBuffer, *staged[1], buffers[1], 0);
            stagingBuffer.upload(commandBuffer, *staged[2], buffers[2], 0);

            ASSERT_TRUE(gpu->end_command_buffer(commandBuffer));

            const queue_submit_descriptor submit{
                .commandBuffers = {&commandBuffer, 1},
                .isLastOfFrame = true,
            };

            const expected submitRes = gpu->submit(universalQueue, submit);
            ASSERT_TRUE(submitRes);

            lastSubmitIndex = *submitRes;
            stagingBuffer.end_submit(lastSubmitIndex);
        }

        ASSERT_TRUE(gpu->end_frame());
        ASSERT_TRUE(gpu->wait_for_submit_completion(lastSubmitIndex));

        ASSERT_TRUE(gpu->memory_invalidate({buffers, buffersCount}));

        ASSERT_EQ(newExpected, readbackBuffer(mappings[0]));
        ASSERT_EQ(newExpected, readbackBuffer(mappings[1]));
        ASSERT_EQ(newExpected, readbackBuffer(mappings[2]));
        ASSERT_NE(newExpected, readbackBuffer(mappings[3]));
    }

    TEST(staging_buffer, wrap_around_copy_to_and_from)
    {
        constexpr u32 stagingBufferSize{128u};
        constexpr u32 initialAllocSize{96u};
        constexpr u32 wrappedAllocSize{80u}; // 32 bytes in segment 0 [96..128), 48 bytes in segment 1 [0..48)

        unique_ptr gpu = create_instance("staging_buffer_wrap_around_test");

        const auto cleanup = finally([&] { gpu->shutdown(); });

        ASSERT_TRUE(gpu->finalize_init(
            {
                .requireHardwareRaytracing = false,
            },
            {}));

        staging_buffer stagingBuffer;
        ASSERT_TRUE(stagingBuffer.init(*gpu, stagingBufferSize));

        const h32 universalQueue = gpu->get_universal_queue();

        const h32 pool = gpu->create_command_buffer_pool(command_buffer_pool_descriptor{
                                                             .queue = universalQueue,
                                                             .numCommandBuffers = 1,
                                                         })
                             .value_or({});

        ASSERT_TRUE(pool);

        const h32 dstBuffer = gpu->create_buffer({
                                                     .size = wrappedAllocSize,
                                                     .memoryProperties = {memory_usage::gpu_to_cpu},
                                                     .usages = buffer_usage::transfer_destination,
                                                 })
                                  .value_or({});

        void* const dstMapping = gpu->memory_map(dstBuffer).value_or({});
        ASSERT_TRUE(dstBuffer);
        ASSERT_TRUE(dstMapping);

        const auto testCleanup = finally(
            [&]
            {
                ASSERT_TRUE(gpu->wait_idle());
                gpu->destroy(pool);
                ASSERT_TRUE(gpu->memory_unmap(dstBuffer));
                gpu->destroy(dstBuffer);
            });

        // Advance the ring buffer to offset 96 and release it so the next 80-byte allocation wraps around
        const auto firstAlloc = stagingBuffer.stage_allocate(initialAllocSize);
        ASSERT_TRUE(firstAlloc);
        stagingBuffer.end_submit(1);
        stagingBuffer.notify_finished_frames(1);

        const auto wrapped = stagingBuffer.stage_allocate(wrappedAllocSize);
        ASSERT_TRUE(wrapped);
        ASSERT_EQ(wrapped->segments[0].begin, 96u);
        ASSERT_EQ(wrapped->segments[0].end, 128u);
        ASSERT_EQ(wrapped->segments[1].begin, 0u);
        ASSERT_EQ(wrapped->segments[1].end, 48u);

        std::array<u32, wrappedAllocSize / sizeof(u32)> expectedData{};
        std::iota(expectedData.begin(), expectedData.end(), 100u);

        const auto expectedBytes = as_bytes(span{expectedData});

        // Write in 16-byte chunks:
        // [0..16) in seg 0, [16..32) in seg 0, [32..48) in seg 1, [48..64) in seg 1, [64..80) in seg 1
        // Also test a chunk straddling the boundary by writing with 20-byte chunks instead:
        // [0..20) in seg 0, [20..40) straddling seg 0 -> seg 1, [40..60) in seg 1, [60..80) in seg 1
        constexpr u64 chunkSize{20u};
        for (u64 offset = 0u; offset < wrappedAllocSize; offset += chunkSize)
        {
            stagingBuffer.copy_to(*wrapped, offset, expectedBytes.subspan(offset, chunkSize));
        }

        // Verify copy_from with offsets across both segments
        std::array<u32, wrappedAllocSize / sizeof(u32)> copiedBack{};
        const auto copiedBackBytes = as_writable_bytes(span{copiedBack});

        for (u64 offset = 0u; offset < wrappedAllocSize; offset += chunkSize)
        {
            stagingBuffer.copy_from(copiedBackBytes.subspan(offset, chunkSize), *wrapped, offset);
        }

        ASSERT_EQ(copiedBack, expectedData);

        // Verify GPU upload of the wrapped span
        ASSERT_TRUE(gpu->begin_frame());

        hptr<command_buffer> commandBuffer{};
        ASSERT_TRUE(gpu->fetch_command_buffers(pool, {&commandBuffer, 1}));
        ASSERT_TRUE(gpu->begin_command_buffer(commandBuffer));

        stagingBuffer.upload(commandBuffer, *wrapped, dstBuffer, 0);

        ASSERT_TRUE(gpu->end_command_buffer(commandBuffer));

        const expected submitRes = gpu->submit(universalQueue,
            queue_submit_descriptor{
                .commandBuffers = {&commandBuffer, 1},
                .isLastOfFrame = true,
            });
        ASSERT_TRUE(submitRes);

        stagingBuffer.end_submit(*submitRes);
        ASSERT_TRUE(gpu->end_frame());

        ASSERT_TRUE(gpu->wait_for_submit_completion(*submitRes));
        ASSERT_TRUE(gpu->memory_invalidate({&dstBuffer, 1}));

        std::array<u32, wrappedAllocSize / sizeof(u32)> gpuReadback{};
        std::memcpy(gpuReadback.data(), dstMapping, sizeof(gpuReadback));
        ASSERT_EQ(gpuReadback, expectedData);
    }
}