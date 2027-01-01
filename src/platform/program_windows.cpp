#define NOMINMAX
#include <windows.h>

#include <array>
#include <atomic>
#include <filesystem>
#include <mutex>
#include <thread>
#include <utility>

#include "core/errors.hpp"
#include "core/paths.hpp"
#include "program.hpp"

namespace vxl::platform {
namespace {

class Handle {
public:
    Handle() = default;
    explicit Handle(HANDLE h) : handle_(h) {}
    Handle(Handle&& other) noexcept : handle_(std::exchange(other.handle_, nullptr)) {}
    Handle& operator=(Handle&& other) noexcept {
        std::swap(handle_, other.handle_);
        return *this;
    }
    ~Handle() {
        if (handle_) CloseHandle(handle_);
    }
    HANDLE get() const { return handle_; }
    HANDLE* out() { return &handle_; }

private:
    HANDLE handle_ = nullptr;
};

[[noreturn]] void fail(const std::string& program) { throw ProgramError("cannot start " + program + " (error " + std::to_string(GetLastError()) + ")"); }

std::filesystem::path place_of(const std::string& program) {
    const std::filesystem::path path = from_utf8(program);
    if (path.has_parent_path()) return path;
    std::array<wchar_t, MAX_PATH> system{};
    const UINT length = GetSystemDirectoryW(system.data(), static_cast<UINT>(system.size()));
    if (length == 0 || length >= system.size()) fail(program);
    return std::filesystem::path(system.data()) / path;
}

// The inverse of how Windows programs split their command line.
std::wstring quoted(const std::wstring& argument) {
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (const wchar_t c : argument) {
        if (c == L'"') out.append(slashes + 1, L'\\');
        slashes = c == L'\\' ? slashes + 1 : 0;
        out += c;
    }
    out.append(slashes, L'\\');
    return out + L"\"";
}

class WindowsProgram final : public Program {
public:
    WindowsProgram(const std::vector<std::string>& arguments, const std::filesystem::path& folder, std::function<void()> on_news) : on_news_(std::move(on_news)) {
        if (arguments.empty()) throw InvalidArgument("no program to start");
        const std::string& name = arguments.front();
        SECURITY_ATTRIBUTES inherited{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        Handle write_end;
        if (!CreatePipe(output_end_.out(), write_end.out(), &inherited, 0) || !SetHandleInformation(output_end_.get(), HANDLE_FLAG_INHERIT, 0)) fail(name);
        // Closing the job stops the program and what it started.
        job_ = Handle(CreateJobObjectW(nullptr, nullptr));
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!job_.get() || !SetInformationJobObject(job_.get(), JobObjectExtendedLimitInformation, &limits, sizeof limits)) fail(name);
        std::wstring line;
        for (const std::string& a : arguments) line += (line.empty() ? L"" : L" ") + quoted(from_utf8(a).wstring());
        STARTUPINFOW startup{};
        startup.cb = sizeof startup;
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdOutput = startup.hStdError = write_end.get();
        PROCESS_INFORMATION started{};
        if (!CreateProcessW(place_of(name).wstring().c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, folder.empty() ? nullptr : folder.wstring().c_str(), &startup, &started)) fail(name);
        process_ = Handle(started.hProcess);
        const Handle first_thread(started.hThread);
        AssignProcessToJobObject(job_.get(), process_.get());
        ResumeThread(first_thread.get());
        reader_ = std::thread([this] { follow(); });
    }
    WindowsProgram(const WindowsProgram&) = delete;
    WindowsProgram& operator=(const WindowsProgram&) = delete;
    ~WindowsProgram() override {
        stopping_ = true;
        job_ = Handle();
        reader_.join();
    }

    std::string take_output() override {
        const std::lock_guard lock(mutex_);
        return std::exchange(output_, {});
    }
    std::optional<int> exit_code() const override {
        const std::lock_guard lock(mutex_);
        return exit_code_;
    }

private:
    void follow() {
        std::array<char, 4096> chunk{};
        for (DWORD n = 0; ReadFile(output_end_.get(), chunk.data(), static_cast<DWORD>(chunk.size()), &n, nullptr) && n > 0;) {
            {
                const std::lock_guard lock(mutex_);
                output_.append(chunk.data(), n);
            }
            tell();
        }
        WaitForSingleObject(process_.get(), INFINITE);
        DWORD code = 0;
        GetExitCodeProcess(process_.get(), &code);
        {
            const std::lock_guard lock(mutex_);
            exit_code_ = static_cast<int>(code);
        }
        tell();
    }
    void tell() const {
        if (!stopping_ && on_news_) on_news_();
    }

    std::function<void()> on_news_;
    Handle output_end_, job_, process_;
    mutable std::mutex mutex_;
    std::string output_;
    std::optional<int> exit_code_;
    std::atomic<bool> stopping_ = false;
    std::thread reader_;
};

}  // namespace

std::unique_ptr<Program> start_program(const std::vector<std::string>& arguments, const std::filesystem::path& folder, std::function<void()> on_news) { return std::make_unique<WindowsProgram>(arguments, folder, std::move(on_news)); }

}  // namespace vxl::platform
