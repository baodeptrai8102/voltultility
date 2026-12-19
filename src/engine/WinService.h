#pragma once

#include "engine/WinRegistry.h"

#include <string>

namespace volt {

struct ServiceState {
    bool exists = false;
    DWORD startType = 0;
    bool running = false;
};

class WinService {
public:
    static ServiceState QueryState(const std::wstring& serviceName);

    static OpResult SetStartType(const std::string& actionId,
                                 const std::wstring& serviceName,
                                 DWORD targetStartType);

    static OpResult StopService(const std::string& actionId,
                                const std::wstring& serviceName,
                                DWORD waitMs = 2000);

    static OpResult SetAndStop(const std::string& actionId,
                               const std::wstring& serviceName,
                               DWORD targetStartType,
                               bool stopNow = true,
                               bool clearFailureActions = false);

    static OpResult ClearFailureActions(const std::string& actionId,
                                        const std::wstring& serviceName);

    static OpResult RestoreFailureActions(const std::string& actionId,
                                          const std::wstring& serviceName);

    static bool VerifyStartAndStopped(const std::wstring& serviceName,
                                      DWORD expectedStartType,
                                      bool mustBeStopped);

    static OpResult RestoreOriginal(const std::string& actionId,
                                    const std::wstring& serviceName);
};

} // namespace volt
