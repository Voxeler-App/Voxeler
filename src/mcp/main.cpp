// voxeler_mcp <folder> [folder ...]
// Lets an assistant work on voxel scenes in these folders, over stdin and stdout.
#include <cstdio>
#include <iostream>

#include "server.hpp"

namespace {

constexpr const char* kUsage =
    "usage: voxeler_mcp <folder> [folder ...]\n"
    "An assistant starts this program and speaks to it over stdin and stdout (Model Context Protocol).\n"
    "It only reads and writes files in these folders and what is in them.\n";

void serve(vxl::mcp::Server& server) {
    while (const auto line = vxl::mcp::next_line(std::cin, vxl::mcp::kLongestMessage)) {
        if (!line->too_long && line->text.find_first_not_of(" \t\r") == std::string::npos) continue;
        const auto answer = line->too_long ? vxl::mcp::too_long_answer() : server.answer(line->text);
        // Flushed at once, since the client waits for it.
        if (answer) std::cout << *answer << std::endl;
        if (!std::cout) throw vxl::FileError("nobody reads the answers");
    }
}

std::optional<vxl::mcp::Server> server_for(const std::vector<std::filesystem::path>& folders) {
    try {
        return vxl::mcp::Server(vxl::mcp::Folders(folders));
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n%s", e.what(), kUsage);
        return std::nullopt;
    }
}

}  // namespace

#ifdef _WIN32
// Or folders with accents in their names would arrive broken.
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    auto server = server_for({argv + 1, argv + argc});
    if (!server) return 2;
    try {
        serve(*server);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    return 0;
}
