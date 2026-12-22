struct shadow_payload
{
    float hitDistance;
};

[shader("closesthit")]
void main(inout shadow_payload payload, in BuiltInTriangleIntersectionAttributes attribs)
{
    payload.hitDistance = RayTCurrent();
}
