import particles.particle_common;
import renderer.camera;

[[vk::binding(0, 0)]]
ConstantBuffer<camera_buffer> b_CameraBuffer;
[[vk::binding(1, 0)]]
ConstantBuffer<particle_frame_params> b_Params;
[[vk::binding(4, 0)]]
Texture2D<float> t_InDepthBuffer;

struct FragmentInput
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    float emissive : TEXCOORD1;
    float viewDepth : TEXCOORD2;
};

[shader("fragment")]
float4 main(FragmentInput input) : SV_Target0
{
    const float2 centered = input.uv * 2.0f - 1.0f;
    float shapeMask = 1.0f;

    if (b_Params.shape == particle_shape.soft_circle)
    {
        const float distSq = dot(centered, centered);

        if (distSq > 1.0f)
        {
            discard;
        }

        shapeMask = pow(saturate(1.0f - distSq), 1.5f);
    }
    else if (b_Params.shape == particle_shape.circle)
    {
        const float dist = length(centered);
        const float aa = max(fwidth(dist), 0.001f);
        shapeMask = 1.0f - smoothstep(1.0f - aa, 1.0f + aa, dist);

        if (shapeMask <= 0.001f)
        {
            discard;
        }
    }

    float depthFade = 1.0f;

    if (b_Params.softFadeDistance > 0.0f)
    {
        uint2 depthRes;
        t_InDepthBuffer.GetDimensions(depthRes.x, depthRes.y);
        const int2 px = clamp(int2(input.position.xy), int2(0, 0), int2(depthRes) - int2(1, 1));
        const float sceneDepth = t_InDepthBuffer.Load(int3(px, 0));

        if (!camera_depth_no_hit(sceneDepth))
        {
            const float2 uv = input.position.xy / float2(depthRes);
            const float3 sceneWS = camera_unproject_world_space(b_CameraBuffer, uv * 2.0f - 1.0f, sceneDepth);
            const float sceneViewDepth = -mul(b_CameraBuffer.view, float4(sceneWS, 1.0f)).z;
            depthFade = saturate((sceneViewDepth - input.viewDepth) / b_Params.softFadeDistance);
        }
    }

    const float alpha = saturate(input.color.a * shapeMask * depthFade);
    const float3 hdrColor = input.color.rgb * (1.0f + max(0.0f, input.emissive));
    return float4(hdrColor, alpha);
}