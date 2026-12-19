#pragma once

#include <string>
#include <vector>

namespace volt {

enum class RepairCategory : int {
    All = 0,
    Network = 1,
    SystemUi = 2,
    ServicesUpdate = 3,
    DevicesUtils = 4
};

struct RepairItemDef {
    std::string id;
    std::wstring title;
    std::wstring description;
    RepairCategory category = RepairCategory::All;
};

struct RepairResult {
    bool success = false;
    std::string id;
    std::wstring title;
    std::wstring detail;
};

class SystemRepairer {
public:
    static const std::vector<RepairItemDef>& GetCatalog();
    static const RepairItemDef* FindItem(const std::string& id) noexcept;

    // Executes a real Win32 / SCM / Registry / System tool repair synchronously.
    // MUST be called on a Worker Thread ONLY (never on the UI thread).
    static RepairResult RunRepairSync(const std::string& id);
};

} // namespace volt
