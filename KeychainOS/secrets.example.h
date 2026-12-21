#pragma once

// Copy this file to secrets.h and fill in your own details.
// secrets.h is gitignored and will never be committed.

// Owner "If Found" Card
#define OWNER_LINE_1 "DESK BUDDY"
#define OWNER_LINE_2 "Owner: Your Name"
#define OWNER_LINE_3 "If found, please"
#define OWNER_LINE_4 "contact owner!"

// Spotify API Credentials (https://developer.spotify.com/dashboard)
#define SPOTIFY_CLIENT_ID     "YOUR_SPOTIFY_CLIENT_ID"
#define SPOTIFY_CLIENT_SECRET "YOUR_SPOTIFY_CLIENT_SECRET"
#define SPOTIFY_REFRESH_TOKEN "YOUR_SPOTIFY_REFRESH_TOKEN"

// 2.4 GHz Wi-Fi Networks
#define WIFI_SSID_1 "YOUR_WIFI_SSID"
#define WIFI_PASS_1 "YOUR_WIFI_PASSWORD"
#define WIFI_SSID_2 "YOUR_HOTSPOT_SSID"
#define WIFI_PASS_2 "YOUR_HOTSPOT_PASSWORD"

// 56x56 Owner QR Code placeholder (392 bytes)
static const unsigned char owner_qr_xbm[392] PROGMEM = { 0 };
