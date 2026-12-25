// SPDX-License-Identifier: MIT
#include "core/CrashHandler.hpp"

#include "core/AppLog.hpp"

#include <array>
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include <execinfo.h>
#include <sys/prctl.h>
#include <unistd.h>

namespace fezbeky
{

namespace
{

// Only calls that are safe in a process that may have damaged its own memory.
class CrashNote
{
public:
    static inline const char* role = "";
    static inline bool dumpWanted = false;

    static void onSignal(int number)
    {
        if (!dumpWanted)
        {
            // Not set earlier, because it also hides the process from debuggers and portals.
            ::prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);
        }
        // Writing the note could hang if the crash happened inside the memory allocator.
        std::signal(SIGALRM, SIG_DFL);
        ::alarm(5);
        if (!busy_.test_and_set())
        {
            const int log = AppLog::descriptor();
            write(log >= 0 ? log : STDERR_FILENO, number);
            if (log >= 0 && ::isatty(STDERR_FILENO) == 1)
            {
                write(STDERR_FILENO, number);
            }
        }
        // Delivered when this returns, so the parent process still sees which signal it was.
        std::signal(number, SIG_DFL);
        ::raise(number);
    }

private:
    static void write(int fd, int number)
    {
        text(fd, "*** CRASH: ");
        text(fd, role);
        text(fd, "[");
        decimal(fd, ::getpid());
        text(fd, "], signal ");
        decimal(fd, number);
        text(fd, ", Unix time ");
        decimal(fd, static_cast<long>(::time(nullptr)));
        text(fd, "\n");
        std::array<void*, 64> frames{};
        const int count = ::backtrace(frames.data(), static_cast<int>(frames.size()));
        ::backtrace_symbols_fd(frames.data(), count, fd);
        text(fd, "*** END\n");
    }

    static void text(int fd, const char* value)
    {
        [[maybe_unused]] const ssize_t done = ::write(fd, value, std::strlen(value));
    }

    static void decimal(int fd, long value)
    {
        std::array<char, 24> digits{};
        std::size_t start = digits.size() - 1; // the last one stays zero
        do
        {
            digits[--start] = static_cast<char>('0' + value % 10);
            value /= 10;
        } while (value > 0 && start > 0);
        text(fd, digits.data() + start);
    }

    static inline std::atomic_flag busy_;
};

alignas(16) std::array<char, 64 * 1024> alternateStack;

} // namespace

void CrashHandler::install(const char* role)
{
    CrashNote::role = role;
    const char* dump = std::getenv("FEZBEKY_CORE_DUMP");
    CrashNote::dumpWanted = dump != nullptr && std::strcmp(dump, "1") == 0;

    // Without a log, the first call makes the object for it, which needs memory. Found on
    // 2026-12-25 with ThreadSanitizer: that was left to the crash itself.
    AppLog::descriptor();

    // The first call loads a library, which must not happen during a crash.
    std::array<void*, 1> frame{};
    ::backtrace(frame.data(), 1);

    // When the main thread runs out of stack, the handler needs another one.
    stack_t stack{};
    stack.ss_sp = alternateStack.data();
    stack.ss_size = alternateStack.size();
    ::sigaltstack(&stack, nullptr);

    struct sigaction action
    {
    };
    action.sa_handler = &CrashNote::onSignal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_ONSTACK;
    for (const int number : {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT})
    {
        ::sigaction(number, &action, nullptr);
    }
}

} // namespace fezbeky
