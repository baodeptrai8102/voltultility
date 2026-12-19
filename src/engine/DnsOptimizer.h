#pragma once

#include <string>
#include <vector>

namespace volt {

struct DnsServerEntry {
    std::string id;
    std::wstring name;
    std::wstring subtitle;
    std::wstring primaryIp;
    std::wstring secondaryIp;
    int pingMs = -1; // -1 = chưa đo / timeout
    bool isActive = false;
    bool isCustom = false;
};

struct ActiveNetAdapterInfo {
    std::wstring adapterGuid;
    std::wstring friendlyName;      // e.g. L"Wi-Fi" or L"Ethernet"
    std::wstring currentDnsSummary; // e.g. L"Tự động DHCP" or L"1.1.1.1, 1.0.0.1"
    std::wstring primaryDns;
    std::wstring secondaryDns;
    bool isDhcp = true;
    bool hasAdapter = false;
};

struct DnsOpResult {
    bool success = false;
    std::wstring message;
    ActiveNetAdapterInfo updatedAdapter;
};

class DnsOptimizer {
public:
    static void RequestCancel() noexcept;
    static void ResetCancel() noexcept;
    static bool IsCancelRequested() noexcept;

    static bool ValidateIpv4(const std::wstring& ipStr) noexcept;

    static std::vector<DnsServerEntry> GetDefaultProviders();
    static std::vector<DnsServerEntry> LoadCustomProviders();
    static bool SaveCustomProvidersAtomic(const std::vector<DnsServerEntry>& customList);
    static std::vector<DnsServerEntry> GetAllProviders();
    static std::vector<DnsServerEntry> GetProviders() { return GetAllProviders(); }

    static DnsOpResult AddCustomProvider(const std::wstring& name,
                                         const std::wstring& primaryIp,
                                         const std::wstring& secondaryIp,
                                         DnsServerEntry& outAdded);
    static bool RemoveCustomProvider(const std::string& id);

    static ActiveNetAdapterInfo QueryActiveAdapterSync();
    static std::vector<DnsServerEntry> BenchmarkAllDnsSync(const ActiveNetAdapterInfo& adapter);

    static DnsOpResult ApplyDnsSync(const std::wstring& friendlyName,
                                    const std::wstring& primaryIp,
                                    const std::wstring& secondaryIp);
    static DnsOpResult ApplyAndVerifyDnsSync(const std::wstring& friendlyName,
                                             const std::wstring& primaryIp,
                                             const std::wstring& secondaryIp) {
        return ApplyDnsSync(friendlyName, primaryIp, secondaryIp);
    }
    static DnsOpResult ResetDhcpDnsSync(const std::wstring& friendlyName);
};

} // namespace volt
