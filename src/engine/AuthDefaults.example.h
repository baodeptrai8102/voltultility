#pragma once
// Public template. To enable Google sign-in in your own build:
//   1. Copy this file to AuthDefaults.local.h (same folder, it is gitignored).
//   2. Put your own Google Desktop OAuth client id / secret in the copy.
// Without it, Google sign-in stays "not configured" (Discord / local accounts still work).
// You can also set googleClientId / googleClientSecret in config/auth_config.json at runtime.
namespace volt::auth_defaults {
inline constexpr const wchar_t* kGoogleClientId     = L"YOUR_GOOGLE_CLIENT_ID.apps.googleusercontent.com";
inline constexpr const wchar_t* kGoogleClientSecret = L"YOUR_GOOGLE_CLIENT_SECRET";
// Optional HTTPS endpoint (e.g., your Discord Webhook or Cloudflare Worker proxy).
// NEVER commit a real webhook or bot token to Git!
inline constexpr const wchar_t* kFeedbackEndpointUrl = L"";
} // namespace volt::auth_defaults
