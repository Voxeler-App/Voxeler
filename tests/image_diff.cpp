// image_diff <a.png> <b.png> <max mean difference>. Difference is per channel, 0..255.
#include <cstdio>
#include <cstdlib>
#include <memory>

#include <stb_image.h>

int main(int argc, char** argv) {
    if (argc != 4) return 2;
    int w[2]{}, h[2]{}, n = 0;
    using Image = std::unique_ptr<stbi_uc, void (*)(void*)>;
    const Image a(stbi_load(argv[1], &w[0], &h[0], &n, 4), stbi_image_free), b(stbi_load(argv[2], &w[1], &h[1], &n, 4), stbi_image_free);
    if (!a || !b || w[0] != w[1] || h[0] != h[1]) {
        std::printf("images are missing or differ in size\n");
        return 1;
    }
    const int count = w[0] * h[0] * 4;
    double total = 0.0;
    int large = 0;
    for (int i = 0; i < count; ++i) {
        const int d = std::abs(a.get()[i] - b.get()[i]);
        total += d;
        large += d > 16 ? 1 : 0;
    }
    std::printf("mean difference %.4f, %.3f%% of channels differ by more than 16\n", total / count, 100.0 * large / count);
    return total / count <= std::atof(argv[3]) ? 0 : 1;
}
