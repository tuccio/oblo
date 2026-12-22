import pathtracing.pathtracing;

[shader("miss")]
void main(inout shadow_payload payload)
{
    payload.isShadowed = false;
}
