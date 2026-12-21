module intersection;

import renderer.geometry.volumes;

public bool intersects_or_contains(frustum f, aabb box)
{
    const float3 minMax[2] = { box.min, box.max };

    for (uint i = 0u; i < 6u; ++i)
    {
        const plane pl = f.planes[i];

        const uint nx = pl.normal.x < 0.0f ? 1u : 0u;
        const uint ny = pl.normal.y < 0.0f ? 1u : 0u;
        const uint nz = pl.normal.z < 0.0f ? 1u : 0u;

        const float3 p = float3(minMax[nx].x, minMax[ny].y, minMax[nz].z);
        const float d = dot(pl.normal, p);

        if (d > -pl.offset)
        {
            return false;
        }
    }

    return true;
}
