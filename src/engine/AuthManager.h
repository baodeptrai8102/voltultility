#pragma once

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace volt {

enum class AuthProvider : int {
    None    = 0,
    Local   = 1,
    Discord = 2,
    Google  = 3,
    Guest   = 4
};

struct AuthSession {
    bool loggedIn = false;
    std::wstring username;
    std::wstring displayName;
    std::string avatarUrl;
    std::wstring avatarPath;
    AuthProvider provider = AuthProvider::None;
    bool rememberMe = false;
    std::string sessionTokenHash; // 64-char lowercase SHA-256 hex (Schema v2)
    std::string loginAtIso;
};

struct AuthOpResult {
    bool ok = false;
    bool oauthUnconfigured = false; // true when auth_config.json URL is empty
    AuthSession session{};
    std::wstring errorMessage;
};

class AuthManager {
public:
    AuthManager();
    ~AuthManager();

    AuthManager(const AuthManager&) = delete;
    AuthManager& operator=(const AuthManager&) = delete;

    // Ensures config/auth_config.json template exists (atomic write if missing)
    static std::wstring EnsureAuthConfigFile();
    static std::wstring GetAuthConfigPath();
    static std::wstring GetAvatarsDir();
    static bool HasOAuthUrlConfigured(AuthProvider provider);

    // Password strength (0=empty, 1=weak, 2=medium, 3=strong)
    static int ComputePasswordStrength(const std::wstring& password) noexcept;
    static std::wstring ProviderDisplayName(AuthProvider p);

    // Attempts to restore config/auth_session.json (Schema v2, rememberMe==true, non-Guest, valid 64-hex token & existing local account)
    bool TryRestoreRememberedSession(AuthSession& outSession);
    bool TryRestoreSavedSession(AuthSession& outSession) { return TryRestoreRememberedSession(outSession); }
    bool TryRestoreSavedSession();
    bool HasValidRememberedSession();
    bool HasValidSavedSession() { return HasValidRememberedSession(); }

    // Local accounts (BCryptGenRandom 16-byte salt -> 32-char hex -> SHA-256(saltHex + ":" + passwordUtf8))
    // Stored atomically in config/local_accounts.json (ZERO plaintext passwords!)
    AuthOpResult RegisterLocalSync(const std::wstring& displayName,
                                   const std::wstring& usernameOrEmail,
                                   const std::wstring& password,
                                   bool rememberMe);
    AuthOpResult LoginLocalSync(const std::wstring& usernameOrEmail,
                                const std::wstring& password,
                                bool rememberMe);
    AuthOpResult ResetLocalPasswordSync(const std::wstring& usernameOrEmail,
                                        const std::wstring& newPassword);
    AuthOpResult UpdateLocalProfileSync(const std::wstring& newDisplayName,
                                        const std::wstring& newAvatarSrcPathOrEmpty,
                                        bool clearAvatar = false);
    AuthOpResult ChangeLocalPasswordSync(const std::wstring& currentPassword,
                                         const std::wstring& newPassword);
    AuthOpResult LoginGuestSync();
    bool DeleteLocalAccountSync(const std::wstring& usernameOrEmail);
    void SignOutSync(); // Deletes config/auth_session.json & clears current session
    void SignOut() { SignOutSync(); }

    // Loopback OAuth flow on Worker Thread (ShellExecuteW browser -> 127.0.0.1:<callbackPort> 90s timeout)
    // Returns oauthUnconfigured = true immediately if URL in config/auth_config.json is empty!
    void StartOAuthAsync(AuthProvider provider,
                         std::function<void(const AuthOpResult&)> onComplete);
    void CancelOAuth() noexcept;
    void JoinOAuth() noexcept;

    AuthSession GetCurrentSession() const;

private:
    mutable std::mutex sessionMutex_;
    AuthSession currentSession_{};

    std::mutex oauthLifecycleMutex_;
    std::atomic<bool> cancelOAuth_{false};
    std::thread oauthThread_;
};

} // namespace volt
