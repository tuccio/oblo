import renderer.alpha_mask;

[shader("anyhit")]
void main(in BuiltInTriangleIntersectionAttributes attribs)
{
    if (!alpha_mask_accept_hit(InstanceID(), PrimitiveIndex(), attribs.barycentrics, 2.0f))
    {
        IgnoreHit();
    }
}
