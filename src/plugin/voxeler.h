/* Voxeler's scenes for game engines: meshes, textures and animation from a .vxlr or .vox file.
   Lengths are in meters, Y is up, X points right and Z toward the viewer. Corners of triangles go counterclockwise seen from outside, as in glTF.
   Functions may be called from any thread, but closing a scene ends everything that was taken from it. */
#ifndef VOXELER_H
#define VOXELER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { VXL_PIVOT_FEET = 0, VXL_PIVOT_CENTER = 1, VXL_PIVOT_SCENE = 2 };

typedef struct VxlOptions {
    float voxel_size; /* in meters */
    float detail;     /* share of the triangles the exact shape needs, up to 1 */
    int32_t levels;   /* of detail, each with half the triangles of the one before: 1 to 8 */
    int32_t texels;   /* of the textures, per voxel: 1 to 8 */
    int32_t pivot;    /* where meshes have their origin: middle of the underside, middle, or origin of the scene */
    int32_t separate; /* 0 for one mesh, 1 to keep the objects of the scene apart. Copies share a mesh */
    int32_t animated; /* 0 for the first frame, 1 for all of them */
    int32_t rate;     /* frames of the animation in a second. 0 for the speed the scene has */
} VxlOptions;
/* 0.1 m, exact, one level, one texel, feet, separate, animated, own speed. */
VxlOptions vxl_usual_options(void);

typedef struct VxlScene VxlScene;
/* The bytes are not needed afterwards. NULL when it fails, and vxl_problem says why. */
VxlScene* vxl_open(const void* bytes, size_t size, const VxlOptions* options);
/* What went wrong last on this thread, in UTF-8, until the next vxl_open there. */
const char* vxl_problem(void);
void vxl_close(VxlScene* scene);

typedef struct VxlMesh {
    const float* points;  /* 3 for each corner */
    const float* normals; /* 3 for each corner */
    const float* places;  /* 2 for each corner: where it is on the textures, from the top left, 0 to 1 */
    const uint32_t* indices; /* 3 for each triangle */
    uint32_t corners;
    uint32_t index_count;
} VxlMesh;
int32_t vxl_object_count(const VxlScene* scene);
/* `glass` is 1 for the clear part of an object and 0 for the rest. Either can be empty. Empty too when there is no such mesh. */
VxlMesh vxl_mesh(const VxlScene* scene, int32_t object, int32_t level, int32_t glass);
/* About how far a level strays from the exact shape, in meters. */
float vxl_error(const VxlScene* scene, int32_t object, int32_t level);

/* From this time until the next one. */
typedef struct VxlStand {
    float seconds;
    float at[3];
    int32_t shown;
} VxlStand;
/* Where the scene shows an object. Voxels that change have a place for each of their looks, with the same name and node, only one of them shown at a time. */
typedef struct VxlPlace {
    const char* name; /* in UTF-8 */
    int32_t node;
    int32_t object;
    const VxlStand* stands; /* the first at 0 seconds. More than one when something changes */
    int32_t stand_count;
} VxlPlace;
int32_t vxl_place_count(const VxlScene* scene);
VxlPlace vxl_place(const VxlScene* scene, int32_t place);
/* Of the whole animation, in seconds. 0 when there is none. */
float vxl_duration(const VxlScene* scene);

enum { VXL_COLOR = 0, VXL_SURFACE = 1, VXL_GLOW = 2 };
/* One for all objects. Color: opacity in alpha. Surface: roughness in green, metal in blue. Glow: empty when nothing glows. */
typedef struct VxlImage {
    const uint8_t* pixels; /* red, green, blue, alpha, top row first */
    int32_t width;
    int32_t height;
} VxlImage;
VxlImage vxl_image(const VxlScene* scene, int32_t which);
/* What the glow is multiplied with. */
float vxl_glow_strength(const VxlScene* scene);

#ifdef __cplusplus
}
#endif

#endif
