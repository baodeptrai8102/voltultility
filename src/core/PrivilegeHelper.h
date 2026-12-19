#pragma once

namespace volt {

struct PrivilegeReport {
    bool isAdmin = false;
    int enabledCount = 0;
};

PrivilegeReport EnableStartupPrivileges() noexcept;
bool IsProcessElevated() noexcept;

} // namespace volt
