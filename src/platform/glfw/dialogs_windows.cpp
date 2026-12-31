#define NOMINMAX
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>

#include "core/errors.hpp"
#include "core/paths.hpp"
#include "desktop.hpp"

namespace vxl::platform {
namespace {

template <typename T>
class ComPointer {
public:
    ComPointer() = default;
    ComPointer(const ComPointer&) = delete;
    ComPointer& operator=(const ComPointer&) = delete;
    ~ComPointer() {
        if (pointer_) pointer_->Release();
    }
    T** out() { return &pointer_; }
    T* operator->() const { return pointer_; }

private:
    T* pointer_ = nullptr;
};

struct ComSession {
    ComSession() {
        if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) throw FileError("cannot start the file dialog");
    }
    ComSession(const ComSession&) = delete;
    ComSession& operator=(const ComSession&) = delete;
    ~ComSession() { CoUninitialize(); }
};

std::optional<std::filesystem::path> run(const CLSID& kind, const FileType& type, std::span<const std::string> extensions, const std::string& suggested_name) {
    const ComSession session;
    ComPointer<IFileDialog> dialog;
    if (FAILED(CoCreateInstance(kind, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.out())))) throw FileError("cannot open the file dialog");
    const std::wstring label = from_utf8(type.label).wstring(), extension = from_utf8(type.extension).wstring();
    std::wstring pattern;
    for (const std::string& e : extensions) pattern += (pattern.empty() ? L"*." : L";*.") + from_utf8(e).wstring();
    const COMDLG_FILTERSPEC filter{label.c_str(), pattern.c_str()};
    dialog->SetFileTypes(1, &filter);
    dialog->SetDefaultExtension(extension.c_str());
    if (!suggested_name.empty()) dialog->SetFileName(from_utf8(suggested_name).wstring().c_str());
    if (FAILED(dialog->Show(GetActiveWindow()))) return std::nullopt;
    ComPointer<IShellItem> item;
    PWSTR text = nullptr;
    if (FAILED(dialog->GetResult(item.out())) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &text))) throw FileError("cannot read the chosen file name");
    const std::filesystem::path path(text);
    CoTaskMemFree(text);
    return path;
}

}  // namespace

std::optional<std::filesystem::path> show_open_dialog(const FileType& type) { return run(CLSID_FileOpenDialog, type, extensions_of(type), {}); }
std::optional<std::filesystem::path> show_save_dialog(const FileType& type, const std::string& suggested_name) { return run(CLSID_FileSaveDialog, type, {&type.extension, 1}, suggested_name); }

std::filesystem::path settings_folder() {
    PWSTR text = nullptr;
    const HRESULT result = SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &text);
    const std::filesystem::path folder = SUCCEEDED(result) ? std::filesystem::path(text) : std::filesystem::path();
    CoTaskMemFree(text);
    if (folder.empty()) throw FileError("cannot find the settings folder");
    return folder;
}

std::filesystem::path bundled_renderers() {
    std::wstring file(32768, L'\0');
    file.resize(GetModuleFileNameW(nullptr, file.data(), static_cast<DWORD>(file.size())));
    return std::filesystem::path(file).parent_path() / "renderers";
}

}  // namespace vxl::platform
