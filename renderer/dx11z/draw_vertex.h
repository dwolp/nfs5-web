#pragma once
#include <cstdint>
struct DrawVertex {
    float x, y, z, w;
    float u, v;
    uint32_t color;
    uint32_t specular;
    // G10: UV rectangle of the triangle (minU, minV, maxU, maxV) for magnified
    // 2D art outside the race; all zero = no clamp. Set per triangle in
    // FlushVerts, so multi-quad UI meshes get one rect per sub-image.
    float rect[4];
};
