struct shadow_payload
{
    float hitDistance;
};

[shader("miss")]
void main(inout shadow_payload payload)
{
    payload.hitDistance = -1.0f;
}
