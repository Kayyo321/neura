// Windows qualification of the crypto host services (B7, RULINGS-21 Q4): secret memory
// (src/nvm/secret_services.cpp, W20) and the VM generation counter (src/nvm/providers.cpp).
//
// - neura.memory.lock.*: a buffer is created, written, read, compared and released; while it lives the
//   process's minimum working set is raised by its size, as VirtualLock needs, and lowered again after;
//   the 1 MiB budget, a recorded run and the error answers behave as on Linux.
// - neura.process.generation: a CI runner's counter cannot move, so the check is only that two calls agree.
//
// Windows only; elsewhere it exits 77 (skipped).

#include "nvm/providers.hpp"
#include "nvm/secret_services.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#include "platform/windows.hpp"
#endif

namespace {

#ifdef _WIN32
[[noreturn]] void fail(std::string_view message) {
    std::fprintf(stderr, "windows-secret-memory: %.*s\n", static_cast<int>(message.size()), message.data());
    std::exit(1);
}

void check(bool condition, std::string_view message) {
    if (!condition) fail(message);
}

using neura::nvm::HostRequest;
using neura::nvm::HostValue;

// As tests/backend/host_tests.cpp encodes them: an int32 in the low bits, bytes as text.
HostValue i32(std::int32_t value) { return HostValue{static_cast<std::uint32_t>(value), {}, {}}; }
HostValue bytes(std::string_view text) { return HostValue{0, std::string(text), {}}; }

SIZE_T minimum_working_set() {
    SIZE_T minimum = 0;
    SIZE_T maximum = 0;
    DWORD flags = 0;
    check(::GetProcessWorkingSetSizeEx(::GetCurrentProcess(), &minimum, &maximum, &flags) != 0,
          "GetProcessWorkingSetSizeEx failed");
    return minimum;
}
#endif

} // namespace

int main() {
#ifndef _WIN32
    std::puts("skipped: Windows only");
    return 77;
#else
    using namespace neura::nvm;
    SecretServices secrets(true);
    HostRegistry registry;
    secrets.register_all(registry);
    const auto call = [&](std::string_view name, std::vector<HostValue> arguments) {
        auto* service = registry.find(name, 1);
        check(service != nullptr, std::string("no service ") + std::string(name));
        return service->invoke(HostRequest{0, 0, std::move(arguments)});
    };
    const auto error_of = [](const HostCompletion& done) { return static_cast<std::uint32_t>(done.value.bits); };

    const auto before = minimum_working_set();
    const auto created = call("neura.memory.lock.create", {i32(32)});
    check(created.success, "create failed: VirtualAlloc, WerRegisterExcludedMemoryBlock or VirtualLock");
    const auto handle = created.value;
    check(minimum_working_set() > before, "the working set minimum did not grow for the locked buffer");
    check(call("neura.memory.lock.write", {handle, i32(0), bytes("correct horse battery staple")}).success, "write");
    const auto read = call("neura.memory.lock.read", {handle, i32(8), i32(5)});
    check(read.success && read.value.bytes == "horse", "read back");
    std::string whole = "correct horse battery staple";
    whole.append(4, '\0');
    check(call("neura.memory.lock.equal", {handle, bytes(whole)}).value.bits == 1, "equal");
    whole[0] = 'C';
    check(call("neura.memory.lock.equal", {handle, bytes(whole)}).value.bits == 0, "one byte differs");
    check(error_of(call("neura.memory.lock.write", {handle, i32(30), bytes("xyz")})) == host_error::invalid_input,
          "write past the end");
    check(error_of(call("neura.memory.lock.create", {i32(0)})) == host_error::invalid_input, "size 0");
    check(error_of(call("neura.memory.lock.create", {i32(65537)})) == host_error::invalid_input, "size past 64 KiB");
    check(call("neura.memory.lock.release", {handle}).success, "release");
    check(minimum_working_set() == before, "the working set minimum was not lowered again after release");
    check(error_of(call("neura.memory.lock.read", {handle, i32(0), i32(1)})) == host_error::invalid_input,
          "stale handle");

    // The 1 MiB budget, then release_all at the end of the run.
    std::size_t made = 0;
    for (; made < 40; ++made) {
        if (!call("neura.memory.lock.create", {i32(65536)}).success) break;
    }
    check(made == 16, "sixteen 64 KiB buffers fit the 1 MiB budget: " + std::to_string(made));
    check(error_of(call("neura.memory.lock.create", {i32(1)})) == host_error::too_large, "past the budget");
    secrets.release_all();
    check(secrets.live_buffers() == 0 && minimum_working_set() == before, "release_all freed and unlocked everything");
    secrets.set_recording(true);
    check(error_of(call("neura.memory.lock.create", {i32(16)})) == host_error::unsupported,
          "no buffer in a recorded run");

    // The generation counter: two calls agree (no VM restore happens on a runner).
    StringSink output, errors;
    StringSource input("");
    Capabilities capabilities;
    capabilities.entropy = true;
    StandardServices services(output, errors, input, capabilities);
    HostRegistry standard;
    services.register_all(standard);
    auto* generation = standard.find("neura.process.generation", 1);
    check(generation != nullptr, "no neura.process.generation");
    const auto first = generation->invoke(HostRequest{});
    const auto second = generation->invoke(HostRequest{});
    check(first.success && second.success && first.value.bits == second.value.bits,
          "the generation changed without a VM restore");
    std::puts("windows-secret-memory: ok");
    return 0;
#endif
}
