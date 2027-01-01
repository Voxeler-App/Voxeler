#define NOMINMAX
#include <windows.h>
#include <appmodel.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <shlobj.h>

#include <cwchar>
#include <iterator>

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

void create(ComPointer<IFileDialog>& dialog, const CLSID& kind) {
    if (FAILED(CoCreateInstance(kind, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.out())))) throw FileError("cannot open the file dialog");
}

std::optional<std::filesystem::path> answer_of(ComPointer<IFileDialog>& dialog) {
    if (FAILED(dialog->Show(GetActiveWindow()))) return std::nullopt;
    ComPointer<IShellItem> item;
    PWSTR text = nullptr;
    if (FAILED(dialog->GetResult(item.out())) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &text))) throw FileError("cannot read the chosen file name");
    const std::filesystem::path path(text);
    CoTaskMemFree(text);
    return path;
}

std::optional<std::filesystem::path> run(const CLSID& kind, const FileType& type, std::span<const std::string> extensions, const std::string& suggested_name) {
    const ComSession session;
    ComPointer<IFileDialog> dialog;
    create(dialog, kind);
    const std::wstring label = from_utf8(type.label).wstring(), extension = from_utf8(type.extension).wstring();
    std::wstring pattern;
    for (const std::string& e : extensions) pattern += (pattern.empty() ? L"*." : L";*.") + from_utf8(e).wstring();
    const COMDLG_FILTERSPEC filter{label.c_str(), pattern.c_str()};
    dialog->SetFileTypes(1, &filter);
    dialog->SetDefaultExtension(extension.c_str());
    if (!suggested_name.empty()) dialog->SetFileName(from_utf8(suggested_name).wstring().c_str());
    return answer_of(dialog);
}

std::filesystem::path known_folder(const KNOWNFOLDERID& id) {
    PWSTR text = nullptr;
    const HRESULT result = SHGetKnownFolderPath(id, 0, nullptr, &text);
    const std::filesystem::path folder = SUCCEEDED(result) ? std::filesystem::path(text) : std::filesystem::path();
    CoTaskMemFree(text);
    if (folder.empty()) throw FileError("cannot find the settings folder");
    return folder;
}

// Its folder changes with every version then, and only Windows may start programs in it.
bool from_store() {
    UINT32 length = 0;
    return GetCurrentPackageFullName(&length, nullptr) != APPMODEL_ERROR_NO_PACKAGE;
}

constexpr wchar_t kAdvice[] = L"\n\nUpdating the graphics driver often helps. It is on the website of NVIDIA, AMD or Intel, or of the maker of your computer.";

void show_problem(const wchar_t* text) { MessageBoxW(nullptr, text, L"Voxeler", MB_OK | MB_ICONERROR | MB_SETFOREGROUND); }

// Little can be relied on here, so this takes no memory from the heap.
LONG WINAPI tell_of_crash(EXCEPTION_POINTERS* crash) {
    SetUnhandledExceptionFilter(nullptr);
    static wchar_t file[1024], text[1024];
    HMODULE part = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(crash->ExceptionRecord->ExceptionAddress), &part);
    GetModuleFileNameW(part, file, static_cast<DWORD>(std::size(file)) - 1);
    const wchar_t* name = std::wcsrchr(file, L'\\');
    std::swprintf(text, std::size(text), L"Voxeler stopped because of a crash in %ls.%ls", name ? name + 1 : file, kAdvice);
    // On a thread of its own, since the message would otherwise make this one draw the window again.
    const HANDLE message = CreateThread(nullptr, 0, [](void* t) -> DWORD {
        show_problem(static_cast<const wchar_t*>(t));
        return 0;
    }, text, 0, nullptr);
    if (message) WaitForSingleObject(message, INFINITE);
    return EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace

std::optional<std::filesystem::path> show_open_dialog(const FileType& type) { return run(CLSID_FileOpenDialog, type, extensions_of(type), {}); }
std::optional<std::filesystem::path> show_save_dialog(const FileType& type, const std::string& suggested_name) { return run(CLSID_FileSaveDialog, type, {&type.extension, 1}, suggested_name); }

std::optional<std::filesystem::path> show_folder_dialog() {
    const ComSession session;
    ComPointer<IFileDialog> dialog;
    create(dialog, CLSID_FileOpenDialog);
    dialog->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    return answer_of(dialog);
}

void show_page(const std::string& address) {
    // Above 32 means that it worked.
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", from_utf8(address).wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32) throw FileError("cannot open " + address);
}

void show_failure(const std::string& text) { show_problem((from_utf8(text).wstring() + kAdvice).c_str()); }

std::vector<std::string> command_line() {
    int count = 0;
    wchar_t** arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!arguments) throw FileError("cannot read the command line");
    std::vector<std::string> out;
    for (int i = 0; i < count; ++i) out.push_back(to_utf8(arguments[i]));
    LocalFree(arguments);
    return out;
}

void report_crashes() { SetUnhandledExceptionFilter(tell_of_crash); }

std::filesystem::path settings_folder() { return known_folder(FOLDERID_RoamingAppData); }

std::filesystem::path program_folder() {
    std::wstring file(32768, L'\0');
    file.resize(GetModuleFileNameW(nullptr, file.data(), static_cast<DWORD>(file.size())));
    return std::filesystem::path(file).parent_path();
}
std::filesystem::path bundled_renderers() { return program_folder() / "renderers"; }

std::filesystem::path assistant_server() {
    const std::filesystem::path name = "voxeler_mcp.exe";
    const bool store = from_store();
    const std::filesystem::path server = (store ? known_folder(FOLDERID_LocalAppData) / "Microsoft" / "WindowsApps" : program_folder()) / name;
    // Other ways to look fail on the names that Windows gives to programs from the Store.
    if (GetFileAttributesW(server.c_str()) != INVALID_FILE_ATTRIBUTES) return server;
    throw FileError(store ? "assistants cannot start Voxeler. Turn on voxeler_mcp in the settings of Windows, under \"App execution aliases\"" : "the server for assistants is missing: " + to_utf8(server));
}

}  // namespace vxl::platform
