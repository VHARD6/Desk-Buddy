/*
 * ======================================================================================
 * Project: ESP32-C3 "Keychain Buddy OS" — Complete Desk & Pocket Edition
 * Microcontroller: ESP32-C3 SuperMini (HW-466B)
 * Hardware:
 *   - 1.3" I2C OLED (SH1106, 128x64) -> SDA=GPIO 6, SCL=GPIO 5 @ 400 kHz
 *   - TTP223 Capacitive Touch Sensor -> I/O=GPIO 4
 *   - Piezo Audio (Push-Pull 6.6V)  -> GPIO 7 & GPIO 8
 *
 * Reserved Pins for Future Hardware:
 *   - GPIO 3: MPU-6050 INT (shares I2C GPIO 5/6)
 *   - GPIO 1: Battery Voltage ADC Divider
 *   - GPIO 2/10: TP4056 CHRG status
 *
 * Navigation (Single TTP223 Touch Pad):
 *   - Default Home Screen: Buddy Face
 *       - Tap: Sparkle/Cat smile | Double-Tap: Cyber-Glitch | Hold (>400ms): Open Menu
 *   - Main Menu:
 *       - Tap: Next item | Hold (>400ms): Launch app
 *   - Games (Flappy Bird / Dino Jump):
 *       - Touch DOWN: Instant 0ms Flap / Jump! | Hold (>1.05s): Exit to Menu
 *   - All Other Apps:
 *       - Tap / Double-Tap: App actions | Hold (>1.05s): Exit to Menu
 * ======================================================================================
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiMulti.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Wire.h>
#include <U8g2lib.h>
#include <Preferences.h>
#include <time.h>
#include "carnation_xbm.h"
#include "study_loop_xbm.h"
#include "secrets.h"

// ======================================================================================
// 1. PIN ALLOCATIONS & OWNER INFO
// ======================================================================================
#define PIN_SDA      6
#define PIN_SCL      5
#define PIN_TOUCH    4
#define PIN_PIEZO_A  7
#define PIN_PIEZO_B  8

U8G2_SH1106_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE, PIN_SCL, PIN_SDA);

WiFiMulti wifiMulti;
Preferences prefs;

const char* CLIENT_ID     = SPOTIFY_CLIENT_ID;
const char* CLIENT_SECRET = SPOTIFY_CLIENT_SECRET;
const char* REFRESH_TOKEN = SPOTIFY_REFRESH_TOKEN;

#define IST_OFFSET_SEC 19800 // UTC + 5:30 (IST)

// ======================================================================================
// 2. AUDIO FEEDBACK (Push-Pull Piezo)
// ======================================================================================
bool g_soundEnabled = true;

void playTone(int freqHz, int durationMs) {
    if (!g_soundEnabled || freqHz <= 0 || durationMs <= 0) return;
    long halfPeriodUs = 1000000L / (freqHz * 2);
    long cycles = (long)freqHz * durationMs / 1000L;
    for (long i = 0; i < cycles; i++) {
        digitalWrite(PIN_PIEZO_A, HIGH);
        digitalWrite(PIN_PIEZO_B, LOW);
        delayMicroseconds(halfPeriodUs);
        digitalWrite(PIN_PIEZO_A, LOW);
        digitalWrite(PIN_PIEZO_B, HIGH);
        delayMicroseconds(halfPeriodUs);
    }
    digitalWrite(PIN_PIEZO_A, LOW);
    digitalWrite(PIN_PIEZO_B, LOW);
}

void soundTick()   { playTone(2800, 12); }
void soundSelect() { playTone(1900, 25); delay(10); playTone(2600, 35); }
void soundExit()   { playTone(2400, 25); delay(10); playTone(1600, 35); }
void soundJump()   { playTone(2000, 14); }
void soundHit()    { playTone(420, 90); }
void soundCoin()   { playTone(2200, 18); playTone(3000, 25); }
void soundAlarm()  {
    for (int i = 0; i < 3; i++) {
        playTone(2600, 70); delay(40); playTone(2600, 70); delay(120);
    }
}

// ======================================================================================
// 3. OPERATING SYSTEM STATE & MENU
// ======================================================================================
enum AppId {
    APP_MENU = 0,
    APP_BUDDY,
    APP_DESK,
    APP_SPOTIFY,
    APP_LYRICS,
    APP_CLOCK,
    APP_TIMER,
    APP_BREATHE,
    APP_DICE,
    APP_FLAPPY,
    APP_DINO,
    APP_INVADERS,
    APP_TALLY,
    APP_WEATHER,
    APP_GALLERY,
    APP_OWNER,
    APP_SETTINGS,
    APP_COUNT
};

AppId g_currentApp = APP_BUDDY;
int g_selectedMenuIndex = 1;

const char* MENU_NAMES[] = {
    "Menu",
    "Buddy Face",
    "Desk Mode",
    "Spotify",
    "Lyrics",
    "Clock & Date",
    "Focus Timer",
    "Box Breathe",
    "Dice & Coin",
    "Flappy Bird",
    "Dino Jump",
    "Space Invaders",
    "Tally Counter",
    "Weather",
    "Gallery",
    "Owner Card",
    "Settings"
};
const int TOTAL_MENU_ITEMS = 16;

// Persistent Settings
int g_brightnessLevel = 2; // 0=LOW(40), 1=MED(130), 2=MAX(255)
const uint8_t CONTRAST_VALUES[] = { 40, 130, 255 };
bool g_wifiEnabled = true;
bool g_use12Hour = false;
int g_autoDimSec = 0; // 0=OFF, 30=30s, 60=60s
const int AUTO_DIM_OPTS[] = { 0, 30, 60 };
int g_autoDimIdx = 0;

uint32_t g_lastActivityMs = 0;
uint32_t g_appEnterMs = 0;
bool g_screenSleeping = false;

void switchApp(int next) {
    g_currentApp = (AppId)next;
    g_appEnterMs = millis();
}

void wakeScreen() {
    g_lastActivityMs = millis();
    if (g_screenSleeping) {
        g_screenSleeping = false;
        u8g2.setPowerSave(0);
    }
}

void setWifiPower(bool enable) {
    g_wifiEnabled = enable;
    if (enable) {
        WiFi.mode(WIFI_STA);
        WiFi.setTxPower(WIFI_POWER_8_5dBm); // ESP32-C3 SuperMini ceramic antenna stability fix
        WiFi.setSleep(false); // Keep TLS handshakes fast and reliable
    } else {
        WiFi.disconnect(true);
        WiFi.mode(WIFI_OFF);
    }
}

// ======================================================================================
// 4. SPOTIFY STATE & BACKGROUND WORKER
// ======================================================================================
String g_accessToken = "";
unsigned long g_tokenExpiry = 0;

struct SpotifyState {
    char trackName[96] = "Spotify Ready";
    char artistName[64] = "Connecting...";
    uint32_t progressMs = 0;
    uint32_t durationMs = 0;
    uint32_t lastUpdateMs = 0;
    bool isPlaying = false;
    bool isConnected = false;
};

SpotifyState g_spotify;
portMUX_TYPE stateMutex = portMUX_INITIALIZER_UNLOCKED;

enum PlayerCommand { CMD_NONE, CMD_PLAY, CMD_PAUSE, CMD_NEXT };
volatile PlayerCommand g_pendingCommand = CMD_NONE;
TaskHandle_t g_spotifyTaskHandle = NULL;

char g_toastMessage[32] = "";
uint32_t g_toastExpireMs = 0;

void showToast(const char* msg, uint32_t durationMs = 1000) {
    strncpy(g_toastMessage, msg, sizeof(g_toastMessage) - 1);
    g_toastExpireMs = millis() + durationMs;
}

bool refreshAccessToken() {
    if (!g_wifiEnabled || WiFi.status() != WL_CONNECTED) return false;
    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(6000);
    HTTPClient https;
    https.setTimeout(6000);
    if (!https.begin(client, "https://accounts.spotify.com/api/token")) return false;
    https.addHeader("Content-Type", "application/x-www-form-urlencoded");
    String body = "grant_type=refresh_token&refresh_token=" + String(REFRESH_TOKEN) +
                  "&client_id=" + String(CLIENT_ID) + "&client_secret=" + String(CLIENT_SECRET);
    int httpCode = https.POST(body);
    Serial.printf("[Spotify] Token HTTP %d\n", httpCode);
    if (httpCode == 200) {
        JsonDocument doc;
        if (!deserializeJson(doc, https.getString())) {
            g_accessToken = doc["access_token"].as<String>();
            int exp = doc["expires_in"] | 3600;
            g_tokenExpiry = millis() + ((exp - 120) * 1000UL);
            https.end();
            return true;
        }
    } else {
        portENTER_CRITICAL(&stateMutex);
        snprintf(g_spotify.artistName, sizeof(g_spotify.artistName), "Auth err: %d", httpCode);
        portEXIT_CRITICAL(&stateMutex);
    }
    https.end();
    return false;
}

void fetchCurrentlyPlaying() {
    if (!g_wifiEnabled || WiFi.status() != WL_CONNECTED || g_accessToken.length() == 0) return;
    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(6000);
    HTTPClient https;
    https.setTimeout(6000);
    if (!https.begin(client, "https://api.spotify.com/v1/me/player/currently-playing")) return;
    https.addHeader("Authorization", "Bearer " + g_accessToken);
    uint32_t reqStartMs = millis();
    int httpCode = https.GET();
    Serial.printf("[Spotify] Poll HTTP %d\n", httpCode);
    if (httpCode == 200) {
        JsonDocument doc;
        if (!deserializeJson(doc, https.getString())) {
            uint32_t rttHalf = (millis() - reqStartMs) / 2;
            uint32_t newProg = doc["progress_ms"] | 0;
            bool newPlaying  = doc["is_playing"] | false;
            uint32_t newDur  = doc["item"]["duration_ms"] | 0;
            const char* name   = doc["item"]["name"] | "Unknown Track";
            const char* artist = doc["item"]["artists"][0]["name"] | "Unknown Artist";

            portENTER_CRITICAL(&stateMutex);
            g_spotify.isPlaying    = newPlaying;
            g_spotify.progressMs   = newProg;
            g_spotify.durationMs   = newDur;
            g_spotify.lastUpdateMs = millis() - rttHalf;
            strncpy(g_spotify.trackName, name, sizeof(g_spotify.trackName) - 1);
            strncpy(g_spotify.artistName, artist, sizeof(g_spotify.artistName) - 1);
            portEXIT_CRITICAL(&stateMutex);
        }
    } else if (httpCode == 204) {
        portENTER_CRITICAL(&stateMutex);
        g_spotify.isPlaying = false;
        strncpy(g_spotify.trackName, "Spotify Idle", sizeof(g_spotify.trackName) - 1);
        strncpy(g_spotify.artistName, "Play a song on app", sizeof(g_spotify.artistName) - 1);
        g_spotify.progressMs = 0;
        g_spotify.durationMs = 0;
        portEXIT_CRITICAL(&stateMutex);
    } else if (httpCode == 401) {
        g_tokenExpiry = 0;
    } else if (httpCode < 0 || httpCode >= 400) {
        portENTER_CRITICAL(&stateMutex);
        snprintf(g_spotify.artistName, sizeof(g_spotify.artistName), "Poll err: %d", httpCode);
        portEXIT_CRITICAL(&stateMutex);
    }
    https.end();
}

void sendPlayerControl(int cmd) {
    if (!g_wifiEnabled || WiFi.status() != WL_CONNECTED || g_accessToken.length() == 0) return;
    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(6000);
    HTTPClient https;
    https.setTimeout(6000);

    String url = "https://api.spotify.com/v1/me/player/";
    String method = "POST";
    if (cmd == CMD_PLAY) {
        method = "PUT";
        url += "play";
    } else if (cmd == CMD_PAUSE) {
        method = "PUT";
        url += "pause";
    } else if (cmd == CMD_NEXT) {
        url += "next";
    }

    if (!https.begin(client, url)) return;
    https.addHeader("Authorization", "Bearer " + g_accessToken);
    https.addHeader("Content-Length", "0");
    int httpCode = (method == "PUT")
        ? https.sendRequest("PUT", (uint8_t*)NULL, 0)
        : https.POST((uint8_t*)NULL, 0);
    Serial.printf("[Spotify] Cmd %s -> HTTP %d\n", url.c_str(), httpCode);
    if (httpCode == 401) g_tokenExpiry = 0;
    https.end();
}

// ======================================================================================
// 4b. WEATHER STATE, IP GEOLOCATION & FETCH (ip-api + Open-Meteo, free, no API key)
// ======================================================================================
// WMO weather interpretation code -> short description (max 13 chars for OLED fit)
static const char* weatherCodeToStr(int wc) {
    if (wc == 0)             return "Clear Sky";
    if (wc <= 2)             return "Partly Cloudy";
    if (wc == 3)             return "Overcast";
    if (wc <= 49)            return "Foggy";
    if (wc <= 59)            return "Drizzle";
    if (wc <= 69)            return "Rain";
    if (wc <= 79)            return "Snow";
    if (wc <= 84)            return "Showers";
    if (wc <= 99)            return "Thunderstorm";
    return "Unknown";
}

struct WeatherState {
    float tempC          = 0;
    float feelsLikeC     = 0;
    float windKph        = 0;
    int   humidity       = 0;
    int   wmoCode        = 0;
    bool  isDay          = true;
    bool  fetched        = false;
    bool  locFetched     = false;
    double lat           = 18.5204;
    double lon           = 73.8567;
    char  locName[20]    = "Pune";
    char  lastSsid[33]   = "";
    uint32_t lastFetchMs = 0;
};
WeatherState g_weather;

void fetchLocation() {
    if (!g_wifiEnabled || WiFi.status() != WL_CONNECTED) return;
    HTTPClient http;
    http.setTimeout(6000);
    if (!http.begin("http://ip-api.com/json/?fields=status,lat,lon,city,district")) return;
    int code = http.GET();
    if (code == 200) {
        JsonDocument doc;
        if (!deserializeJson(doc, http.getString())) {
            if (strcmp(doc["status"] | "", "success") == 0) {
                const char* dist = doc["district"] | "";
                const char* city = doc["city"]     | "Local";
                const char* best = (strlen(dist) > 0) ? dist : city;
                double newLat = doc["lat"] | 18.5204;
                double newLon = doc["lon"] | 73.8567;
                char locBuf[20];
                strncpy(locBuf, best, 15);
                locBuf[15] = '\0';
                char ssidBuf[33];
                strncpy(ssidBuf, WiFi.SSID().c_str(), sizeof(ssidBuf) - 1);
                ssidBuf[sizeof(ssidBuf) - 1] = '\0';

                portENTER_CRITICAL(&stateMutex);
                g_weather.lat = newLat;
                g_weather.lon = newLon;
                strcpy(g_weather.locName, locBuf);
                g_weather.locFetched = true;
                strcpy(g_weather.lastSsid, ssidBuf);
                portEXIT_CRITICAL(&stateMutex);
            }
        }
    }
    http.end();
}

void fetchWeather() {
    if (!g_wifiEnabled || WiFi.status() != WL_CONNECTED) return;

    // Re-geolocate if never fetched or if we switched Wi-Fi/hotspot (e.g. moved locations)
    String curSsid = WiFi.SSID();
    if (!g_weather.locFetched || strcmp(g_weather.lastSsid, curSsid.c_str()) != 0) {
        fetchLocation();
    }

    char url[220];
    snprintf(url, sizeof(url),
        "http://api.open-meteo.com/v1/forecast"
        "?latitude=%.4f&longitude=%.4f"
        "&current=temperature_2m,apparent_temperature,relative_humidity_2m,is_day,wind_speed_10m,weather_code"
        "&timezone=auto&forecast_days=1",
        g_weather.lat, g_weather.lon);

    HTTPClient http;
    http.setTimeout(8000);
    if (!http.begin(url)) return;
    int code = http.GET();
    Serial.printf("[Weather] HTTP %d\n", code);
    if (code == 200) {
        JsonDocument doc;
        if (!deserializeJson(doc, http.getString())) {
            auto cur = doc["current"];
            float tC   = cur["temperature_2m"]       | 0.0f;
            float flC  = cur["apparent_temperature"] | 0.0f;
            int   hum  = cur["relative_humidity_2m"] | 0;
            bool  day  = (cur["is_day"] | 1) == 1;
            float wKph = cur["wind_speed_10m"]       | 0.0f;
            int   wmo  = cur["weather_code"]         | 0;

            portENTER_CRITICAL(&stateMutex);
            g_weather.tempC       = tC;
            g_weather.feelsLikeC  = flC;
            g_weather.humidity    = hum;
            g_weather.isDay       = day;
            g_weather.windKph     = wKph;
            g_weather.wmoCode     = wmo;
            g_weather.fetched     = true;
            g_weather.lastFetchMs = millis();
            portEXIT_CRITICAL(&stateMutex);
        }
    }
    http.end();
}

// ======================================================================================
// 4c. LIVE SYNCED LYRICS (LRCLIB.net, free, no API key)
// ======================================================================================
#define MAX_LYRIC_LINES 120

struct LyricLine {
    uint32_t ms;
    char text[96];
};

LyricLine g_lyrics[MAX_LYRIC_LINES];
int  g_lyricCount = 0;
bool g_lyricsLoading = false;
char g_lyricsStatus[32] = "Waiting for song";
char g_lyricsTrackKey[164] = "";

String urlEncode(const char* str) {
    String out = "";
    char hex[4];
    for (size_t i = 0; str[i] != '\0'; i++) {
        uint8_t c = (uint8_t)str[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += (char)c;
        } else if (c == ' ') {
            out += "%20";
        } else {
            snprintf(hex, sizeof(hex), "%%%02X", c);
            out += hex;
        }
    }
    return out;
}

// Normalize UTF-8 smart quotes, dashes, ellipses, accents & strip inline <mm:ss> tags
void sanitizeAscii(const char* src, char* dst, size_t maxLen) {
    size_t j = 0;
    for (size_t i = 0; src[i] != '\0' && j + 1 < maxLen; ) {
        uint8_t b = (uint8_t)src[i];
        if (b == '<') {
            // Skip enhanced LRC inline word-timestamps like <01:23.45>
            const char* closeTag = strchr(src + i, '>');
            if (closeTag && (closeTag - (src + i)) <= 12) {
                i = (size_t)(closeTag - src) + 1;
                continue;
            }
        }
        if (b >= 32 && b <= 126) {
            if (b == ' ' && (j == 0 || dst[j - 1] == ' ')) { i++; continue; }
            dst[j++] = (char)b;
            i++;
        } else if (b == 0xE2 && (uint8_t)src[i + 1] == 0x80) {
            uint8_t b3 = (uint8_t)src[i + 2];
            if (b3 == 0x98 || b3 == 0x99) { dst[j++] = '\''; }
            else if (b3 == 0x9C || b3 == 0x9D) { dst[j++] = '"'; }
            else if (b3 == 0x93 || b3 == 0x94) { dst[j++] = '-'; }
            else if (b3 == 0xA6 && j + 3 < maxLen) { dst[j++] = '.'; dst[j++] = '.'; dst[j++] = '.'; }
            i += 3;
        } else if (b == 0xC3 && src[i + 1] != '\0') {
            uint8_t b2 = (uint8_t)src[i + 1];
            char rep = 0;
            if (b2 >= 0xA0 && b2 <= 0xA5) rep = 'a';
            else if (b2 >= 0x80 && b2 <= 0x85) rep = 'A';
            else if (b2 >= 0xA8 && b2 <= 0xAB) rep = 'e';
            else if (b2 >= 0x88 && b2 <= 0x8B) rep = 'E';
            else if (b2 >= 0xAC && b2 <= 0xAF) rep = 'i';
            else if (b2 >= 0x8C && b2 <= 0x8F) rep = 'I';
            else if (b2 >= 0xB2 && b2 <= 0xB6) rep = 'o';
            else if (b2 >= 0x92 && b2 <= 0x96) rep = 'O';
            else if (b2 >= 0xB9 && b2 <= 0xBC) rep = 'u';
            else if (b2 >= 0x99 && b2 <= 0x9C) rep = 'U';
            else if (b2 == 0xB1) rep = 'n';
            else if (b2 == 0x91) rep = 'N';
            else if (b2 == 0xA7) rep = 'c';
            else if (b2 == 0x87) rep = 'C';
            if (rep) dst[j++] = rep;
            i += 2;
        } else if ((b & 0xE0) == 0xC0 && src[i + 1] != '\0') {
            i += 2;
        } else if ((b & 0xF0) == 0xE0 && src[i + 1] != '\0' && src[i + 2] != '\0') {
            i += 3;
        } else if ((b & 0xF8) == 0xF0 && src[i + 1] != '\0' && src[i + 2] != '\0' && src[i + 3] != '\0') {
            i += 4;
        } else {
            i++;
        }
    }
    while (j > 0 && dst[j - 1] == ' ') j--;
    dst[j] = '\0';
}

void parseLrcText(const char* lrc) {
    portENTER_CRITICAL(&stateMutex);
    g_lyricCount = 0;
    portEXIT_CRITICAL(&stateMutex);

    int count = 0;
    const char* p = lrc;
    while (*p != '\0' && count < MAX_LYRIC_LINES) {
        const char* eol = strchr(p, '\n');
        size_t lineLen = eol ? (size_t)(eol - p) : strlen(p);

        if (lineLen > 5 && p[0] == '[') {
            const char* closeBr = (const char*)memchr(p, ']', lineLen);
            if (closeBr && isdigit((uint8_t)p[1])) {
                int mins = 0, secs = 0, frac = 0;
                const char* colon = (const char*)memchr(p + 1, ':', closeBr - p - 1);
                if (colon) {
                    mins = atoi(p + 1);
                    secs = atoi(colon + 1);
                    const char* dot = (const char*)memchr(colon + 1, '.', closeBr - colon - 1);
                    if (dot) {
                        int d1 = isdigit((uint8_t)dot[1]) ? (dot[1] - '0') : 0;
                        int d2 = isdigit((uint8_t)dot[2]) ? (dot[2] - '0') : 0;
                        frac = d1 * 100 + d2 * 10;
                    }
                    uint32_t ts = (uint32_t)mins * 60000UL + (uint32_t)secs * 1000UL + (uint32_t)frac;

                    char rawTxt[160];
                    size_t txtLen = lineLen - (size_t)(closeBr + 1 - p);
                    if (txtLen >= sizeof(rawTxt)) txtLen = sizeof(rawTxt) - 1;
                    memcpy(rawTxt, closeBr + 1, txtLen);
                    rawTxt[txtLen] = '\0';
                    if (txtLen > 0 && rawTxt[txtLen - 1] == '\r') rawTxt[txtLen - 1] = '\0';

                    g_lyrics[count].ms = ts;
                    sanitizeAscii(rawTxt, g_lyrics[count].text, sizeof(g_lyrics[count].text));
                    if (strlen(g_lyrics[count].text) == 0) {
                        strcpy(g_lyrics[count].text, "~ ~ ~");
                    }
                    count++;
                }
            }
        }
        if (!eol) break;
        p = eol + 1;
    }

    portENTER_CRITICAL(&stateMutex);
    g_lyricCount = count;
    if (count == 0) strcpy(g_lyricsStatus, "No synced lyrics");
    portEXIT_CRITICAL(&stateMutex);
}

// Strip Spotify suffixes like "(Remastered 2023)", "(feat. ...)", or "- Radio Edit"
void cleanTrackName(const char* src, char* dst, size_t maxLen) {
    size_t j = 0;
    for (size_t i = 0; src[i] != '\0' && j + 1 < maxLen; i++) {
        if (src[i] == '(' || src[i] == '[') break;
        if (src[i] == ' ' && src[i + 1] == '-' && src[i + 2] == ' ') break;
        dst[j++] = src[i];
    }
    while (j > 0 && dst[j - 1] == ' ') j--;
    dst[j] = '\0';
    if (j == 0) {
        strncpy(dst, src, maxLen - 1);
        dst[maxLen - 1] = '\0';
    }
}

void fetchLyricsForCurrentTrack() {
    if (!g_wifiEnabled || WiFi.status() != WL_CONNECTED) return;

    char track[96], artist[64];
    uint32_t durMs = 0;
    portENTER_CRITICAL(&stateMutex);
    strncpy(track, g_spotify.trackName, sizeof(track));
    strncpy(artist, g_spotify.artistName, sizeof(artist));
    durMs = g_spotify.durationMs;
    portEXIT_CRITICAL(&stateMutex);

    if (durMs == 0 || strcmp(track, "Spotify Idle") == 0 || strcmp(track, "Skipping...") == 0) {
        portENTER_CRITICAL(&stateMutex);
        g_lyricCount = 0;
        strcpy(g_lyricsStatus, "Play a song");
        portEXIT_CRITICAL(&stateMutex);
        return;
    }

    char cleanTrack[96];
    cleanTrackName(track, cleanTrack, sizeof(cleanTrack));

    portENTER_CRITICAL(&stateMutex);
    g_lyricsLoading = true;
    g_lyricCount = 0;
    strcpy(g_lyricsStatus, "Loading lyrics...");
    portEXIT_CRITICAL(&stateMutex);

    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(6000);
    HTTPClient https;
    https.setTimeout(6000);

    int targetSec = (int)(durMs / 1000);
    String url = "https://lrclib.net/api/get?track_name=" + urlEncode(cleanTrack) +
                 "&artist_name=" + urlEncode(artist) +
                 "&duration=" + String(targetSec);

    bool ok = false;
    bool gotDefinitiveResponse = false;
    if (https.begin(client, url)) {
        https.addHeader("User-Agent", "KeychainBuddyOS/1.0");
        int code = https.GET();
        Serial.printf("[Lyrics] /api/get HTTP %d (%s)\n", code, cleanTrack);
        if (code == 200 || code == 404) gotDefinitiveResponse = true;
        if (code == 200) {
            JsonDocument doc;
            if (!deserializeJson(doc, https.getString())) {
                const char* synced = doc["syncedLyrics"] | "";
                if (strlen(synced) > 0) {
                    parseLrcText(synced);
                    ok = true;
                }
            }
        }
        https.end();
    }

    // Fallback to /api/search picking the closest duration match
    if (!ok) {
        String sUrl = "https://lrclib.net/api/search?track_name=" + urlEncode(cleanTrack) +
                      "&artist_name=" + urlEncode(artist);
        if (https.begin(client, sUrl)) {
            https.addHeader("User-Agent", "KeychainBuddyOS/1.0");
            int code = https.GET();
            Serial.printf("[Lyrics] /api/search HTTP %d\n", code);
            if (code == 200 || code == 404) gotDefinitiveResponse = true;
            if (code == 200) {
                JsonDocument doc;
                if (!deserializeJson(doc, https.getString()) && doc.is<JsonArray>()) {
                    const char* bestSynced = nullptr;
                    int bestDiff = 999999;
                    for (JsonObject item : doc.as<JsonArray>()) {
                        const char* synced = item["syncedLyrics"] | "";
                        if (strlen(synced) == 0) continue;
                        int itemDur = item["duration"] | 0;
                        int diff = abs(itemDur - targetSec);
                        if (diff < bestDiff) {
                            bestDiff = diff;
                            bestSynced = synced;
                        }
                    }
                    if (bestSynced) {
                        parseLrcText(bestSynced);
                        ok = true;
                    }
                }
            }
            https.end();
        }
    }

    portENTER_CRITICAL(&stateMutex);
    g_lyricsLoading = false;
    if (gotDefinitiveResponse) {
        snprintf(g_lyricsTrackKey, sizeof(g_lyricsTrackKey), "%s|%s", track, artist);
    }
    if (!ok && g_lyricCount == 0) {
        strcpy(g_lyricsStatus, gotDefinitiveResponse ? "No synced lyrics" : "Retry soon...");
    }
    portEXIT_CRITICAL(&stateMutex);
}

void spotifyBackgroundTask(void* parameter) {
    bool initialFetchDone = false;

    while (true) {
        if (!g_wifiEnabled) {
            portENTER_CRITICAL(&stateMutex);
            g_spotify.isConnected = false;
            portEXIT_CRITICAL(&stateMutex);
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1500));
            continue;
        }

        if (WiFi.status() != WL_CONNECTED) {
            Serial.println("[WiFi] Connecting via WiFiMulti...");
            uint8_t res = wifiMulti.run(8000);
            if (res != WL_CONNECTED) {
                Serial.printf("[WiFi] Not connected (status=%d)\n", WiFi.status());
                portENTER_CRITICAL(&stateMutex);
                g_spotify.isConnected = false;
                portEXIT_CRITICAL(&stateMutex);
                vTaskDelay(pdMS_TO_TICKS(3000));
                continue;
            }
            Serial.printf("[WiFi] Connected to %s (IP=%s, RSSI=%d)\n",
                          WiFi.SSID().c_str(),
                          WiFi.localIP().toString().c_str(),
                          WiFi.RSSI());
        }

        portENTER_CRITICAL(&stateMutex);
        g_spotify.isConnected = true;
        portEXIT_CRITICAL(&stateMutex);

        static bool ntpStarted = false;
        if (!ntpStarted) {
            ntpStarted = true;
            configTime(IST_OFFSET_SEC, 0, "pool.ntp.org", "time.nist.gov");
            Serial.println("[NTP] Started");
        }

        if (g_accessToken.length() == 0 || millis() >= g_tokenExpiry) {
            Serial.println("[Spotify] Refreshing token...");
            refreshAccessToken();
        }

        if (g_pendingCommand != CMD_NONE) {
            PlayerCommand cmd = g_pendingCommand;
            g_pendingCommand = CMD_NONE;
            sendPlayerControl((int)cmd);
            vTaskDelay(pdMS_TO_TICKS(350));
            fetchCurrentlyPlaying();
        } else if (!initialFetchDone || g_currentApp == APP_SPOTIFY || g_currentApp == APP_DESK || g_currentApp == APP_LYRICS) {
            fetchCurrentlyPlaying();
            initialFetchDone = true;
        }

        // Pre-fetch synced lyrics whenever song changes in Lyrics, Spotify, or Desk Mode
        if (g_currentApp == APP_LYRICS || g_currentApp == APP_SPOTIFY || g_currentApp == APP_DESK) {
            char curKey[164];
            portENTER_CRITICAL(&stateMutex);
            snprintf(curKey, sizeof(curKey), "%s|%s", g_spotify.trackName, g_spotify.artistName);
            bool needLyrics = (g_spotify.durationMs > 0) && (strcmp(curKey, g_lyricsTrackKey) != 0);
            portEXIT_CRITICAL(&stateMutex);
            if (needLyrics) {
                fetchLyricsForCurrentTrack();
            }
        }

        // Fetch weather on first connect, on manual refresh, or every 10 minutes
        bool weatherDue = !g_weather.fetched || (millis() - g_weather.lastFetchMs > 600000UL);
        if (weatherDue && g_wifiEnabled && WiFi.status() == WL_CONNECTED) {
            fetchWeather();
        }

        // Poll faster (900ms) in Lyrics mode so manual seeks/skips snap back quickly
        uint32_t waitMs = (g_currentApp == APP_LYRICS) ? 900 : 2500;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(waitMs));
    }
}

// ======================================================================================
// 5. TOUCH INPUT VARIABLES
// ======================================================================================
#define TAP_WINDOW_MS     200
#define HOLD_ENTER_MS     400
#define GLOBAL_EXIT_MS    1050
#define DEBOUNCE_MS       30

uint32_t g_touchDownMs = 0;
uint32_t g_touchUpMs = 0;
bool g_touchHeld = false;
int g_tapCount = 0;
bool g_exitTriggered = false;
float g_holdExitProgress = 0.0f;

// ======================================================================================
// 6. MAIN MENU & CUSTOM PIXEL ICONS
// ======================================================================================
void drawMenuIcon(int appIdx, int x, int y, uint8_t color) {
    u8g2.setDrawColor(color);
    switch (appIdx) {
        case APP_BUDDY:
            u8g2.drawBox(x, y - 5, 3, 5);
            u8g2.drawBox(x + 5, y - 5, 3, 5);
            break;
        case APP_DESK:
            u8g2.drawRFrame(x, y - 7, 8, 6, 1);
            u8g2.drawHLine(x + 2, y, 4);
            break;
        case APP_SPOTIFY:
            u8g2.drawDisc(x + 2, y - 1, 2);
            u8g2.drawVLine(x + 4, y - 7, 6);
            u8g2.drawHLine(x + 4, y - 7, 3);
            break;
        case APP_LYRICS:
            u8g2.drawHLine(x, y - 6, 6);
            u8g2.drawBox(x, y - 4, 8, 2);
            u8g2.drawHLine(x, y - 1, 5);
            break;
        case APP_CLOCK:
            u8g2.drawCircle(x + 4, y - 4, 4);
            u8g2.drawVLine(x + 4, y - 6, 3);
            u8g2.drawHLine(x + 4, y - 4, 2);
            break;
        case APP_TIMER:
            u8g2.drawCircle(x + 4, y - 3, 3);
            u8g2.drawHLine(x + 3, y - 7, 3);
            u8g2.drawVLine(x + 4, y - 5, 2);
            break;
        case APP_BREATHE:
            u8g2.drawCircle(x + 4, y - 4, 4);
            u8g2.drawDisc(x + 4, y - 4, 1);
            break;
        case APP_DICE:
            u8g2.drawRFrame(x, y - 7, 8, 7, 1);
            u8g2.drawPixel(x + 2, y - 5);
            u8g2.drawPixel(x + 5, y - 2);
            break;
        case APP_FLAPPY:
            u8g2.drawRBox(x, y - 6, 7, 5, 1);
            u8g2.drawPixel(x + 8, y - 4);
            break;
        case APP_DINO:
            u8g2.drawBox(x + 3, y - 7, 4, 3);
            u8g2.drawBox(x + 1, y - 4, 5, 4);
            break;
        case APP_OWNER:
            u8g2.drawRFrame(x, y - 7, 8, 6, 1);
            u8g2.drawHLine(x + 2, y - 5, 4);
            u8g2.drawHLine(x + 2, y - 3, 3);
            break;
        case APP_SETTINGS:
            u8g2.drawHLine(x, y - 6, 8);
            u8g2.drawBox(x + 2, y - 7, 2, 3);
            u8g2.drawHLine(x, y - 2, 8);
            u8g2.drawBox(x + 5, y - 3, 2, 3);
            break;
        case APP_INVADERS:
            // Mini alien head (classic 2-row invader silhouette)
            u8g2.drawBox(x + 1, y - 7, 6, 4);
            u8g2.drawPixel(x,     y - 7);
            u8g2.drawPixel(x + 7, y - 7);
            u8g2.drawPixel(x + 2, y - 3);
            u8g2.drawPixel(x + 5, y - 3);
            u8g2.drawPixel(x,     y - 1);
            u8g2.drawPixel(x + 7, y - 1);
            break;
        case APP_TALLY:
            // Four vertical bars + diagonal slash (tally marks)
            u8g2.drawVLine(x,     y - 7, 7);
            u8g2.drawVLine(x + 2, y - 7, 7);
            u8g2.drawVLine(x + 4, y - 7, 7);
            u8g2.drawVLine(x + 6, y - 7, 7);
            u8g2.drawLine(x - 1,  y - 2, x + 7, y - 7);
            break;
        case APP_WEATHER:
            // Cloud arc + three rain drops
            u8g2.drawCircle(x + 3, y - 6, 3);
            u8g2.drawBox(x + 1, y - 5, 7, 3);
            u8g2.drawPixel(x + 2, y - 1);
            u8g2.drawPixel(x + 4, y);
            u8g2.drawPixel(x + 6, y - 1);
            break;
        case APP_GALLERY:
            // Framed picture icon
            u8g2.drawRFrame(x, y - 7, 8, 7, 1);
            u8g2.drawPixel(x + 2, y - 5);
            u8g2.drawLine(x + 1, y - 2, x + 4, y - 4);
            u8g2.drawLine(x + 4, y - 4, x + 6, y - 2);
            break;
    }
    u8g2.setDrawColor(1);
}

float g_menuScrollIdx = 1.0f;

void drawMainMenu() {
    uint32_t now = millis();
    u8g2.clearBuffer();

    // Minimalist bespoke header
    u8g2.setFont(u8g2_font_5x7_tf);
    u8g2.drawStr(4, 8, "DESK BUDDY");

    u8g2.setFont(u8g2_font_4x6_tf);
    if (!g_wifiEnabled) {
        u8g2.drawStr(108, 8, "ECO");
    } else if (g_spotify.isConnected) {
        u8g2.drawDisc(105, 5, 2);
        u8g2.drawStr(110, 8, "NET");
    } else {
        u8g2.drawStr(104, 8, "OFFL");
    }
    u8g2.drawHLine(0, 11, 128);

    // Smoothly lerp scroll index
    int targetStart = g_selectedMenuIndex - 1;
    if (targetStart < 1) targetStart = 1;
    if (targetStart > TOTAL_MENU_ITEMS - 2) targetStart = TOTAL_MENU_ITEMS - 2;
    g_menuScrollIdx += ((float)targetStart - g_menuScrollIdx) * 0.35f;

    u8g2.setClipWindow(0, 13, 121, 63);
    for (int i = 1; i <= TOTAL_MENU_ITEMS; i++) {
        float relY = (float)(i - g_menuScrollIdx) * 16.0f;
        int y = 26 + (int)roundf(relY);
        if (y < 6 || y > 74) continue;

        bool isSelected = (i == g_selectedMenuIndex);
        if (isSelected) {
            u8g2.drawRBox(3, y - 10, 115, 14, 4);
            drawMenuIcon(i, 9, y, 0);
            u8g2.setDrawColor(0);
            u8g2.setFont(u8g2_font_6x12_tf);
            u8g2.drawStr(23, y + 1, MENU_NAMES[i]);
            // Subtle animated chevron on right of selected pill
            int chevOff = ((now / 320) % 2 == 0) ? 0 : 1;
            u8g2.drawStr(108 + chevOff, y + 1, ">");
            u8g2.setDrawColor(1);
        } else {
            drawMenuIcon(i, 9, y, 1);
            u8g2.setFont(u8g2_font_6x10_tf);
            u8g2.drawStr(23, y, MENU_NAMES[i]);
        }
    }
    u8g2.setMaxClipWindow();

    // Minimalist dot-track scrollbar
    u8g2.drawVLine(124, 16, 44);
    int thumbY = 16 + ((g_selectedMenuIndex - 1) * 36) / (TOTAL_MENU_ITEMS - 1);
    u8g2.drawRBox(123, thumbY, 3, 8, 1);
}

// ======================================================================================
// 7. APP: BUDDY FACE (Unique Cyber-Tamagotchi Expressions)
// ======================================================================================
const int EYE_W = 28;
const int EYE_H = 34;
const int EYE_SPACING = 44;
const int EYE_RADIUS = 8;

float eyeLookX = 0.0f, eyeLookY = 0.0f;
int targetLookX = 0, targetLookY = 0;
bool isBlinking = false;
uint32_t lastBlinkMs = 0, nextBlinkDelay = 3000, lastLookMs = 0, faceReactionUntil = 0;
int faceMood = 0; // 0=Normal, 1=Sparkle/Cat, 2=Cyber-Glitch

bool isNightTime() {
    struct tm ti;
    if (getLocalTime(&ti, 0)) return (ti.tm_hour >= 23 || ti.tm_hour < 6);
    return false;
}

int g_happyCycle = 0; // Cycles through 4 adorable faces on single-tap

void drawHeartEye(int cx, int cy, int s) {
    u8g2.drawDisc(cx - s / 2, cy - s / 3, s / 2);
    u8g2.drawDisc(cx + s / 2, cy - s / 3, s / 2);
    u8g2.drawTriangle(cx - s - 1, cy - 1, cx + s + 1, cy - 1, cx, cy + s + 1);
}

void drawBuddyApp() {
    uint32_t now = millis();
    if (faceMood != 0 && now > faceReactionUntil) faceMood = 0;

    eyeLookX += (targetLookX - eyeLookX) * 0.25f;
    eyeLookY += (targetLookY - eyeLookY) * 0.25f;

    bool sleepy = isNightTime();
    int currentEyeH = sleepy ? 16 : EYE_H;

    if (faceMood == 0) {
        if (!isBlinking && (now - lastBlinkMs > nextBlinkDelay)) {
            isBlinking = true;
            lastBlinkMs = now;
        } else if (isBlinking && (now - lastBlinkMs > 120)) {
            isBlinking = false;
            lastBlinkMs = now;
            nextBlinkDelay = sleepy ? random(3500, 6000) : random(2200, 4800);
        }
        if (isBlinking) currentEyeH = 3;

        if (now - lastLookMs > 2200) {
            targetLookX = sleepy ? random(-3, 4) : random(-8, 9);
            targetLookY = sleepy ? 3 : random(-4, 5);
            lastLookMs = now;
        }
    }

    u8g2.clearBuffer();
    int bob = (faceMood == 0) ? (int)roundf(sinf((float)now / 1400.0f) * 1.2f) : (int)roundf(sinf((float)now / 180.0f) * 1.5f);
    int cx = 64 + (int)eyeLookX;
    int cy = 32 + (int)eyeLookY + bob;
    int leftX = cx - EYE_SPACING / 2;
    int rightX = cx + EYE_SPACING / 2;

    if (faceMood == 1) {
        // Adorable Happy ^ ^ + Blushing Cheeks + :3 smile
        for (int t = 0; t < 3; t++) {
            u8g2.drawCircle(leftX, cy + 4 + t, 12, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT);
            u8g2.drawCircle(rightX, cy + 4 + t, 12, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT);
        }
        // Blush lines
        u8g2.drawLine(leftX - 14, cy + 10, leftX - 10, cy + 7);
        u8g2.drawLine(leftX - 9,  cy + 10, leftX - 5,  cy + 7);
        u8g2.drawLine(rightX + 5, cy + 10, rightX + 9, cy + 7);
        u8g2.drawLine(rightX + 10, cy + 10, rightX + 14, cy + 7);
        // Tiny :3 mouth
        u8g2.drawCircle(cx - 3, cy + 13, 3, U8G2_DRAW_LOWER_LEFT | U8G2_DRAW_LOWER_RIGHT);
        u8g2.drawCircle(cx + 3, cy + 13, 3, U8G2_DRAW_LOWER_LEFT | U8G2_DRAW_LOWER_RIGHT);
    } else if (faceMood == 2) {
        // Pulsing Heart Eyes
        int hs = ((now / 220) % 2 == 0) ? 9 : 10;
        drawHeartEye(leftX, cy - 2, hs);
        drawHeartEye(rightX, cy - 2, hs);
        u8g2.drawCircle(cx, cy + 14, 4, U8G2_DRAW_LOWER_LEFT | U8G2_DRAW_LOWER_RIGHT);
    } else if (faceMood == 3) {
        // Cute Wink ;)
        u8g2.drawRBox(leftX - 12, cy - 14, 24, 28, 8);
        u8g2.setDrawColor(0);
        u8g2.drawDisc(leftX - 4, cy - 6, 3); // Specular eye shine
        u8g2.setDrawColor(1);
        for (int t = 0; t < 3; t++) {
            u8g2.drawCircle(rightX, cy + 4 + t, 11, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT);
        }
        u8g2.drawCircle(cx, cy + 14, 5, U8G2_DRAW_LOWER_LEFT | U8G2_DRAW_LOWER_RIGHT);
    } else if (faceMood == 4) {
        // Cozy / Shy > <
        for (int t = -1; t <= 1; t++) {
            u8g2.drawLine(leftX - 10, cy - 8 + t, leftX + 6, cy + t);
            u8g2.drawLine(leftX - 10, cy + 8 + t, leftX + 6, cy + t);
            u8g2.drawLine(rightX + 10, cy - 8 + t, rightX - 6, cy + t);
            u8g2.drawLine(rightX + 10, cy + 8 + t, rightX - 6, cy + t);
        }
        u8g2.drawCircle(cx - 3, cy + 14, 3, U8G2_DRAW_LOWER_LEFT | U8G2_DRAW_LOWER_RIGHT);
        u8g2.drawCircle(cx + 3, cy + 14, 3, U8G2_DRAW_LOWER_LEFT | U8G2_DRAW_LOWER_RIGHT);
    } else if (faceMood == 5) {
        // Cyber-Glitch Visor Bars (animated scanlines)
        int shift = ((now / 70) % 2 == 0) ? 2 : -2;
        for (int s = -12; s <= 12; s += 4) {
            u8g2.drawBox(leftX - 13 + (s % 3 == 0 ? shift : 0), cy + s, 26, 2);
            u8g2.drawBox(rightX - 13 - (s % 3 == 0 ? shift : 0), cy + s, 26, 2);
        }
    } else {
        int lx = leftX - EYE_W / 2;
        int rx = rightX - EYE_W / 2;
        int ey = cy - currentEyeH / 2;

        if (currentEyeH <= 4) {
            u8g2.drawBox(lx, cy - 1, EYE_W, 3);
            u8g2.drawBox(rx, cy - 1, EYE_W, 3);
        } else {
            int r = min(EYE_RADIUS, currentEyeH / 2);
            u8g2.drawRBox(lx, ey, EYE_W, currentEyeH, r);
            u8g2.drawRBox(rx, ey, EYE_W, currentEyeH, r);
        }

        if (sleepy && ((now / 700) % 2 == 0)) {
            u8g2.setFont(u8g2_font_5x7_tf);
            u8g2.drawStr(108, 14, "z");
            u8g2.drawStr(115, 9, "Z");
        }
    }
}

// ======================================================================================
// 8. APP: DESK MODE (Hybrid Clock + Spotify)
// ======================================================================================
int g_deskMarquee = 0;
uint32_t g_deskLastMarquee = 0;

void drawMiniWeatherIcon(int wc, bool isDay, int cx, int cy, uint32_t now) {
    if (wc == 0) {
        if (isDay) {
            u8g2.drawDisc(cx, cy, 3);
            float a0 = (float)now / 1500.0f;
            for (int i = 0; i < 6; i++) {
                float a = a0 + i * 1.0472f;
                u8g2.drawLine(cx + (int)roundf(cosf(a) * 5), cy + (int)roundf(sinf(a) * 5),
                              cx + (int)roundf(cosf(a) * 7), cy + (int)roundf(sinf(a) * 7));
            }
        } else {
            u8g2.drawDisc(cx, cy, 4);
            u8g2.setDrawColor(0);
            u8g2.drawDisc(cx + 2, cy - 2, 4);
            u8g2.setDrawColor(1);
        }
        return;
    }
    // Cloud base
    u8g2.drawDisc(cx - 3, cy, 3);
    u8g2.drawDisc(cx + 1, cy - 2, 3);
    u8g2.drawDisc(cx + 4, cy, 2);
    u8g2.drawBox(cx - 3, cy, 8, 3);
    if (wc >= 50 && wc <= 84) {
        int ph = (now / 160) % 3;
        u8g2.drawPixel(cx - 2, cy + 4 + ph);
        u8g2.drawPixel(cx + 2, cy + 4 + ((ph + 1) % 3));
    } else if (wc >= 95 && ((now / 200) % 2 == 0)) {
        u8g2.drawLine(cx + 1, cy + 3, cx - 1, cy + 6);
    }
}

void drawDeskApp() {
    uint32_t now = millis();
    u8g2.clearBuffer();

    // --- TOP LEFT: Live Clock + Blinking Colon + Seconds Sweep ---
    struct tm timeinfo;
    if (getLocalTime(&timeinfo, 5)) {
        char timeStr[10];
        int hr = timeinfo.tm_hour;
        if (g_use12Hour) {
            hr = hr % 12; if (hr == 0) hr = 12;
        }
        bool colonOn = ((now / 500) % 2 == 0);
        snprintf(timeStr, sizeof(timeStr), colonOn ? "%02d:%02d" : "%02d %02d", hr, timeinfo.tm_min);
        u8g2.setFont(u8g2_font_logisoso20_tf);
        u8g2.drawStr(3, 21, timeStr);

        // Smooth seconds sweep bar under the clock
        int secW = 2 + (timeinfo.tm_sec * 64) / 59;
        u8g2.drawHLine(3, 24, 66);
        u8g2.drawBox(3, 23, secW, 2);

        char dateStr[18];
        strftime(dateStr, sizeof(dateStr), "%a %d %b", &timeinfo);
        if (g_use12Hour) {
            strcat(dateStr, timeinfo.tm_hour >= 12 ? " PM" : " AM");
        }
        u8g2.setFont(u8g2_font_4x6_tf);
        u8g2.drawStr(4, 31, dateStr);
    } else {
        u8g2.setFont(u8g2_font_6x10_tf);
        u8g2.drawStr(4, 18, "Syncing...");
    }

    // --- TOP RIGHT: Mini Weather Card ---
    u8g2.drawVLine(78, 2, 29);
    if (g_weather.fetched) {
        drawMiniWeatherIcon(g_weather.wmoCode, g_weather.isDay, 90, 11, now);
        char tStr[8];
        snprintf(tStr, sizeof(tStr), "%d", (int)roundf(g_weather.tempC));
        u8g2.setFont(u8g2_font_6x10_tf);
        u8g2.drawStr(102, 15, tStr);
        int tw = u8g2.getStrWidth(tStr);
        u8g2.drawCircle(104 + tw, 8, 1);
        u8g2.setFont(u8g2_font_4x6_tf);
        u8g2.drawStr(107 + tw, 13, "C");

        char locShort[12];
        strncpy(locShort, g_weather.locName, 10);
        locShort[10] = '\0';
        u8g2.drawStr(83, 30, locShort);
    } else {
        u8g2.setFont(u8g2_font_4x6_tf);
        u8g2.drawStr(86, 13, g_spotify.isConnected ? "NET OK" : "OFFLINE");
        u8g2.drawStr(86, 24, "WEATHER..");
    }

    u8g2.drawHLine(0, 33, 128);

    // --- BOTTOM HALF: Spinning Vinyl Spotify Player (or Idle Desk Buddy) ---
    if (g_spotify.durationMs > 0) {
        // Spinning Vinyl Disc on left
        int vx = 13, vy = 48;
        u8g2.drawCircle(vx, vy, 10);
        u8g2.drawCircle(vx, vy, 7);
        u8g2.drawDisc(vx, vy, 2);
        u8g2.setDrawColor(0); u8g2.drawPixel(vx, vy); u8g2.setDrawColor(1);
        if (g_spotify.isPlaying) {
            float ang = (float)now / 260.0f;
            u8g2.drawLine(vx + (int)roundf(cosf(ang) * 4), vy + (int)roundf(sinf(ang) * 4),
                          vx + (int)roundf(cosf(ang) * 9), vy + (int)roundf(sinf(ang) * 9));
            u8g2.drawLine(vx - (int)roundf(cosf(ang) * 4), vy - (int)roundf(sinf(ang) * 4),
                          vx - (int)roundf(cosf(ang) * 9), vy - (int)roundf(sinf(ang) * 9));
        }

        // Clipped Track Marquee
        u8g2.setClipWindow(27, 35, 126, 48);
        u8g2.setFont(u8g2_font_6x10_tf);
        int trW = u8g2.getStrWidth(g_spotify.trackName);
        if (trW <= 98) {
            u8g2.drawStr(27, 45, g_spotify.trackName);
        } else {
            if (now - g_deskLastMarquee >= 35) {
                g_deskMarquee++;
                if (g_deskMarquee > trW + 20) g_deskMarquee = -6;
                g_deskLastMarquee = now;
            }
            u8g2.drawStr(27 - g_deskMarquee, 45, g_spotify.trackName);
        }
        u8g2.setMaxClipWindow();

        // Artist + Animated 4-bar Equalizer
        u8g2.setFont(u8g2_font_4x6_tf);
        char artShort[20];
        strncpy(artShort, g_spotify.artistName, 18);
        artShort[18] = '\0';
        u8g2.drawStr(27, 55, artShort);

        if (g_spotify.isPlaying) {
            for (int b = 0; b < 4; b++) {
                int bh = 2 + ((now / (95 + b * 35) + b * 2) % 5);
                u8g2.drawBox(112 + b * 3, 56 - bh, 2, bh);
            }
        } else {
            u8g2.drawStr(106, 55, "PAUSE");
        }

        // Sleek Progress Bar
        uint32_t prog = g_spotify.progressMs;
        if (g_spotify.isPlaying && g_spotify.lastUpdateMs > 0) prog += (now - g_spotify.lastUpdateMs);
        u8g2.drawRFrame(27, 59, 98, 4, 1);
        float ratio = min(1.0f, (float)prog / (float)g_spotify.durationMs);
        int fw = (int)(ratio * 96);
        if (fw > 0) u8g2.drawBox(28, 60, fw, 2);
    } else {
        // Idle Mini Desk Buddy when no Spotify song is active
        int bob = (int)roundf(sinf((float)now / 900.0f) * 1.5f);
        int blinkH = ((now % 3400) < 130) ? 2 : 11;
        u8g2.drawRBox(10, 48 + bob - blinkH / 2, 8, blinkH, blinkH > 3 ? 2 : 0);
        u8g2.drawRBox(23, 48 + bob - blinkH / 2, 8, blinkH, blinkH > 3 ? 2 : 0);
        u8g2.setFont(u8g2_font_6x10_tf);
        u8g2.drawStr(40, 47, "DESK READY");
        u8g2.setFont(u8g2_font_4x6_tf);
        u8g2.drawStr(40, 57, g_spotify.isConnected ? "Play Spotify anytime" : "Connecting Wi-Fi...");
    }

    // Toast feedback overlay (Play / Pause / Next)
    if (now < g_toastExpireMs) {
        u8g2.setFont(u8g2_font_6x10_tf);
        int tw = u8g2.getStrWidth(g_toastMessage);
        int tx = (128 - tw) / 2;
        u8g2.setDrawColor(0); u8g2.drawRBox(tx - 6, 39, tw + 12, 16, 3);
        u8g2.setDrawColor(1); u8g2.drawRFrame(tx - 6, 39, tw + 12, 16, 3);
        u8g2.drawStr(tx, 51, g_toastMessage);
    }
}

// ======================================================================================
// 9. APP: CLOCK & DATE
// ======================================================================================
void drawClockApp() {
    uint32_t now = millis();
    u8g2.clearBuffer();
    struct tm timeinfo;
    bool hasTime = getLocalTime(&timeinfo, 10);

    // Minimal header
    u8g2.setFont(u8g2_font_4x6_tf);
    if (g_spotify.isConnected) {
        u8g2.drawDisc(5, 5, 2);
        u8g2.drawStr(10, 7, "SYNC");
    } else {
        u8g2.drawStr(4, 7, g_wifiEnabled ? "OFFLINE" : "ECO");
    }
    u8g2.drawStr(106, 7, g_use12Hour ? "12H" : "24H");
    u8g2.drawHLine(0, 10, 128);

    if (hasTime) {
        int hr = timeinfo.tm_hour;
        if (g_use12Hour) {
            hr = hr % 12; if (hr == 0) hr = 12;
        }
        bool colonOn = ((now / 500) % 2 == 0);
        char hmStr[8];
        snprintf(hmStr, sizeof(hmStr), colonOn ? "%02d:%02d" : "%02d %02d", hr, timeinfo.tm_min);
        u8g2.setFont(u8g2_font_logisoso24_tf);
        u8g2.drawStr(8, 39, hmStr);

        // Rounded Seconds + AM/PM pill on right
        u8g2.drawRFrame(90, 16, 32, 23, 3);
        char secStr[6];
        snprintf(secStr, sizeof(secStr), ":%02d", timeinfo.tm_sec);
        u8g2.setFont(u8g2_font_6x10_tf);
        u8g2.drawStr(97, 27, secStr);
        if (g_use12Hour) {
            u8g2.setFont(u8g2_font_4x6_tf);
            u8g2.drawStr(102, 36, timeinfo.tm_hour >= 12 ? "PM" : "AM");
        }

        // 60-second sweeping bar
        int secW = 2 + (timeinfo.tm_sec * 110) / 59;
        u8g2.drawHLine(8, 44, 112);
        u8g2.drawBox(8, 43, secW, 2);

        char dayDateStr[32];
        strftime(dayDateStr, sizeof(dayDateStr), "%a, %d %b %Y", &timeinfo);
        u8g2.setFont(u8g2_font_6x10_tf);
        int dw = u8g2.getStrWidth(dayDateStr);
        u8g2.drawStr((128 - dw) / 2, 58, dayDateStr);
    } else {
        u8g2.setFont(u8g2_font_6x10_tf);
        u8g2.drawStr(22, 34, "Syncing Time...");
        u8g2.setFont(u8g2_font_4x6_tf);
        u8g2.drawStr(24, 48, g_wifiEnabled ? "Waiting for Wi-Fi" : "Enable Wi-Fi in Settings");
    }
}

// ======================================================================================
// 10. APP: FOCUS TIMER & STOPWATCH
// ======================================================================================
bool g_timerIsPomodoro = true, g_timerRunning = false;
uint32_t g_timerElapsedMs = 0, g_timerLastTickMs = 0;
const uint32_t POMODORO_DURATION_MS = 25UL * 60UL * 1000UL;

void drawTimerApp() {
    uint32_t now = millis();
    if (g_timerRunning) {
        g_timerElapsedMs += (now - g_timerLastTickMs);
        if (g_timerIsPomodoro && g_timerElapsedMs >= POMODORO_DURATION_MS) {
            g_timerElapsedMs = POMODORO_DURATION_MS;
            g_timerRunning = false;
            soundAlarm();
        }
    }
    g_timerLastTickMs = now;

    u8g2.clearBuffer();
    u8g2.setFont(u8g2_font_6x10_tf);
    u8g2.drawStr(4, 9, g_timerIsPomodoro ? "POMODORO 25M" : "STOPWATCH");
    u8g2.setFont(u8g2_font_4x6_tf);
    u8g2.drawStr(100, 8, g_timerRunning ? "RUN" : "PAUSE");
    u8g2.drawHLine(0, 12, 128);

    uint32_t displayMs = g_timerIsPomodoro
        ? (POMODORO_DURATION_MS - min(g_timerElapsedMs, POMODORO_DURATION_MS))
        : g_timerElapsedMs;

    uint32_t totalSec = displayMs / 1000;
    char tStr[16];
    snprintf(tStr, sizeof(tStr), "%02lu:%02lu", totalSec / 60, totalSec % 60);
    u8g2.setFont(u8g2_font_logisoso22_tf);
    u8g2.drawStr((128 - u8g2.getStrWidth(tStr)) / 2, 42, tStr);

    if (g_timerIsPomodoro) {
        u8g2.drawRFrame(14, 48, 100, 4, 1);
        int fw = (int)(min(1.0f, (float)g_timerElapsedMs / (float)POMODORO_DURATION_MS) * 98);
        if (fw > 0) u8g2.drawBox(15, 49, fw, 2);
    }
    u8g2.setFont(u8g2_font_4x6_tf);
    u8g2.drawStr(8, 62, "Tap:Start/Pause  2x:Mode/Reset");
}

// ======================================================================================
// 11. APP: BOX BREATHE (4-4-4-4 Guided Relaxation)
// ======================================================================================
void drawBreatheApp() {
    uint32_t cycleMs = millis() % 16000; // 16-second 4-4-4-4 box cycle
    int phase = cycleMs / 4000;
    float prog = (cycleMs % 4000) / 4000.0f;

    int radius = 8;
    const char* label = "INHALE";
    if (phase == 0) {
        radius = 8 + (int)(prog * 14);
        label = "INHALE";
    } else if (phase == 1) {
        radius = 22;
        label = "HOLD";
    } else if (phase == 2) {
        radius = 22 - (int)(prog * 14);
        label = "EXHALE";
    } else {
        radius = 8;
        label = "HOLD";
    }

    u8g2.clearBuffer();
    u8g2.setFont(u8g2_font_4x6_tf);
    u8g2.drawStr(4, 8, "BOX BREATHE");
    char secStr[8];
    snprintf(secStr, sizeof(secStr), "%ds", 4 - (int)((cycleMs % 4000) / 1000));
    u8g2.drawStr(114, 8, secStr);

    u8g2.drawCircle(64, 34, radius);
    if (radius > 11) u8g2.drawCircle(64, 34, radius - 3);

    u8g2.setFont(u8g2_font_6x10_tf);
    int lw = u8g2.getStrWidth(label);
    u8g2.drawStr((128 - lw) / 2, 62, label);
}

// ======================================================================================
// 12. APP: DICE & COIN FLIP
// ======================================================================================
bool g_isCoinMode = false;
int g_rollResult = 6; // 1..6 for dice, 0/1 for coin
uint32_t g_rollAnimUntil = 0;

void drawDiceApp() {
    uint32_t now = millis();
    bool rolling = (now < g_rollAnimUntil);
    int showVal = rolling ? (int)random(1, 7) : g_rollResult;

    u8g2.clearBuffer();
    u8g2.setFont(u8g2_font_6x10_tf);
    u8g2.drawStr(4, 9, g_isCoinMode ? "COIN FLIP" : "D6 DICE");
    u8g2.drawHLine(0, 12, 128);

    if (g_isCoinMode) {
        int coinVal = rolling ? (int)random(0, 2) : (g_rollResult % 2);
        u8g2.drawCircle(64, 35, 16);
        u8g2.drawCircle(64, 35, 13);
        u8g2.setFont(u8g2_font_7x14B_tr);
        const char* txt = (coinVal == 0) ? "H" : "T";
        u8g2.drawStr(61, 40, txt);
        u8g2.setFont(u8g2_font_5x7_tf);
        const char* full = rolling ? "FLIPPING..." : (coinVal == 0 ? "HEADS" : "TAILS");
        u8g2.drawStr((128 - u8g2.getStrWidth(full)) / 2, 61, full);
    } else {
        // Draw crisp D6 Die at center
        u8g2.drawRFrame(48, 17, 32, 32, 5);
        int cx = 64, cy = 33, d = 8;
        if (showVal == 1 || showVal == 3 || showVal == 5) u8g2.drawDisc(cx, cy, 2);
        if (showVal >= 2) { u8g2.drawDisc(cx - d, cy - d, 2); u8g2.drawDisc(cx + d, cy + d, 2); }
        if (showVal >= 4) { u8g2.drawDisc(cx + d, cy - d, 2); u8g2.drawDisc(cx - d, cy + d, 2); }
        if (showVal == 6) { u8g2.drawDisc(cx - d, cy, 2); u8g2.drawDisc(cx + d, cy, 2); }

        u8g2.setFont(u8g2_font_4x6_tf);
        u8g2.drawStr(14, 61, "Tap: Roll  |  2x: Coin/Dice");
    }
}

// ======================================================================================
// 13. APP: FLAPPY BIRD & DINO JUMP
// ======================================================================================
float flappyY = 28.0f, flappyV = 0.0f;
int flappyScore = 0, flappyHighScore = 0;
bool flappyGameOver = false;
struct Pipe { int x; int gapY; bool passed; };
Pipe pipes[2];

void initFlappy() {
    flappyY = 28.0f; flappyV = 0.0f; flappyScore = 0; flappyGameOver = false;
    pipes[0] = { 128, 20, false };
    pipes[1] = { 128 + 74, 28, false };
}

void updateAndDrawFlappy() {
    uint32_t now = millis();
    if (!flappyGameOver) {
        flappyV += 0.36f; flappyY += flappyV;
        if (flappyY < 0) { flappyY = 0; flappyV = 0; }
        if (flappyY > 52) { flappyY = 52; flappyGameOver = true; soundHit(); }
        for (int i = 0; i < 2; i++) {
            pipes[i].x -= 2;
            if (pipes[i].x < -14) { pipes[i].x = 128 + random(8, 24); pipes[i].gapY = random(10, 32); pipes[i].passed = false; }
            if (!pipes[i].passed && pipes[i].x + 12 < 24) {
                pipes[i].passed = true; flappyScore++;
                if (flappyScore > flappyHighScore) flappyHighScore = flappyScore;
                soundCoin();
            }
            if (24 + 9 > pipes[i].x && 24 < pipes[i].x + 12 && (flappyY < pipes[i].gapY || flappyY + 7 > pipes[i].gapY + 25)) {
                flappyGameOver = true; soundHit();
            }
        }
    }
    u8g2.clearBuffer();

    // Parallax drifting clouds
    int c1 = 128 - ((now / 70) % 150);
    int c2 = 128 - (((now / 95) + 75) % 150);
    u8g2.drawHLine(c1, 10, 12); u8g2.drawHLine(c1 + 3, 9, 6);
    u8g2.drawHLine(c2, 18, 10); u8g2.drawHLine(c2 + 2, 17, 5);

    for (int i = 0; i < 2; i++) {
        if (pipes[i].x > -14 && pipes[i].x < 128) {
            int px = pipes[i].x, gt = pipes[i].gapY, gb = gt + 25;
            u8g2.drawBox(px, 0, 12, gt); u8g2.drawBox(px - 1, gt - 3, 14, 3);
            if (gb < 60) {
                u8g2.drawBox(px, gb, 12, 60 - gb); u8g2.drawBox(px - 1, gb, 14, 3);
            }
        }
    }

    // Scrolling ground strip
    u8g2.drawHLine(0, 60, 128);
    int gOff = flappyGameOver ? 0 : (now / 25) % 8;
    for (int gx = -gOff; gx < 128; gx += 8) {
        u8g2.drawLine(gx + 3, 60, gx, 63);
    }

    // Bird with animated flapping wing
    int bx = 24, by = (int)flappyY;
    u8g2.drawRBox(bx, by, 10, 8, 2); u8g2.drawBox(bx + 8, by + 3, 3, 2);
    u8g2.setDrawColor(0);
    u8g2.drawPixel(bx + 6, by + 2);
    if (flappyV < 0 || ((now / 120) % 2 == 0)) u8g2.drawBox(bx + 2, by + 4, 4, 2);
    else u8g2.drawBox(bx + 2, by + 2, 4, 2);
    u8g2.setDrawColor(1);

    // Score pill
    u8g2.setFont(u8g2_font_5x7_tf);
    char scStr[24]; snprintf(scStr, sizeof(scStr), "%d", flappyScore);
    int sw = u8g2.getStrWidth(scStr);
    u8g2.setDrawColor(0); u8g2.drawRBox(2, 2, sw + 6, 10, 2);
    u8g2.setDrawColor(1); u8g2.drawRFrame(2, 2, sw + 6, 10, 2);
    u8g2.drawStr(5, 10, scStr);

    if (flappyGameOver) {
        u8g2.drawRBox(14, 13, 100, 38, 4); u8g2.setDrawColor(0);
        u8g2.setFont(u8g2_font_6x10_tf); u8g2.drawStr(36, 25, "GAME OVER");
        u8g2.setFont(u8g2_font_5x7_tf);
        snprintf(scStr, sizeof(scStr), "SCORE:%d  BEST:%d", flappyScore, flappyHighScore);
        u8g2.drawStr((128 - u8g2.getStrWidth(scStr)) / 2, 36, scStr);
        u8g2.drawStr(34, 46, "TAP TO RETRY"); u8g2.setDrawColor(1);
    }
}

float dinoY = 44.0f, dinoV = 0.0f;
bool dinoInAir = false, dinoGameOver = false;
int dinoScore = 0, dinoHighScore = 0;
struct Cactus { int x; int h; };
Cactus cacti[2];

void initDino() {
    dinoY = 44.0f; dinoV = 0.0f; dinoInAir = false; dinoScore = 0; dinoGameOver = false;
    cacti[0] = { 130, 12 }; cacti[1] = { 130 + 82, 14 };
}

void updateAndDrawDino() {
    uint32_t now = millis();
    if (!dinoGameOver) {
        dinoScore++; if (dinoScore > dinoHighScore) dinoHighScore = dinoScore;
        if (dinoInAir) { dinoV += 0.48f; dinoY += dinoV; if (dinoY >= 44.0f) { dinoY = 44.0f; dinoV = 0.0f; dinoInAir = false; } }
        for (int i = 0; i < 2; i++) {
            cacti[i].x -= 3;
            if (cacti[i].x < -10) { cacti[i].x = 128 + random(15, 50); cacti[i].h = random(10, 16); }
            if (cacti[i].x > 14 && cacti[i].x < 26 && dinoY + 11 > 56 - cacti[i].h) { dinoGameOver = true; soundHit(); }
        }
    }
    u8g2.clearBuffer();

    // Parallax sky sun & drifting cloud
    u8g2.drawCircle(18, 12, 4);
    int dc = 128 - ((now / 65) % 150);
    u8g2.drawHLine(dc, 16, 14); u8g2.drawHLine(dc + 3, 14, 7);

    // Scrolling desert ground + pebbles
    u8g2.drawHLine(0, 56, 128);
    int gOff = dinoGameOver ? 0 : (now / 18) % 16;
    for (int gx = -gOff; gx < 128; gx += 16) {
        u8g2.drawHLine(gx + 2, 59, 3);
        u8g2.drawPixel(gx + 10, 61);
    }

    // Dino with animated running stride
    int dy = (int)dinoY;
    u8g2.drawBox(16, dy, 10, 10); u8g2.drawBox(22, dy - 4, 6, 5);
    u8g2.drawBox(13, dy + 4, 3, 3); // Tail
    u8g2.setDrawColor(0); u8g2.drawPixel(24, dy - 2); u8g2.setDrawColor(1);
    bool legStep = dinoInAir || ((now / 90) % 2 == 0);
    if (legStep) {
        u8g2.drawLine(18, dy + 10, 17, dy + 12);
        u8g2.drawLine(22, dy + 10, 23, dy + 11);
    } else {
        u8g2.drawLine(18, dy + 10, 17, dy + 11);
        u8g2.drawLine(22, dy + 10, 23, dy + 12);
    }

    for (int i = 0; i < 2; i++) {
        int cx = cacti[i].x, ch = cacti[i].h;
        if (cx > -10 && cx < 128) {
            u8g2.drawBox(cx, 56 - ch, 4, ch);
            u8g2.drawBox(cx - 2, 56 - ch + 3, 2, ch / 2);
            u8g2.drawBox(cx + 4, 56 - ch + 2, 2, ch / 2);
        }
    }
    u8g2.setFont(u8g2_font_5x7_tf);
    char dsStr[20]; snprintf(dsStr, sizeof(dsStr), "HI %04d  %04d", dinoHighScore / 5, dinoScore / 5);
    u8g2.drawStr(58, 9, dsStr);
    if (dinoGameOver) {
        u8g2.drawRBox(18, 15, 92, 34, 4); u8g2.setDrawColor(0);
        u8g2.setFont(u8g2_font_6x10_tf); u8g2.drawStr(36, 28, "GAME OVER");
        u8g2.setFont(u8g2_font_5x7_tf); u8g2.drawStr(34, 41, "TAP TO RETRY");
        u8g2.setDrawColor(1);
    }
}

// ======================================================================================
// 14. APP: OWNER CARD ("IF FOUND")
// ======================================================================================
bool g_ownerShowQR = false;

void drawOwnerApp() {
    u8g2.clearBuffer();
    if (g_ownerShowQR) {
        u8g2.drawXBM(6, 4, 56, 56, owner_qr_xbm);
        u8g2.setFont(u8g2_font_5x7_tf);
        u8g2.drawStr(70, 22, "SCAN TO");
        u8g2.drawStr(70, 32, "CONTACT");
        u8g2.setFont(u8g2_font_4x6_tf);
        u8g2.drawStr(70, 50, "Tap: Card");
        return;
    }

    u8g2.drawRFrame(2, 2, 124, 60, 4);
    u8g2.setFont(u8g2_font_6x10_tf);
    u8g2.drawStr((128 - u8g2.getStrWidth(OWNER_LINE_1)) / 2, 16, OWNER_LINE_1);
    u8g2.drawHLine(10, 20, 108);

    u8g2.setFont(u8g2_font_6x10_tf);
    u8g2.drawStr((128 - u8g2.getStrWidth(OWNER_LINE_2)) / 2, 34, OWNER_LINE_2);
    u8g2.setFont(u8g2_font_5x7_tf);
    u8g2.drawStr((128 - u8g2.getStrWidth(OWNER_LINE_3)) / 2, 46, OWNER_LINE_3);
    u8g2.drawStr((128 - u8g2.getStrWidth(OWNER_LINE_4)) / 2, 56, OWNER_LINE_4);
}

// ======================================================================================
// 15. APP: SETTINGS (5 Options, Scrolling List, Saved to NVS)
// ======================================================================================
int g_settingsCursor = 0;
const int SETTINGS_COUNT = 7;
bool g_lyricsGapAnim = true;
int g_lyricOffsetMs = 450; // Configurable in Settings (-1000..+1000ms in 250ms steps)

void drawSettingsApp() {
    u8g2.clearBuffer();
    u8g2.setFont(u8g2_font_6x10_tf);
    u8g2.drawStr(4, 9, "SETTINGS");
    u8g2.setFont(u8g2_font_4x6_tf);
    char ramStr[16];
    snprintf(ramStr, sizeof(ramStr), "RAM:%luK", ESP.getFreeHeap() / 1024);
    u8g2.drawStr(88, 8, ramStr);
    u8g2.drawHLine(0, 12, 128);

    const char* brNames[] = { "LOW", "MED", "MAX" };
    char valStr[16];

    int startIdx = g_settingsCursor - 1;
    if (startIdx < 0) startIdx = 0;
    if (startIdx > SETTINGS_COUNT - 3) startIdx = SETTINGS_COUNT - 3;

    int y = 24;
    for (int i = startIdx; i < startIdx + 3; i++) {
        bool sel = (i == g_settingsCursor);
        if (sel) u8g2.drawRBox(3, y - 9, 122, 12, 2);
        u8g2.setDrawColor(sel ? 0 : 1);
        u8g2.setFont(u8g2_font_5x8_tf);

        const char* label = "";
        if (i == 0) { label = "Brightness"; snprintf(valStr, sizeof(valStr), "%s", brNames[g_brightnessLevel]); }
        else if (i == 1) { label = "Sound"; snprintf(valStr, sizeof(valStr), "%s", g_soundEnabled ? "ON" : "MUTE"); }
        else if (i == 2) { label = "Clock"; snprintf(valStr, sizeof(valStr), "%s", g_use12Hour ? "12H" : "24H"); }
        else if (i == 3) { label = "Auto-Off"; if (g_autoDimSec == 0) snprintf(valStr, sizeof(valStr), "OFF"); else snprintf(valStr, sizeof(valStr), "%ds", g_autoDimSec); }
        else if (i == 4) { label = "Wi-Fi"; snprintf(valStr, sizeof(valStr), "%s", g_wifiEnabled ? (g_spotify.isConnected ? "ON" : "WAIT") : "OFF"); }
        else if (i == 5) { label = "Gap Anim"; snprintf(valStr, sizeof(valStr), "%s", g_lyricsGapAnim ? "ON" : "OFF"); }
        else if (i == 6) { label = "Lyric Off"; snprintf(valStr, sizeof(valStr), "%+.2fs", (float)g_lyricOffsetMs / 1000.0f); }

        u8g2.drawStr(7, y, label);
        u8g2.drawStr(94, y, valStr);
        u8g2.setDrawColor(1);
        y += 13;
    }

    u8g2.setFont(u8g2_font_4x6_tf);
    u8g2.drawStr(10, 63, "Tap: Toggle  |  2x: Next Row");
}

// ======================================================================================
// 16. APP: SPOTIFY DISPLAY
// ======================================================================================
int g_marqueeOffset = 0;
uint32_t g_lastMarqueeMs = 0;

void formatTime(uint32_t ms, char* buffer, size_t len) {
    uint32_t totalSec = ms / 1000;
    snprintf(buffer, len, "%lu:%02lu", totalSec / 60, totalSec % 60);
}

void drawSpotifyApp() {
    uint32_t now = millis();
    uint32_t currentProgress = g_spotify.progressMs;
    if (g_spotify.isPlaying && g_spotify.lastUpdateMs > 0) {
        currentProgress += (now - g_spotify.lastUpdateMs);
        if (g_spotify.durationMs > 0 && currentProgress > g_spotify.durationMs) currentProgress = g_spotify.durationMs;
    }

    u8g2.clearBuffer();
    u8g2.setFont(u8g2_font_4x6_tf);
    if (!g_wifiEnabled) u8g2.drawStr(4, 8, "ECO");
    else if (g_spotify.isConnected) { u8g2.drawDisc(5, 5, 2); u8g2.drawStr(10, 8, "NET"); }
    else u8g2.drawStr(4, 8, "OFF");

    u8g2.setFont(u8g2_font_5x7_tf);
    u8g2.drawStr(34, 8, "NOW PLAYING");

    if (g_spotify.isPlaying) u8g2.drawTriangle(120, 2, 120, 8, 125, 5);
    else { u8g2.drawBox(120, 2, 2, 6); u8g2.drawBox(124, 2, 2, 6); }
    u8g2.drawHLine(0, 11, 128);

    // Spinning Vinyl Disc on left
    int vx = 18, vy = 31;
    u8g2.drawCircle(vx, vy, 13);
    u8g2.drawCircle(vx, vy, 9);
    u8g2.drawDisc(vx, vy, 3);
    u8g2.setDrawColor(0); u8g2.drawPixel(vx, vy); u8g2.setDrawColor(1);
    if (g_spotify.isPlaying) {
        float ang = (float)now / 260.0f;
        u8g2.drawLine(vx + (int)roundf(cosf(ang) * 5), vy + (int)roundf(sinf(ang) * 5),
                      vx + (int)roundf(cosf(ang) * 12), vy + (int)roundf(sinf(ang) * 12));
        u8g2.drawLine(vx - (int)roundf(cosf(ang) * 5), vy - (int)roundf(sinf(ang) * 5),
                      vx - (int)roundf(cosf(ang) * 12), vy - (int)roundf(sinf(ang) * 12));
    }

    // Track Name (clipped smoothly to right column)
    u8g2.setClipWindow(36, 14, 126, 30);
    u8g2.setFont(u8g2_font_helvB08_tr);
    int trackWidth = u8g2.getStrWidth(g_spotify.trackName);
    if (trackWidth <= 88) {
        u8g2.drawStr(36, 26, g_spotify.trackName);
    } else {
        if (now - g_lastMarqueeMs >= 35) {
            g_marqueeOffset++;
            if (g_marqueeOffset > trackWidth + 24) g_marqueeOffset = -8;
            g_lastMarqueeMs = now;
        }
        u8g2.drawStr(36 - g_marqueeOffset, 26, g_spotify.trackName);
    }
    u8g2.setMaxClipWindow();

    // Artist Name
    u8g2.setFont(u8g2_font_5x7_tf);
    char artBuf[20];
    strncpy(artBuf, g_spotify.artistName, 17);
    artBuf[17] = '\0';
    u8g2.drawStr(36, 36, artBuf);

    // 5-bar Spectrum Equalizer + Status
    if (g_spotify.isPlaying) {
        for (int b = 0; b < 5; b++) {
            int bh = 2 + ((now / (85 + b * 32) + b * 2) % 6);
            u8g2.drawBox(36 + b * 4, 47 - bh, 2, bh);
        }
    } else {
        u8g2.setFont(u8g2_font_4x6_tf);
        u8g2.drawStr(36, 46, "PAUSED");
    }

    // Elapsed / Total Time + Progress Bar with round knob
    char elapsedStr[12], totalStr[12];
    formatTime(currentProgress, elapsedStr, sizeof(elapsedStr));
    formatTime(g_spotify.durationMs, totalStr, sizeof(totalStr));

    u8g2.setFont(u8g2_font_4x6_tf);
    u8g2.drawStr(3, 60, elapsedStr);
    u8g2.drawStr(106, 60, totalStr);

    int barX = 26, barY = 56, barW = 76;
    u8g2.drawHLine(barX, barY + 1, barW);
    if (g_spotify.durationMs > 0) {
        float ratio = min(1.0f, (float)currentProgress / (float)g_spotify.durationMs);
        int fillW = (int)(ratio * barW);
        if (fillW > 0) u8g2.drawBox(barX, barY, fillW, 3);
        u8g2.drawDisc(barX + fillW, barY + 1, 2);
    }

    if (now < g_toastExpireMs) {
        u8g2.setFont(u8g2_font_6x10_tf);
        int tw = u8g2.getStrWidth(g_toastMessage);
        int tx = (128 - tw) / 2;
        u8g2.setDrawColor(0); u8g2.drawRBox(tx - 6, 22, tw + 12, 16, 3);
        u8g2.setDrawColor(1); u8g2.drawRFrame(tx - 6, 22, tw + 12, 16, 3);
        u8g2.drawStr(tx, 34, g_toastMessage);
    }
}

// ======================================================================================
// 16b. APP: LIVE LYRICS
// ======================================================================================
#define LYRIC_SYNC_OFFSET_MS 450

int      g_prevActiveLyricIdx = -2;
uint32_t g_lyricAnimStartMs   = 0;

void drawWrappedActiveLyric(const char* text, int slideY) {
    size_t len = strlen(text);
    // Use 6x10 for short/medium lines (<=38 chars -> max 2 lines of 19 chars),
    // and 5x7 for longer lines (e.g. with "(I know I would)" in brackets -> up to 3 lines of 23 chars = 69+ chars!)
    bool useCompactFont = (len > 38);
    int maxChars = useCompactFont ? 23 : 19;
    int maxLines = useCompactFont ? 3 : 2;
    int lineH    = useCompactFont ? 9 : 11;

    char lines[3][25] = { "", "", "" };
    int lineCount = 0;
    const char* p = text;

    while (*p != '\0' && lineCount < maxLines) {
        while (*p == ' ') p++;
        if (*p == '\0') break;
        size_t rem = strlen(p);
        if ((int)rem <= maxChars || lineCount == maxLines - 1) {
            strncpy(lines[lineCount], p, maxChars);
            lines[lineCount][maxChars] = '\0';
            lineCount++;
            break;
        }
        int split = maxChars;
        for (int i = maxChars; i >= 6; i--) {
            if (p[i] == ' ') { split = i; break; }
        }
        strncpy(lines[lineCount], p, split);
        lines[lineCount][split] = '\0';
        lineCount++;
        p += split;
    }

    int blockH = lineCount * lineH;
    int startY = (lineCount == 3) ? 23 : 26;
    startY += slideY;

    // Animated left accent bar
    u8g2.drawBox(1, startY - 1, 2, blockH);
    u8g2.setFont(useCompactFont ? u8g2_font_5x7_tf : u8g2_font_6x10_tf);

    for (int i = 0; i < lineCount; i++) {
        u8g2.drawStr(6, startY + (useCompactFont ? 7 : 8) + i * lineH, lines[i]);
    }
}

int g_lyricMarquee = 0;
uint32_t g_lyricLastMarqueeMs = 0;

void drawLyricsApp() {
    uint32_t now = millis();
    uint32_t currentProgress = g_spotify.progressMs;
    if (g_spotify.isPlaying && g_spotify.lastUpdateMs > 0) {
        currentProgress += (now - g_spotify.lastUpdateMs);
        if (g_spotify.durationMs > 0 && currentProgress > g_spotify.durationMs) currentProgress = g_spotify.durationMs;
    }

    u8g2.clearBuffer();

    // Compact Header: Clipped Track Marquee + animated equalizer bars + Play/Pause + progress bar
    u8g2.setClipWindow(2, 0, 104, 10);
    u8g2.setFont(u8g2_font_4x6_tf);
    int htw = u8g2.getStrWidth(g_spotify.trackName);
    if (htw <= 100) {
        u8g2.drawStr(2, 7, g_spotify.trackName);
    } else {
        if (now - g_lyricLastMarqueeMs >= 45) {
            g_lyricMarquee++;
            if (g_lyricMarquee > htw + 20) g_lyricMarquee = -4;
            g_lyricLastMarqueeMs = now;
        }
        u8g2.drawStr(2 - g_lyricMarquee, 7, g_spotify.trackName);
    }
    u8g2.setMaxClipWindow();

    if (g_spotify.isPlaying) {
        for (int b = 0; b < 3; b++) {
            int bh = 2 + ((now / (110 + b * 45) + b * 2) % 5);
            u8g2.drawBox(108 + b * 3, 8 - bh, 2, bh);
        }
        u8g2.drawTriangle(121, 2, 121, 8, 126, 5);
    } else {
        u8g2.drawBox(121, 2, 2, 6);
        u8g2.drawBox(124, 2, 2, 6);
    }

    u8g2.drawHLine(0, 10, 128);
    if (g_spotify.durationMs > 0) {
        int fw = (int)(min(1.0f, (float)currentProgress / (float)g_spotify.durationMs) * 128.0f);
        if (fw > 0) u8g2.drawBox(0, 9, fw, 2);
    }

    if (g_lyricCount == 0) {
        u8g2.setFont(u8g2_font_6x10_tf);
        int sw = u8g2.getStrWidth(g_lyricsStatus);
        u8g2.drawStr((128 - sw) / 2, 38, g_lyricsStatus);
        return;
    }

    int32_t syncSigned = (int32_t)currentProgress + g_lyricOffsetMs;
    uint32_t syncMs = (syncSigned > 0) ? (uint32_t)syncSigned : 0;
    int activeIdx = -1;
    for (int i = 0; i < g_lyricCount; i++) {
        if (g_lyrics[i].ms <= syncMs) activeIdx = i;
        else break;
    }

    if (activeIdx != g_prevActiveLyricIdx) {
        g_prevActiveLyricIdx = activeIdx;
        g_lyricAnimStartMs = now;
    }
    int slideY = 0;
    uint32_t animElapsed = now - g_lyricAnimStartMs;
    if (animElapsed < 160) {
        slideY = (int)((160 - animElapsed) * 7 / 160);
    }

    // Clip lyric area so slide-in animation never overlaps header/bottom border
    u8g2.setClipWindow(0, 12, 127, 63);

    // Previous line (smaller at top)
    if (activeIdx > 0) {
        u8g2.setFont(u8g2_font_4x6_tf);
        char prevBuf[31];
        strncpy(prevBuf, g_lyrics[activeIdx - 1].text, 30);
        prevBuf[30] = '\0';
        u8g2.drawStr(6, 19 + slideY / 2, prevBuf);
    }

    // Active line (or smart gap-length indicator)
    int nextIdx = activeIdx + 1;
    if (activeIdx >= 0 && strcmp(g_lyrics[activeIdx].text, "~ ~ ~") != 0) {
        drawWrappedActiveLyric(g_lyrics[activeIdx].text, slideY);
    } else {
        uint32_t gapStart = (activeIdx < 0) ? 0 : g_lyrics[activeIdx].ms;
        uint32_t gapEnd   = (nextIdx < g_lyricCount) ? g_lyrics[nextIdx].ms : g_spotify.durationMs;
        uint32_t gapTotal = (gapEnd > gapStart) ? (gapEnd - gapStart) : 0;
        float gapProg = (gapTotal > 0)
            ? min(1.0f, max(0.0f, (float)(syncMs - gapStart) / (float)gapTotal))
            : 0.0f;

        if (g_lyricsGapAnim) {
            // 7 smooth flowing wave capsules (h >= 4 so r=2 never overflows U8g2)
            float filledPos = gapProg * 7.0f;
            for (int i = 0; i < 7; i++) {
                int bx = 24 + i * 12;
                float wave = (sinf((float)now / 260.0f - i * 0.75f) + 1.0f) * 0.5f;
                int h = 4 + (int)roundf(wave * 8.0f); // 4..12px (safe for r=2)
                if ((float)(i + 1) <= filledPos) {
                    u8g2.drawRBox(bx, 34 - h / 2, 6, h, 2);
                } else if ((float)i < filledPos) {
                    int fh = min(14, h + 2);
                    u8g2.drawRBox(bx, 34 - fh / 2, 6, fh, 2);
                } else {
                    u8g2.drawRFrame(bx, 34 - h / 2, 6, h, 2);
                }
            }
        } else {
            u8g2.setFont(u8g2_font_5x7_tf);
            int sw = u8g2.getStrWidth("~ ~ ~");
            u8g2.drawStr((128 - sw) / 2, 37, "~ ~ ~");
        }
    }

    // Next upcoming line with subtle chevron
    if (nextIdx < g_lyricCount) {
        u8g2.setFont(u8g2_font_5x7_tf);
        u8g2.drawStr(2, 62, ">");
        char nextBuf[24];
        strncpy(nextBuf, g_lyrics[nextIdx].text, 23);
        nextBuf[23] = '\0';
        u8g2.drawStr(9, 62, nextBuf);
    }
    u8g2.setMaxClipWindow();
}

// ======================================================================================
// 17. APP: TALLY COUNTER
// ======================================================================================
int32_t g_tallyCount = 0;
uint32_t g_tallyLastTapMs = 0;

void drawTallyApp() {
    u8g2.clearBuffer();
    u8g2.setFont(u8g2_font_6x10_tf);
    u8g2.drawStr(4, 9, "TALLY");
    u8g2.drawHLine(0, 12, 128);

    // Giant count number
    char countStr[12];
    snprintf(countStr, sizeof(countStr), "%ld", g_tallyCount);
    u8g2.setFont(u8g2_font_logisoso28_tf);
    int cw = u8g2.getStrWidth(countStr);
    u8g2.drawStr((128 - cw) / 2, 50, countStr);

    u8g2.setFont(u8g2_font_4x6_tf);
    u8g2.drawStr(8, 62, "Tap: +1  |  2x: Reset");
}

// ======================================================================================
// 18. APP: WEATHER (Open-Meteo)
// ======================================================================================
void drawWeatherIcon(int wc, bool isDay, int cx, int cy, uint32_t now) {
    int bob = (int)roundf(sinf((float)now / 700.0f) * 1.5f);

    if (wc == 0) {
        if (isDay) {
            // Animated rotating sun rays
            u8g2.drawDisc(cx, cy, 6);
            float baseAng = (float)now / 1800.0f;
            for (int i = 0; i < 8; i++) {
                float a = baseAng + i * (3.14159f / 4.0f);
                int x1 = cx + (int)roundf(cosf(a) * 9.0f);
                int y1 = cy + (int)roundf(sinf(a) * 9.0f);
                int x2 = cx + (int)roundf(cosf(a) * 12.5f);
                int y2 = cy + (int)roundf(sinf(a) * 12.5f);
                u8g2.drawLine(x1, y1, x2, y2);
            }
        } else {
            // Crescent moon + twinkling stars
            u8g2.drawDisc(cx - 1, cy, 8);
            u8g2.setDrawColor(0);
            u8g2.drawDisc(cx + 3, cy - 3, 7);
            u8g2.setDrawColor(1);
            if ((now / 450) % 2 == 0) u8g2.drawPixel(cx + 9, cy - 7);
            if ((now / 650) % 2 == 0) u8g2.drawPixel(cx - 11, cy - 6);
            u8g2.drawPixel(cx + 10, cy + 5);
        }
        return;
    }

    if (wc <= 2 && isDay) {
        // Sun peeking behind drifting cloud
        u8g2.drawCircle(cx + 6, cy - 6, 5);
        u8g2.drawDisc(cx + 6, cy - 6, 3);
    }

    // Cloud body (used for partly cloudy, overcast, rain, storm)
    if (wc <= 3 || wc >= 50) {
        int cyC = (wc >= 50) ? (cy - 3) : (cy + 1);
        int cxC = cx + bob;
        u8g2.drawDisc(cxC - 5, cyC, 5);
        u8g2.drawDisc(cxC + 1, cyC - 3, 6);
        u8g2.drawDisc(cxC + 7, cyC, 4);
        u8g2.drawBox(cxC - 5, cyC, 13, 5);
    }

    if (wc >= 40 && wc <= 49) {
        // Foggy mist bars
        int shift = (int)roundf(sinf((float)now / 600.0f) * 2.0f);
        u8g2.drawHLine(cx - 10 + shift, cy + 7, 20);
        u8g2.drawHLine(cx - 8 - shift, cy + 10, 16);
    } else if ((wc >= 50 && wc <= 84)) {
        // Animated falling raindrops
        int phase = (now / 140) % 6;
        for (int i = 0; i < 3; i++) {
            int rx = cx - 6 + i * 6;
            int ry = cy + 4 + ((phase + i * 2) % 6);
            u8g2.drawVLine(rx, ry, 3);
        }
    } else if (wc >= 95) {
        // Flashing lightning bolt
        if ((now / 180) % 3 != 0) {
            u8g2.drawLine(cx + 1, cy + 3, cx - 2, cy + 8);
            u8g2.drawLine(cx - 2, cy + 8, cx + 2, cy + 8);
            u8g2.drawLine(cx + 2, cy + 8, cx - 1, cy + 13);
        }
    }
}

void drawWeatherApp() {
    uint32_t now = millis();
    u8g2.clearBuffer();

    // Header: Exact locality/city + connection badge
    u8g2.setFont(u8g2_font_6x10_tf);
    u8g2.drawStr(3, 9, g_weather.locFetched ? g_weather.locName : "WEATHER");
    u8g2.setFont(u8g2_font_4x6_tf);
    if (g_spotify.isConnected) {
        u8g2.drawDisc(122, 6, 2);
        u8g2.drawStr(106, 8, "NET");
    } else {
        u8g2.drawStr(106, 8, "OFFL");
    }
    u8g2.drawHLine(0, 12, 128);

    if (!g_weather.fetched) {
        u8g2.setFont(u8g2_font_6x10_tf);
        u8g2.drawStr(18, 36, "Fetching...");
        u8g2.setFont(u8g2_font_4x6_tf);
        if (!g_wifiEnabled)              u8g2.drawStr(18, 50, "Enable Wi-Fi first");
        else if (!g_spotify.isConnected) u8g2.drawStr(24, 50, "Connecting...");
        return;
    }

    // Left zone: Animated weather icon
    drawWeatherIcon(g_weather.wmoCode, g_weather.isDay, 23, 32, now);

    // Right zone: Crisp temperature + degree ring + condition
    char tempStr[10];
    snprintf(tempStr, sizeof(tempStr), "%d", (int)roundf(g_weather.tempC));
    u8g2.setFont(u8g2_font_logisoso22_tf);
    int tx = 52;
    u8g2.drawStr(tx, 38, tempStr);
    int tw = u8g2.getStrWidth(tempStr);
    u8g2.drawCircle(tx + tw + 4, 21, 2);
    u8g2.setFont(u8g2_font_6x12_tf);
    u8g2.drawStr(tx + tw + 8, 29, "C");

    // Condition label (5x7 fits cleanly in right zone without touching bottom bar)
    const char* cond = weatherCodeToStr(g_weather.wmoCode);
    u8g2.setFont(u8g2_font_5x7_tf);
    u8g2.drawStr(52, 49, cond);

    // Bottom stats bar (3 evenly spaced columns, zero overlap)
    u8g2.drawHLine(0, 53, 128);
    u8g2.setFont(u8g2_font_4x6_tf);
    char flStr[12], hmStr[12], wdStr[12];
    snprintf(flStr, sizeof(flStr), "FL:%dC", (int)roundf(g_weather.feelsLikeC));
    snprintf(hmStr, sizeof(hmStr), "HM:%d%%", g_weather.humidity);
    snprintf(wdStr, sizeof(wdStr), "WD:%.0fk", g_weather.windKph);
    u8g2.drawStr(3,  62, flStr);
    u8g2.drawStr(46, 62, hmStr);
    u8g2.drawStr(88, 62, wdStr);
}

// ======================================================================================
// 19. APP: SPACE INVADERS LITE
// ======================================================================================
#define INV_COLS   7
#define INV_ROWS   3
#define INV_CW     16
#define INV_CH     9
#define INV_PW     10
#define INV_SPD_INIT 18  // pixels per second

struct Invader { bool alive; };
Invader g_inv[INV_ROWS][INV_COLS];
int  g_invX = 2, g_invY = 10; // top-left of grid (below HUD)
int  g_invDir = 1;            // +1 right, -1 left
int  g_invAlive = INV_ROWS * INV_COLS;
int  g_invBulletX = -1, g_invBulletY = -1; // enemy bullet
int  g_playerX = 59, g_playerDir = 1; // player ship center & sweep direction
int  g_playerBulletX = -1, g_playerBulletY = -1;
int  g_invScore = 0, g_invHighScore = 0;
bool g_invGameOver = false;
uint32_t g_invLastMoveMs = 0, g_invLastBulletMs = 0;
int  g_invBoomX = -1, g_invBoomY = -1;
uint32_t g_invBoomUntil = 0;

void initInvaders() {
    for (int r = 0; r < INV_ROWS; r++)
        for (int c = 0; c < INV_COLS; c++)
            g_inv[r][c].alive = true;
    g_invX = 2; g_invY = 10; g_invDir = 1;
    g_invAlive = INV_ROWS * INV_COLS;
    g_playerX = 59; g_playerDir = 1;
    g_playerBulletX = -1; g_playerBulletY = -1;
    g_invBulletX    = -1; g_invBulletY    = -1;
    g_invScore = 0;
    g_invGameOver = false;
    g_invBoomUntil = 0;
    g_invLastMoveMs = millis();
    g_invLastBulletMs = millis();
}

// Draw one invader sprite (8x6) at pixel position px,py
void drawInvaderSprite(int px, int py, bool alt) {
    // Row 0: antennae
    u8g2.drawPixel(px + 1, py);     u8g2.drawPixel(px + 6, py);
    // Row 1: wide body top
    u8g2.drawBox(px, py + 1, 8, 2);
    // Row 2-3: body with eye gaps
    u8g2.drawBox(px, py + 3, 8, 2);
    u8g2.setDrawColor(0);
    u8g2.drawPixel(px + 2, py + 3); u8g2.drawPixel(px + 5, py + 3);
    u8g2.setDrawColor(1);
    // Row 4: legs (alternate animation)
    if (!alt) { u8g2.drawPixel(px, py + 5); u8g2.drawPixel(px + 7, py + 5); }
    else       { u8g2.drawPixel(px + 1, py + 5); u8g2.drawPixel(px + 6, py + 5); }
}

void updateAndDrawInvaders() {
    uint32_t now = millis();
    bool alt = ((now / 400) % 2 == 0);

    if (!g_invGameOver) {
        // Auto-sweep player ship smoothly left/right (tap to shoot when lined up!)
        g_playerX += g_playerDir * 2;
        if (g_playerX >= 120) { g_playerX = 120; g_playerDir = -1; }
        else if (g_playerX <= 8) { g_playerX = 8; g_playerDir = 1; }

        // Move grid
        int speed = max(4, INV_SPD_INIT - (INV_ROWS * INV_COLS - g_invAlive) / 2);
        uint32_t moveInterval = 1000UL / speed;
        if (now - g_invLastMoveMs >= moveInterval) {
            g_invLastMoveMs = now;
            int newX = g_invX + g_invDir;
            // Find left/right extents of alive invaders
            int minCol = INV_COLS, maxCol = -1;
            for (int c = 0; c < INV_COLS; c++)
                for (int r = 0; r < INV_ROWS; r++)
                    if (g_inv[r][c].alive) { minCol = min(minCol, c); maxCol = max(maxCol, c); break; }
            int leftEdge  = newX + minCol * INV_CW;
            int rightEdge = newX + maxCol * INV_CW + 8;
            if (leftEdge < 0 || rightEdge > 127) {
                g_invDir = -g_invDir;
                g_invY += 4;
            } else {
                g_invX = newX;
            }
            // Check if invaders reached the player row
            int maxRow = 0;
            for (int r = INV_ROWS - 1; r >= 0; r--)
                for (int c = 0; c < INV_COLS; c++)
                    if (g_inv[r][c].alive) { maxRow = r; goto foundMaxRow; }
            foundMaxRow:;
            if (g_invY + maxRow * INV_CH + INV_CH > 54) { g_invGameOver = true; soundHit(); }
        }

        // Enemy random bullet (every 1.5-3s, from random bottom-alive invader)
        if (g_invBulletY < 0 && now - g_invLastBulletMs > (uint32_t)random(1500, 3000)) {
            g_invLastBulletMs = now;
            // Pick a random column with any alive invader
            int col = random(0, INV_COLS);
            for (int attempt = 0; attempt < INV_COLS; attempt++) {
                col = (col + 1) % INV_COLS;
                for (int r = INV_ROWS - 1; r >= 0; r--) {
                    if (g_inv[r][col].alive) {
                        g_invBulletX = g_invX + col * INV_CW + 4;
                        g_invBulletY = g_invY + r * INV_CH + INV_CH;
                        goto bulletFired;
                    }
                }
            }
            bulletFired:;
        }

        // Move player bullet up
        if (g_playerBulletY >= 0) {
            g_playerBulletY -= 4;
            if (g_playerBulletY < 0) { g_playerBulletX = -1; g_playerBulletY = -1; }
            else {
                // Check hit on invaders
                for (int r = 0; r < INV_ROWS && g_playerBulletY >= 0; r++) {
                    for (int c = 0; c < INV_COLS; c++) {
                        if (!g_inv[r][c].alive) continue;
                        int ix = g_invX + c * INV_CW, iy = g_invY + r * INV_CH;
                        if (g_playerBulletX >= ix && g_playerBulletX <= ix + 8 &&
                            g_playerBulletY >= iy && g_playerBulletY <= iy + 6) {
                            g_inv[r][c].alive = false;
                            g_invAlive--;
                            g_invScore += (3 - r) * 10;
                            if (g_invScore > g_invHighScore) g_invHighScore = g_invScore;
                            g_invBoomX = ix + 4; g_invBoomY = iy + 3; g_invBoomUntil = now + 180;
                            g_playerBulletX = -1; g_playerBulletY = -1;
                            soundCoin();
                            if (g_invAlive == 0) { g_invGameOver = true; soundAlarm(); }
                            break;
                        }
                    }
                }
            }
        }

        // Move enemy bullet down
        if (g_invBulletY >= 0) {
            g_invBulletY += 3;
            if (g_invBulletY > 56) { g_invBulletX = -1; g_invBulletY = -1; }
            else if (abs(g_invBulletX - g_playerX) < 6 && g_invBulletY >= 54) {
                g_invGameOver = true; soundHit();
            }
        }
    }

    // --- Draw ---
    u8g2.clearBuffer();

    // Subtle twinkling starfield
    const uint8_t sx[] = { 12, 34, 58, 84, 108, 22, 70, 118 };
    const uint8_t sy[] = { 14, 28, 12, 34, 18, 44, 48, 40 };
    for (int i = 0; i < 8; i++) {
        if (((now / (280 + i * 70)) + i) % 3 != 0) u8g2.drawPixel(sx[i], sy[i]);
    }

    // HUD
    u8g2.setFont(u8g2_font_4x6_tf);
    char hstr[22];
    snprintf(hstr, sizeof(hstr), "%04d  HI:%04d", g_invScore, g_invHighScore);
    u8g2.drawStr(2, 7, hstr);

    // Invaders
    for (int r = 0; r < INV_ROWS; r++) {
        for (int c = 0; c < INV_COLS; c++) {
            if (!g_inv[r][c].alive) continue;
            int px = g_invX + c * INV_CW;
            int py = g_invY + r * INV_CH;
            if (px >= 0 && px < 120 && py >= 0 && py < 56)
                drawInvaderSprite(px, py, alt);
        }
    }

    // Alien hit explosion burst
    if (now < g_invBoomUntil) {
        u8g2.drawLine(g_invBoomX - 4, g_invBoomY - 4, g_invBoomX + 4, g_invBoomY + 4);
        u8g2.drawLine(g_invBoomX + 4, g_invBoomY - 4, g_invBoomX - 4, g_invBoomY + 4);
    }

    // Player bullets
    if (g_playerBulletY >= 0) u8g2.drawVLine(g_playerBulletX, g_playerBulletY, 4);

    // Enemy bullet
    if (g_invBulletY >= 0) {
        u8g2.drawPixel(g_invBulletX, g_invBulletY);
        u8g2.drawPixel(g_invBulletX, g_invBulletY + 2);
    }

    // Player ship + animated thruster flicker
    int px = g_playerX;
    u8g2.drawBox(px - 4, 55, 9, 3);
    u8g2.drawBox(px - 1, 53, 3, 2);
    if (!g_invGameOver && ((now / 70) % 2 == 0)) {
        u8g2.drawPixel(px - 2, 58);
        u8g2.drawPixel(px + 2, 58);
    }

    // Ground line
    u8g2.drawHLine(0, 59, 128);

    if (g_invGameOver) {
        bool won = (g_invAlive == 0);
        u8g2.drawRBox(14, 20, 100, 28, 4);
        u8g2.setDrawColor(0);
        u8g2.setFont(u8g2_font_6x10_tf);
        u8g2.drawStr(32, 32, won ? "YOU WIN!" : "GAME OVER");
        u8g2.setFont(u8g2_font_4x6_tf);
        u8g2.drawStr(34, 42, "TAP TO RETRY");
        u8g2.setDrawColor(1);
    }
}

// ======================================================================================
// 19b. APP: GALLERY (Sub-menu + White Carnation + Lo-Fi Study Loop)
// ======================================================================================
const char* GALLERY_NAMES[] = { "White Carnation", "Lo-Fi Study" };
const int GALLERY_COUNT = 2;
int  g_galleryIndex = 0;
bool g_galleryInMenu = true;
bool g_galleryShowCaption = false;

void drawGalleryApp() {
    uint32_t now = millis();
    u8g2.clearBuffer();

    if (g_galleryInMenu) {
        u8g2.setFont(u8g2_font_5x7_tf);
        u8g2.drawStr(4, 8, "GALLERY");
        u8g2.setFont(u8g2_font_4x6_tf);
        u8g2.drawStr(74, 8, "2x:Open");
        u8g2.drawHLine(0, 11, 128);

        for (int i = 0; i < GALLERY_COUNT; i++) {
            int y = 29 + i * 18;
            bool sel = (i == g_galleryIndex);
            if (sel) {
                u8g2.drawRBox(6, y - 10, 116, 15, 4);
                u8g2.setDrawColor(0);
                u8g2.setFont(u8g2_font_6x10_tf);
                u8g2.drawStr(14, y + 1, GALLERY_NAMES[i]);
                u8g2.drawStr(110, y + 1, ">");
                u8g2.setDrawColor(1);
            } else {
                u8g2.setFont(u8g2_font_6x10_tf);
                u8g2.drawStr(14, y + 1, GALLERY_NAMES[i]);
            }
        }
        return;
    }

    if (g_galleryIndex == 0) {
        // Slow, gentle wind motion (to and fro)
        int sway = (int)roundf(sinf((float)now / 1400.0f) * 3.0f);
        int fx = 35 + sway;
        int fy = 1;

        u8g2.drawLine(64, 63, 64 + sway, 55);
        u8g2.drawLine(64 + sway / 2, 60, 56 + sway / 2, 56);
        u8g2.drawLine(64 + sway / 2, 61, 72 + sway / 2, 57);
        u8g2.drawXBM(fx, fy, 58, 58, flower_xbm);
    } else {
        // Lo-Fi Study Loop (BoyWithUke)
        u8g2.drawXBM(0, 0, 128, 64, study_bg_xbm);

        // Drifting cloud inside window
        int clX = 22 + ((now / 180) % 34);
        u8g2.drawHLine(clX, 6, 8);
        u8g2.drawHLine(clX + 2, 5, 4);

        // Sleek glowing "O" mask eye (blinks gently)
        bool blink = ((now % 4200) < 140);
        if (blink) {
            u8g2.drawHLine(64, 27, 6);
        } else {
            u8g2.drawCircle(67, 27, 2);
            u8g2.drawCircle(67, 27, 3);
        }

        // Connected moving hand + wrist sleeve + pencil writing on notebook
        int dx = (int)roundf(sinf((float)now / 260.0f) * 3.0f);
        int dy = (((now / 150) % 2 == 0) ? 0 : -1);
        int hx = 52 + dx;
        int hy = 54 + dy;

        // Sleeve bridge from cuff (63,56) to hand
        u8g2.drawLine(63, 53, hx + 4, hy - 2);
        u8g2.drawLine(62, 58, hx + 4, hy + 2);
        // Hand gripping the pencil
        u8g2.drawDisc(hx, hy, 3);
        // Pencil held directly inside the hand
        u8g2.drawLine(hx - 4, hy + 3, hx + 3, hy - 9);
        u8g2.drawLine(hx - 3, hy + 3, hx + 4, hy - 9);

        // Rising animated steam wisps from mug
        int stOff1 = (now / 220) % 6;
        int stOff2 = ((now / 220) + 3) % 6;
        u8g2.drawPixel(8 + (((now / 300) % 2) == 0 ? 0 : 1), 49 - stOff1);
        u8g2.drawPixel(9, 47 - stOff1);
        u8g2.drawPixel(12 - (((now / 320) % 2) == 0 ? 0 : 1), 49 - stOff2);
        u8g2.drawPixel(11, 47 - stOff2);
    }

    if (g_galleryShowCaption) {
        const char* cap = GALLERY_NAMES[g_galleryIndex];
        u8g2.setFont(u8g2_font_4x6_tf);
        int cw = u8g2.getStrWidth(cap);
        int cx = (128 - cw) / 2;
        u8g2.setDrawColor(0); u8g2.drawRBox(cx - 5, 51, cw + 10, 12, 2);
        u8g2.setDrawColor(1); u8g2.drawRFrame(cx - 5, 51, cw + 10, 12, 2);
        u8g2.drawStr(cx, 59, cap);
    }
}

// ======================================================================================
// 20. GLOBAL EXIT OVERLAY & UNIFIED INPUT HANDLER
// ======================================================================================
void drawGlobalExitOverlay() {
    if (g_holdExitProgress > 0.05f && g_currentApp != APP_MENU) {
        int pw = 76, ph = 12, px = 26, py = 2;
        u8g2.setDrawColor(0); u8g2.drawRBox(px - 1, py - 1, pw + 2, ph + 2, 2);
        u8g2.setDrawColor(1); u8g2.drawRFrame(px, py, pw, ph, 2);
        int fillW = (int)(g_holdExitProgress * (pw - 2));
        if (fillW > 0) u8g2.drawBox(px + 1, py + 1, fillW, ph - 2);
        u8g2.setFont(u8g2_font_4x6_tf); u8g2.setDrawColor(2);
        u8g2.drawStr(px + 13, py + 8, "HOLD TO EXIT");
        u8g2.setDrawColor(1);
    }
}

void triggerSpotifyCmd(int cmd, const char* toastMsg) {
    soundTick();
    if (cmd == CMD_PLAY || cmd == CMD_PAUSE) {
        portENTER_CRITICAL(&stateMutex);
        g_spotify.isPlaying = (cmd == CMD_PLAY);
        g_spotify.lastUpdateMs = millis();
        portEXIT_CRITICAL(&stateMutex);
        showToast(g_spotify.isPlaying ? "PLAY >" : "PAUSE ||");
    } else {
        showToast(toastMsg);
        portENTER_CRITICAL(&stateMutex);
        strncpy(g_spotify.trackName, "Skipping...", sizeof(g_spotify.trackName));
        g_spotify.progressMs = 0;
        portEXIT_CRITICAL(&stateMutex);
    }
    g_pendingCommand = (PlayerCommand)cmd;
    if (g_spotifyTaskHandle) xTaskNotifyGive(g_spotifyTaskHandle);
}

void handleTouchEvents() {
    bool rawTouch = (digitalRead(PIN_TOUCH) == HIGH);
    uint32_t now = millis();

    if (rawTouch && !g_touchHeld) {
        if (now - g_touchUpMs > DEBOUNCE_MS) {
            bool wasSleeping = g_screenSleeping;
            wakeScreen();
            g_touchHeld = true;
            g_touchDownMs = now;
            g_exitTriggered = false;
            if (wasSleeping) {
                g_exitTriggered = true; // Consume wake tap so it doesn't accidentally trigger action
                return;
            }

            if (g_currentApp == APP_FLAPPY) {
                if (flappyGameOver) { initFlappy(); soundSelect(); }
                else { flappyV = -3.4f; soundJump(); }
            } else if (g_currentApp == APP_DINO) {
                if (dinoGameOver) { initDino(); soundSelect(); }
                else if (!dinoInAir) { dinoInAir = true; dinoV = -4.6f; soundJump(); }
            } else if (g_currentApp == APP_INVADERS) {
                if (g_invGameOver) { initInvaders(); soundSelect(); }
                else if (g_playerBulletY < 0) {
                    g_playerBulletX = g_playerX;
                    g_playerBulletY = 52;
                    soundJump();
                }
            }
        }
    } else if (rawTouch && g_touchHeld) {
        wakeScreen();
        uint32_t holdDuration = now - g_touchDownMs;

        if (g_currentApp == APP_BUDDY) {
            if (!g_exitTriggered && holdDuration >= HOLD_ENTER_MS) {
                g_exitTriggered = true; g_tapCount = 0;
                soundSelect();
                switchApp(APP_MENU);
            }
        } else if (g_currentApp != APP_MENU) {
            if (holdDuration >= 380) {
                g_holdExitProgress = min(1.0f, (float)(holdDuration - 380) / (float)(GLOBAL_EXIT_MS - 380));
            }
            if (!g_exitTriggered && holdDuration >= GLOBAL_EXIT_MS) {
                g_exitTriggered = true; g_holdExitProgress = 0.0f; g_tapCount = 0;
                soundExit();
                switchApp(APP_MENU);
            }
        }
    } else if (!rawTouch && g_touchHeld) {
        g_touchHeld = false;
        g_touchUpMs = now;
        g_holdExitProgress = 0.0f;
        uint32_t holdDuration = g_touchUpMs - g_touchDownMs;

        if (g_currentApp == APP_FLAPPY || g_currentApp == APP_DINO || g_currentApp == APP_INVADERS) {
            g_tapCount = 0;
            return;
        }

        if (!g_exitTriggered && holdDuration > DEBOUNCE_MS) {
            if (g_currentApp == APP_MENU && holdDuration >= HOLD_ENTER_MS) {
                soundSelect();
                switchApp((AppId)g_selectedMenuIndex);
                if (g_currentApp == APP_FLAPPY)   initFlappy();
                if (g_currentApp == APP_DINO)     initDino();
                if (g_currentApp == APP_INVADERS) initInvaders();
                if (g_currentApp == APP_GALLERY)  { g_galleryInMenu = true; g_galleryShowCaption = false; }
                if ((g_currentApp == APP_SPOTIFY || g_currentApp == APP_DESK || g_currentApp == APP_WEATHER || g_currentApp == APP_LYRICS) && g_spotifyTaskHandle) {
                    xTaskNotifyGive(g_spotifyTaskHandle);
                }
                g_tapCount = 0;
                return;
            }
            g_tapCount++;
        }
    }

    if (g_tapCount > 0 && !g_touchHeld && !g_exitTriggered) {
        if (now - g_touchUpMs >= TAP_WINDOW_MS) {
            int taps = g_tapCount;
            g_tapCount = 0;

            if (g_currentApp == APP_MENU) {
                soundTick();
                if (taps == 1) {
                    g_selectedMenuIndex++;
                    if (g_selectedMenuIndex > TOTAL_MENU_ITEMS) g_selectedMenuIndex = 1;
                } else {
                    g_selectedMenuIndex--;
                    if (g_selectedMenuIndex < 1) g_selectedMenuIndex = TOTAL_MENU_ITEMS;
                }
            }
            else if (g_currentApp == APP_BUDDY) {
                if (taps == 1) {
                    g_happyCycle = (g_happyCycle % 4) + 1;
                    faceMood = g_happyCycle;
                    faceReactionUntil = now + 1800;
                    playTone(1800, 35); delay(12); playTone(2600, 50);
                } else if (taps == 2) {
                    faceMood = 5; faceReactionUntil = now + 1800;
                    for (int f = 900; f > 300; f -= 100) playTone(f, 20);
                } else {
                    soundSelect();
                    switchApp(APP_DESK);
                    if (g_spotifyTaskHandle) xTaskNotifyGive(g_spotifyTaskHandle);
                }
            }
            else if (g_currentApp == APP_SPOTIFY || g_currentApp == APP_DESK || g_currentApp == APP_LYRICS) {
                if (taps == 1) {
                    triggerSpotifyCmd(g_spotify.isPlaying ? CMD_PAUSE : CMD_PLAY, "");
                } else if (taps == 2) {
                    triggerSpotifyCmd(CMD_NEXT, ">> NEXT >>");
                } else {
                    soundSelect();
                    switchApp(g_currentApp == APP_LYRICS ? APP_SPOTIFY : APP_LYRICS);
                    if (g_spotifyTaskHandle) xTaskNotifyGive(g_spotifyTaskHandle);
                }
            }
            else if (g_currentApp == APP_TIMER) {
                if (taps == 1) {
                    soundTick();
                    g_timerLastTickMs = millis();
                    g_timerRunning = !g_timerRunning;
                } else {
                    soundSelect();
                    if (g_timerElapsedMs > 0 && !g_timerRunning) g_timerElapsedMs = 0;
                    else { g_timerIsPomodoro = !g_timerIsPomodoro; g_timerRunning = false; g_timerElapsedMs = 0; }
                }
            }
            else if (g_currentApp == APP_DICE) {
                if (taps == 1) {
                    g_rollAnimUntil = now + 450;
                    g_rollResult = g_isCoinMode ? (int)random(0, 2) : (int)random(1, 7);
                    soundCoin();
                } else {
                    g_isCoinMode = !g_isCoinMode;
                    soundSelect();
                }
            }
            else if (g_currentApp == APP_TALLY) {
                if (taps == 1) {
                    g_tallyCount++;
                    soundTick();
                } else {
                    g_tallyCount = 0;
                    soundSelect();
                }
            }
            else if (g_currentApp == APP_WEATHER) {
                if (taps == 1) {
                    soundTick();
                    g_weather.lastFetchMs = 0;
                    g_weather.fetched = false;
                    g_weather.locFetched = false;
                    if (g_spotifyTaskHandle) xTaskNotifyGive(g_spotifyTaskHandle);
                }
            }
            else if (g_currentApp == APP_GALLERY) {
                if (g_galleryInMenu) {
                    if (taps == 1) {
                        soundTick();
                        g_galleryIndex = (g_galleryIndex + 1) % GALLERY_COUNT;
                    } else {
                        soundSelect();
                        g_galleryInMenu = false;
                        g_galleryShowCaption = false;
                    }
                } else {
                    if (taps == 1) {
                        soundTick();
                        g_galleryShowCaption = !g_galleryShowCaption;
                    } else {
                        soundExit();
                        g_galleryInMenu = true;
                        g_galleryShowCaption = false;
                    }
                }
            }
            else if (g_currentApp == APP_OWNER) {
                if (taps == 1) {
                    soundTick();
                    g_ownerShowQR = !g_ownerShowQR;
                }
            }
            else if (g_currentApp == APP_SETTINGS) {
                soundTick();
                if (taps == 1) {
                    if (g_settingsCursor == 0) {
                        g_brightnessLevel = (g_brightnessLevel + 1) % 3;
                        u8g2.setContrast(CONTRAST_VALUES[g_brightnessLevel]);
                        prefs.putInt("bright", g_brightnessLevel);
                    } else if (g_settingsCursor == 1) {
                        g_soundEnabled = !g_soundEnabled;
                        prefs.putBool("sound", g_soundEnabled);
                    } else if (g_settingsCursor == 2) {
                        g_use12Hour = !g_use12Hour;
                        prefs.putBool("h12", g_use12Hour);
                    } else if (g_settingsCursor == 3) {
                        g_autoDimIdx = (g_autoDimIdx + 1) % 3;
                        g_autoDimSec = AUTO_DIM_OPTS[g_autoDimIdx];
                        prefs.putInt("autodim", g_autoDimIdx);
                    } else if (g_settingsCursor == 4) {
                        setWifiPower(!g_wifiEnabled);
                        prefs.putBool("wifi", g_wifiEnabled);
                        if (g_spotifyTaskHandle) xTaskNotifyGive(g_spotifyTaskHandle);
                    } else if (g_settingsCursor == 5) {
                        g_lyricsGapAnim = !g_lyricsGapAnim;
                        prefs.putBool("gapAnim", g_lyricsGapAnim);
                    } else if (g_settingsCursor == 6) {
                        g_lyricOffsetMs += 250;
                        if (g_lyricOffsetMs > 1000) g_lyricOffsetMs = -1000;
                        prefs.putInt("lyricOff", g_lyricOffsetMs);
                    }
                } else {
                    g_settingsCursor = (g_settingsCursor + 1) % SETTINGS_COUNT;
                }
            }
        }
    }
}

// ======================================================================================
// 18. SETUP & MAIN LOOP
// ======================================================================================
void setup() {
    Serial.begin(115200);
    delay(250);

    // Disable unused Bluetooth controller to free RAM & power
    btStop();

    prefs.begin("keychain", false);
    g_brightnessLevel = prefs.getInt("bright", 2);
    g_soundEnabled    = prefs.getBool("sound", true);
    g_wifiEnabled     = prefs.getBool("wifi", true);
    g_use12Hour       = prefs.getBool("h12", false);
    g_autoDimIdx      = prefs.getInt("autodim", 0);
    g_autoDimSec      = AUTO_DIM_OPTS[g_autoDimIdx % 3];
    g_lyricsGapAnim   = prefs.getBool("gapAnim", true);
    g_lyricOffsetMs   = prefs.getInt("lyricOff", 450);

    pinMode(PIN_TOUCH, INPUT);
    pinMode(PIN_PIEZO_A, OUTPUT);
    pinMode(PIN_PIEZO_B, OUTPUT);
    digitalWrite(PIN_PIEZO_A, LOW);
    digitalWrite(PIN_PIEZO_B, LOW);

    Wire.begin(PIN_SDA, PIN_SCL);
    Wire.setClock(800000);
    u8g2.setBusClock(800000);
    u8g2.begin();
    u8g2.setContrast(CONTRAST_VALUES[g_brightnessLevel]);

    playTone(1800, 35); delay(15); playTone(2400, 60);

    wifiMulti.addAP(WIFI_SSID_1, WIFI_PASS_1);
    wifiMulti.addAP(WIFI_SSID_2, WIFI_PASS_2);

    setWifiPower(g_wifiEnabled);

    g_lastActivityMs = millis();

    xTaskCreate(
        spotifyBackgroundTask,
        "SpotifyWorker",
        12288,
        NULL,
        1,
        &g_spotifyTaskHandle
    );
}

void loop() {
    handleTouchEvents();

    // Auto-Off screen saver check (disabled during games)
    if (g_autoDimSec > 0 && !g_screenSleeping &&
        g_currentApp != APP_FLAPPY && g_currentApp != APP_DINO && g_currentApp != APP_INVADERS) {
        if (millis() - g_lastActivityMs >= (uint32_t)g_autoDimSec * 1000UL) {
            g_screenSleeping = true;
            u8g2.setPowerSave(1);
        }
    }

    if (g_screenSleeping) {
        delay(30);
        return;
    }

    static uint32_t lastRenderMs = 0;
    const uint32_t frameInterval = (g_currentApp == APP_FLAPPY || g_currentApp == APP_DINO || g_currentApp == APP_INVADERS) ? 30 : 16;

    if (millis() - lastRenderMs >= frameInterval) {
        lastRenderMs = millis();

        switch (g_currentApp) {
            case APP_MENU:     drawMainMenu();          break;
            case APP_BUDDY:    drawBuddyApp();          break;
            case APP_DESK:     drawDeskApp();           break;
            case APP_SPOTIFY:  drawSpotifyApp();        break;
            case APP_LYRICS:   drawLyricsApp();         break;
            case APP_CLOCK:    drawClockApp();          break;
            case APP_TIMER:    drawTimerApp();          break;
            case APP_BREATHE:  drawBreatheApp();        break;
            case APP_DICE:     drawDiceApp();           break;
            case APP_FLAPPY:   updateAndDrawFlappy();   break;
            case APP_DINO:     updateAndDrawDino();     break;
            case APP_INVADERS: updateAndDrawInvaders(); break;
            case APP_TALLY:    drawTallyApp();          break;
            case APP_WEATHER:  drawWeatherApp();        break;
            case APP_GALLERY:  drawGalleryApp();        break;
            case APP_OWNER:    drawOwnerApp();          break;
            case APP_SETTINGS: drawSettingsApp();       break;
            default:           drawBuddyApp();          break;
        }

        drawGlobalExitOverlay();
        u8g2.sendBuffer();
    }
}
