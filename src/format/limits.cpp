#include "limits.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>

namespace vxl {

std::optional<std::string> beyond_limits(const Document& doc) {
    const auto problem = [&](const auto& self, int id, int64_t above, int depth) -> std::optional<std::string> {
        const auto& t = std::get<TransformNode>(doc.nodes.at(id));
        int64_t distance = 0;
        for (const TransformKey& k : t.keys)
            for (int a = 0; a < 3; ++a) distance = std::max(distance, std::abs(int64_t{k.transform.translation[a]}));
        if (above + distance > kMaxPosition) return "an object is too far away. Positions go up to " + std::to_string(kMaxPosition);
        if (depth + 1 > kMaxDepth) return "the groups are nested too deeply";
        if (const auto* group = std::get_if<GroupNode>(&doc.nodes.at(t.child)))
            for (const int c : group->children)
                if (auto below = self(self, c, above + distance, depth + 2)) return below;
        return std::nullopt;
    };
    return problem(problem, kRootNode, 0, 0);
}

}  // namespace vxl
