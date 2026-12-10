// =============================================================================
//  secrets.example.h - copy to include/secrets.h (git-ignored) and fill in
// -----------------------------------------------------------------------------
//  Home Assistant: Profile -> Security -> Long-lived access tokens -> Create.
//  Without include/secrets.h the firmware still builds; the HOME screen then
//  just says it has no configuration.
// =============================================================================
#pragma once

#define WD_WIFI_SSID "my-network"
#define WD_WIFI_PASS "my-password"

// Optional fallback network, tried when the first one fails.
// #define WD_WIFI_SSID2 "backup-network"
// #define WD_WIFI_PASS2 "backup-password"

// Base URL of Home Assistant, no trailing slash. http:// or https://
#define WD_HA_URL "http://homeassistant.local:8123"
#define WD_HA_TOKEN "eyJ...long-lived-access-token..."

// Entity toggled by the button (light.*, switch.*, ...) and its label.
#define WD_HA_ENTITY "light.basement"
#define WD_HA_LABEL "BASEMENT"

// Claude quota endpoint (Let's Encrypt certificate) and its token (QUOTA screen).
// #define WD_QUOTA_URL "https://example.com/v1/quota"
// #define WD_QUOTA_TOKEN "..."

// Only for https:// with a self-signed certificate: skip certificate checks.
// #define WD_HA_TLS_INSECURE 1
