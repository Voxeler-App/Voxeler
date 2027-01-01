#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <mutex>
#include <thread>
#include <utility>

#include "core/errors.hpp"
#include "core/paths.hpp"
#include "program.hpp"

extern char** environ;

namespace vxl::platform {
namespace {

constexpr int kPatience = 20;  // milliseconds between looks at whether to stop

struct Pipe {
    int read_end = -1, write_end = -1;
};

Pipe private_pipe() {
    std::array<int, 2> ends{};
    if (pipe(ends.data()) != 0) throw ProgramError(std::string("cannot start a program: ") + std::strerror(errno));
    for (const int end : ends) fcntl(end, F_SETFD, FD_CLOEXEC);
    return {ends[0], ends[1]};
}

std::string reason_of(int error) {
#ifdef __APPLE__
    if (error == EBADARCH) return "it is made for another kind of processor";
#endif
    return std::strerror(error);
}

class PosixProgram final : public Program {
public:
    PosixProgram(std::vector<std::string> arguments, const std::filesystem::path& folder, std::function<void()> on_news) : on_news_(std::move(on_news)) {
        if (arguments.empty()) throw InvalidArgument("no program to start");
        const Pipe output = private_pipe();
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
        for (const int stream : {STDOUT_FILENO, STDERR_FILENO}) posix_spawn_file_actions_adddup2(&actions, output.write_end, stream);
        if (!folder.empty()) posix_spawn_file_actions_addchdir_np(&actions, folder.c_str());
        // A group of its own, so that stopping it reaches what it started.
        posix_spawnattr_t attributes;
        posix_spawnattr_init(&attributes);
        posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
        posix_spawnattr_setpgroup(&attributes, 0);
        std::vector<char*> argv;
        for (std::string& a : arguments) argv.push_back(a.data());
        argv.push_back(nullptr);
        const int failed = posix_spawn(&child_, argv[0], &actions, &attributes, argv.data(), environ);
        posix_spawnattr_destroy(&attributes);
        posix_spawn_file_actions_destroy(&actions);
        close(output.write_end);
        if (failed) {
            close(output.read_end);
            throw ProgramError("cannot start " + arguments.front() + ": " + reason_of(failed));
        }
        reader_ = std::thread([this, end = output.read_end] { follow(end); });
    }
    PosixProgram(const PosixProgram&) = delete;
    PosixProgram& operator=(const PosixProgram&) = delete;
    ~PosixProgram() override {
        stopping_ = true;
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
    void follow(int end) {
        std::array<char, 4096> chunk{};
        while (!stopping_) {
            pollfd news{end, POLLIN, 0};
            if (poll(&news, 1, kPatience) == 0) continue;
            const ssize_t n = read(end, chunk.data(), chunk.size());
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            {
                const std::lock_guard lock(mutex_);
                output_.append(chunk.data(), static_cast<size_t>(n));
            }
            tell();
        }
        close(end);
        while (!stopping_ && !has_ended(WNOHANG)) std::this_thread::sleep_for(std::chrono::milliseconds(kPatience));
        if (stopping_) {
            kill(-child_, SIGKILL);
            has_ended(0);
            // The first signal misses a program that is just being started. Until waitpid, the group's number cannot be reused.
            kill(-child_, SIGKILL);
        }
        int status = 0;
        while (waitpid(child_, &status, 0) < 0 && errno == EINTR) {}
        {
            const std::lock_guard lock(mutex_);
            // Shells count signals from 128 too.
            exit_code_ = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        }
        tell();
    }
    // Leaves the exit code to waitpid. Waits for the end unless told not to.
    bool has_ended(int wait) const {
        siginfo_t ended{};
        while (waitid(P_PID, static_cast<id_t>(child_), &ended, WEXITED | WNOWAIT | wait) < 0 && errno == EINTR) {}
        return ended.si_pid == child_;
    }
    void tell() const {
        if (!stopping_ && on_news_) on_news_();
    }

    std::function<void()> on_news_;
    pid_t child_ = 0;
    mutable std::mutex mutex_;
    std::string output_;
    std::optional<int> exit_code_;
    std::atomic<bool> stopping_ = false;
    std::thread reader_;
};

}  // namespace

std::unique_ptr<Program> start_program(const std::vector<std::string>& arguments, const std::filesystem::path& folder, std::function<void()> on_news) { return std::make_unique<PosixProgram>(arguments, folder, std::move(on_news)); }

}  // namespace vxl::platform
