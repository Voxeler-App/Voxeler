// Two-level grid walk over a brickmap. Rays are in grid space, where one unit is one voxel.

const uint OCCUPIED = 0x80000000u;

struct Hit {
    float t;
    ivec3 cell;
    vec3 normal;
    uint color;
    uint marked;
};

ivec3 atlas_origin(uint entry) {
    uint id = entry & ~OCCUPIED;
    return ivec3((id >> 7) & 63u, id >> 13, id & 127u) * 8;
}

uvec2 voxel_at(usampler3D brick_index, usampler3D brick_atlas, ivec3 cell, ivec3 bricks) {
    if (any(lessThan(cell, ivec3(0))) || any(greaterThanEqual(cell, bricks * 8))) return uvec2(0u);
    uint entry = texelFetch(brick_index, cell >> 3, 0).r;
    if ((entry & OCCUPIED) == 0u) return uvec2(0u);
    return texelFetch(brick_atlas, atlas_origin(entry) + (cell & 7), 0).rg;
}

// Every step enters another cell, and rays never turn back.
int most_steps(ivec3 bricks) { return (bricks.x + bricks.y + bricks.z) * 8; }

vec3 safe_direction(vec3 d) {
    return vec3(abs(d.x) < 1e-6 ? 1e-6 : d.x, abs(d.y) < 1e-6 ? 1e-6 : d.y, abs(d.z) < 1e-6 ? 1e-6 : d.z);
}

// 1 on this axis, if there is one. Direct3D takes no component to write to that is only known while running.
ivec3 unit(int axis) { return ivec3(equal(ivec3(0, 1, 2), ivec3(axis))); }

// 1 on the axis with the smallest value.
ivec3 nearest_axis(vec3 v) { return v.x < v.y ? (v.x < v.z ? ivec3(1, 0, 0) : ivec3(0, 0, 1)) : (v.y < v.z ? ivec3(0, 1, 0) : ivec3(0, 0, 1)); }

// Starts in a known cell, so rays leaving a surface cannot hit it again.
bool march(usampler3D brick_index, usampler3D brick_atlas, vec3 origin, vec3 direction, ivec3 cell, vec3 normal, float t, ivec3 bricks, out Hit hit) {
    vec3 inverse = 1.0 / direction;
    vec3 ahead = step(0.0, direction);
    ivec3 onward = ivec3(ahead) * 2 - 1, crossed = ivec3(0);
    ivec3 brick = cell >> 3, to_atlas = ivec3(0);
    uint entry = 0u;
    bool entered = true;
    for (int i = most_steps(bricks); i > 0; --i) {
        if (entered) {
            if (any(greaterThanEqual(uvec3(brick), uvec3(bricks)))) return false;
            entry = texelFetch(brick_index, brick, 0).r;
            to_atlas = atlas_origin(entry) - brick * 8;
        }
        // The empty block around the cell. The ray moves to where it leaves it.
        ivec3 low, high;
        if ((entry & OCCUPIED) == 0u) {
            low = (brick - int(entry) + 1) * 8;
            high = (brick + int(entry)) * 8;
        } else {
            uvec2 voxel = texelFetch(brick_atlas, cell + to_atlas, 0).rg;
            if (voxel.x != 0u) {
                hit = Hit(t, cell, crossed == ivec3(0) ? normal : -vec3(crossed * onward), voxel.x, voxel.y);
                return true;
            }
            low = cell & ~int(voxel.y);
            high = low + int(voxel.y) + 1;
        }
        vec3 exits = (mix(vec3(low), vec3(high), ahead) - origin) * inverse;
        crossed = nearest_axis(exits);
        t = max(t, min(exits.x, min(exits.y, exits.z)));
        ivec3 inside = clamp(ivec3(floor(origin + direction * t)), low, high - 1);
        cell = mix(inside, mix(low - 1, high, greaterThan(onward, ivec3(0))), equal(crossed, ivec3(1)));
        entered = (cell >> 3) != brick;
        brick = cell >> 3;
    }
    return false;
}

bool trace(usampler3D brick_index, usampler3D brick_atlas, vec3 origin, vec3 direction, ivec3 bricks, out Hit hit) {
    vec3 size = vec3(bricks * 8);
    vec3 a = -origin / direction;
    vec3 b = (size - origin) / direction;
    vec3 near = min(a, b), far = max(a, b);
    float enter = max(max(near.x, near.y), max(near.z, 0.0));
    if (enter >= min(far.x, min(far.y, far.z))) return false;
    // Rays from the ground start right on a side of the grid. Those from within have crossed none.
    int axis = near.x == enter ? 0 : (near.y == enter ? 1 : (near.z == enter ? 2 : -1));
    vec3 normal = vec3(unit(axis)) * mix(vec3(1.0), vec3(-1.0), greaterThan(direction, vec3(0.0)));
    ivec3 cell = clamp(ivec3(floor(origin + direction * enter)), ivec3(0), bricks * 8 - 1);
    return march(brick_index, brick_atlas, origin, direction, cell, normal, enter, bricks, hit);
}
