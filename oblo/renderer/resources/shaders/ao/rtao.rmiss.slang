struct ao_payload
{
    float hitDistance;
};

[shader("miss")]
void main(inout ao_payload payload)
{
    payload.hitDistance = -1.0f;
}
