// Two-level grid walk over a brickmap. Rays are in grid space, where one unit is one voxel.

const uint OCCUPIED = 0x80000000u;
const int MAX_STEPS = 1024;

struct Hit {
    float t;
    ivec3 cell;
    vec3 normal;
    uint color;
    uint marked;
};

ivec3 atlas_origin(uint entry) {
    uint id = entry & ~OCCUPIED;
    return ivec3(id % 64u, (id / 64u) % 64u, id / 4096u) * 8;
}

uvec2 voxel_at(usampler3D brick_index, usampler3D brick_atlas, ivec3 cell, ivec3 bricks) {
    if (any(lessThan(cell, ivec3(0))) || any(greaterThanEqual(cell, bricks * 8))) return uvec2(0u);
    uint entry = texelFetch(brick_index, cell >> 3, 0).r;
    if ((entry & OCCUPIED) == 0u) return uvec2(0u);
    return texelFetch(brick_atlas, atlas_origin(entry) + (cell & 7), 0).rg;
}

vec3 safe_direction(vec3 d) {
    return vec3(abs(d.x) < 1e-6 ? 1e-6 : d.x, abs(d.y) < 1e-6 ? 1e-6 : d.y, abs(d.z) < 1e-6 ? 1e-6 : d.z);
}

int smallest_axis(vec3 v) { return v.x < v.y ? (v.x < v.z ? 0 : 2) : (v.y < v.z ? 1 : 2); }

// Starts in a known cell, so rays leaving a surface cannot hit it again.
bool march(usampler3D brick_index, usampler3D brick_atlas, vec3 origin, vec3 direction, ivec3 cell, vec3 normal, float t, ivec3 bricks, out Hit hit) {
    ivec3 size = bricks * 8;
    vec3 inverse = 1.0 / direction;
    bvec3 forward = greaterThan(direction, vec3(0.0));
    for (int i = 0; i < MAX_STEPS; ++i) {
        if (any(lessThan(cell, ivec3(0))) || any(greaterThanEqual(cell, size))) return false;
        ivec3 brick = cell >> 3;
        uint entry = texelFetch(brick_index, brick, 0).r;
        ivec3 low, high;
        if ((entry & OCCUPIED) == 0u) {
            low = (brick - int(entry) + 1) * 8;
            high = (brick + int(entry)) * 8;
        } else {
            uvec2 voxel = texelFetch(brick_atlas, atlas_origin(entry) + (cell & 7), 0).rg;
            if (voxel.x != 0u) {
                hit = Hit(t, cell, normal, voxel.x, voxel.y);
                return true;
            }
            low = cell;
            high = cell + 1;
        }
        vec3 exits = (vec3(mix(low, high, forward)) - origin) * inverse;
        int axis = smallest_axis(exits);
        t = max(t, exits[axis]);
        cell = clamp(ivec3(floor(origin + direction * t)), low, high - 1);
        cell[axis] = forward[axis] ? high[axis] : low[axis] - 1;
        normal = vec3(0.0);
        normal[axis] = forward[axis] ? -1.0 : 1.0;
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
    vec3 normal = vec3(0.0);
    if (enter > 0.0) {
        int axis = near.x == enter ? 0 : (near.y == enter ? 1 : 2);
        normal[axis] = direction[axis] > 0.0 ? -1.0 : 1.0;
    }
    ivec3 cell = clamp(ivec3(floor(origin + direction * enter)), ivec3(0), bricks * 8 - 1);
    return march(brick_index, brick_atlas, origin, direction, cell, normal, enter, bricks, hit);
}
