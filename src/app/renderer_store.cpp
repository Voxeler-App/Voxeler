#include "renderer_store.hpp"

#include <algorithm>

namespace vxl {

const RendererStore::Files& RendererStore::files_of(const OfflineEngine& engine) {
    if (const auto known = files_.find(&engine); known != files_.end()) return known->second;
    Files files;
    const RendererPart *python = renderer_part(kPythonPart), *part = renderer_part(engine.part);
    if (python && part) {
        const std::vector<std::filesystem::path> folders = host_.renderer_folders();
        const auto complete = std::find_if(folders.begin(), folders.end(), [&](const auto& folder) { return has_part(folder, *python) && has_part(folder, *part); });
        if (complete != folders.end()) files.folder = *complete;
        for (const RendererPart* p : {python, part})
            if (!has_part(folders.front(), *p)) files.missing.push_back(*p);
    }
    return files_.emplace(&engine, std::move(files)).first->second;
}

void RendererStore::remove(const OfflineEngine& engine) {
    look_again();
    const std::filesystem::path folder = own_folder();
    std::filesystem::remove_all(folder / engine.part);
    const auto engines = offline_engines();
    if (std::none_of(engines.begin(), engines.end(), [&](const OfflineEngine& e) { return std::filesystem::exists(folder / e.part); })) std::filesystem::remove_all(folder / kPythonPart);
}

void RendererStore::start_download(const OfflineEngine& engine) { download_.emplace(host_, engine.name, own_folder(), files_of(engine).missing); }

void RendererStore::update_download() {
    if (!download_) return;
    try {
        if (download_->update()) stop_download();
    } catch (const std::exception&) {
        stop_download();
        throw;
    }
}

void RendererStore::stop_download() {
    download_.reset();
    look_again();
}

}  // namespace vxl
