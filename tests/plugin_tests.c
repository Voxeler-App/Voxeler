/* In C, as the interface promises. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "plugin/voxeler.h"

size_t test_scene(unsigned char* out, size_t room);

static int failures = 0;
#define CHECK(what) \
    do { \
        if (!(what)) { \
            printf("%s:%d: not true: %s\n", __FILE__, __LINE__, #what); \
            ++failures; \
        } \
    } while (0)

static int near(float a, float b) { return fabsf(a - b) < 1e-5f; }

static void check_shapes(const VxlScene* scene) {
    VxlMesh block = vxl_mesh(scene, 0, 0, 0), glass = vxl_mesh(scene, 1, 0, 1);
    float low[3] = {1e9f, 1e9f, 1e9f}, high[3] = {-1e9f, -1e9f, -1e9f};
    uint32_t i;
    int k;
    CHECK(vxl_object_count(scene) == 2);
    CHECK(block.index_count == 36 && block.corners == 24);
    CHECK(glass.index_count == 36);
    CHECK(vxl_mesh(scene, 0, 0, 1).index_count == 0);
    CHECK(vxl_mesh(scene, 2, 0, 0).points == NULL && vxl_mesh(scene, -1, 0, 0).points == NULL && vxl_mesh(scene, 0, 1, 0).points == NULL);
    for (i = 0; i < block.corners; ++i) {
        for (k = 0; k < 3; ++k) {
            low[k] = fminf(low[k], block.points[3 * i + (uint32_t)k]);
            high[k] = fmaxf(high[k], block.points[3 * i + (uint32_t)k]);
        }
        CHECK(block.places[2 * i] >= 0.0f && block.places[2 * i + 1] <= 1.0f);
    }
    CHECK(near(low[0], -1.0f) && near(low[1], 0.0f) && near(low[2], -1.0f));
    CHECK(near(high[0], 1.0f) && near(high[1], 1.0f) && near(high[2], 1.0f));
    for (i = 0; i < block.index_count; i += 3) {
        const float *a = block.points + 3 * block.indices[i], *b = block.points + 3 * block.indices[i + 1], *c = block.points + 3 * block.indices[i + 2], *n = block.normals + 3 * block.indices[i];
        const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        CHECK(n[0] * (u[1] * v[2] - u[2] * v[1]) + n[1] * (u[2] * v[0] - u[0] * v[2]) + n[2] * (u[0] * v[1] - u[1] * v[0]) > 0.0f);
    }
    CHECK(vxl_error(scene, 0, 0) == 0.0f);
}

static void check_animation(const VxlScene* scene) {
    int i, still = 0, moving = 0, late = 0;
    CHECK(near(vxl_duration(scene), 2.25f));
    CHECK(vxl_place_count(scene) == 3);
    CHECK(vxl_place(scene, 3).name == NULL);
    for (i = 0; i < vxl_place_count(scene); ++i) {
        const VxlPlace p = vxl_place(scene, i);
        if (p.stand_count == 1) ++still;
        else CHECK(strcmp(p.name, "Bl\xc3\xb6" "ck") == 0);
        if (p.stand_count == 3) {
            ++moving;
            CHECK(p.object == 0);
            CHECK(p.stands[0].shown && p.stands[1].shown && !p.stands[2].shown);
            CHECK(near(p.stands[1].seconds, 1.0f) && near(p.stands[2].seconds, 2.0f));
            CHECK(near(p.stands[1].at[1] - p.stands[0].at[1], 2.5f));
        }
        if (p.stand_count == 2) {
            ++late;
            CHECK(p.object == 1);
            CHECK(!p.stands[0].shown && p.stands[1].shown && near(p.stands[1].seconds, 2.0f));
        }
    }
    CHECK(still == 1 && moving == 1 && late == 1);
}

static void check_images(const VxlScene* scene) {
    const VxlImage color = vxl_image(scene, VXL_COLOR), surface = vxl_image(scene, VXL_SURFACE);
    int i, clear = 0;
    CHECK(color.width > 0 && color.width == surface.width && color.height == surface.height);
    for (i = 0; i < color.width * color.height; ++i) clear += color.pixels[4 * i + 3] < 255;
    CHECK(clear > 0 && clear < color.width * color.height);
    CHECK(vxl_image(scene, VXL_GLOW).pixels == NULL);
    CHECK(vxl_image(scene, 3).pixels == NULL && vxl_image(scene, -1).pixels == NULL);
    CHECK(vxl_glow_strength(scene) == 1.0f);
}

static void refuse(const unsigned char* bytes, size_t size, VxlOptions options, const char* word) {
    VxlScene* scene = vxl_open(bytes, size, &options);
    CHECK(scene == NULL);
    if (!strstr(vxl_problem(), word)) printf("said: %s\n", vxl_problem()), ++failures;
    vxl_close(scene);
}

/* With a name, the scene is only written there, for tests of the plugins. */
static int write_scene(const char* name, const unsigned char* bytes, size_t size) {
    FILE* file = fopen(name, "wb");
    const int fine = file && fwrite(bytes, 1, size, file) == size;
    return !(file && fclose(file) == 0 && fine);
}

int main(int argc, char** argv) {
    const size_t size = test_scene(NULL, 0);
    unsigned char* bytes = malloc(size);
    VxlOptions options = vxl_usual_options(), wrong = options;
    VxlScene* scene;
    if (!bytes || test_scene(bytes, size) != size) return 1;
    if (argc > 1) return write_scene(argv[1], bytes, size);
    options.voxel_size = 0.5f;
    scene = vxl_open(bytes, size, &options);
    if (!scene) return printf("%s\n", vxl_problem()), 1;
    check_shapes(scene);
    check_animation(scene);
    check_images(scene);
    vxl_close(scene);
    wrong.rate = 8;
    scene = vxl_open(bytes, size, &wrong);
    CHECK(scene && near(vxl_duration(scene), 1.125f));
    vxl_close(scene);
    wrong = options;

    refuse(bytes, 0, options, "voxel scene");
    refuse(bytes, size - 1, options, "");
    bytes[size / 2] ^= 1;
    refuse(bytes, size, options, "damaged");
    bytes[size / 2] ^= 1;
    wrong.voxel_size = 0.0f, refuse(bytes, size, wrong, "size of a voxel"), wrong = options;
    wrong.voxel_size = NAN, refuse(bytes, size, wrong, "size of a voxel"), wrong = options;
    wrong.detail = 0.0f, refuse(bytes, size, wrong, "detail"), wrong = options;
    wrong.levels = 9, refuse(bytes, size, wrong, "levels"), wrong = options;
    wrong.texels = 0, refuse(bytes, size, wrong, "texels"), wrong = options;
    wrong.pivot = 3, refuse(bytes, size, wrong, "pivot"), wrong = options;
    wrong.rate = -1, refuse(bytes, size, wrong, "speed"), wrong = options;
    wrong.rate = 61, refuse(bytes, size, wrong, "speed");
    free(bytes);
    if (!failures) printf("all right\n");
    return failures != 0;
}
