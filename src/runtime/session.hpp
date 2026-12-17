// Owns a backend across repeated renders: a CPU function call or a Vulkan device + pipeline.
#pragma once

#include "runtime/render.hpp"

#include <memory>
#include <string>

namespace seedlab::runtime {

class Session {
public:
    Session(Backend backend, std::string shaderDir, bool validate = false);
    ~Session();
    Session(Session&&) noexcept;
    Session& operator=(Session&&) noexcept;
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    // readback=false skips the device-to-host copy on the GPU backend (timing only).
    [[nodiscard]] RenderOutcome render(const seed::Seed& seed, const RenderOptions& options, bool readback = true);

    [[nodiscard]] Backend backend() const;
    [[nodiscard]] const std::string& deviceName() const;
    [[nodiscard]] const std::string& apiVersion() const;
    [[nodiscard]] const std::string& driverInfo() const;
    [[nodiscard]] bool timestampSupported() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace seedlab::runtime
