#include "host_memory.hpp"

#include <cstdlib>
#include <new>

#ifdef _WIN32
#include <io.h>
#else
#include <cerrno>
#include <unistd.h>
#endif

namespace neura::platform {

void exit_out_of_host_memory() noexcept {
    const char* next = host_memory_diagnostic.data();
    auto left = host_memory_diagnostic.size();
    while (left != 0) {
#ifdef _WIN32
        const auto written = ::_write(2, next, static_cast<unsigned>(left));
        if (written <= 0) break;
#else
        const auto written = ::write(2, next, left);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) break;
#endif
        next += written;
        left -= static_cast<std::size_t>(written);
    }
    std::_Exit(host_memory_exit_status);
}

namespace {

void on_failed_new() { exit_out_of_host_memory(); }

} // namespace

void end_process_when_host_memory_runs_out() noexcept { std::set_new_handler(&on_failed_new); }

} // namespace neura::platform
