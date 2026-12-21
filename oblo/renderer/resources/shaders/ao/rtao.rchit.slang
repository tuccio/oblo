struct ao_payload
{
    float hitDistance;
};

[shader("closesthit")]
void main(inout ao_payload payload, in BuiltInTriangleIntersectionAttributes attribs)
{
    payload.hitDistance = RayTCurrent();
}
