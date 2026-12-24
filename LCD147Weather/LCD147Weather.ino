#include <Arduino_DataBus.h>
#include <Arduino_G.h>
#include <Arduino_GFX.h>
#include <Arduino_GFX_Library.h>
#include <Arduino_OLED.h>
#include <Arduino_TFT.h>
#include <Arduino_TFT_18bit.h>
#include <YCbCr2RGB.h>
#include <gfxfont.h>

#include <Adafruit_GFX.h>
#include <Adafruit_GrayOLED.h>
#include <Adafruit_SPITFT.h>
#include <Adafruit_SPITFT_Macros.h>
#include <gfxfont.h>

#include <Adafruit_GFX.h>
#include <Adafruit_GrayOLED.h>
#include <Adafruit_SPITFT.h>
#include <Adafruit_SPITFT_Macros.h>
#include <gfxfont.h>

/*
  WiFi Weather Display — Waveshare ESP32-S3-LCD-1.47 (built-in ST7789 172x320)

  Rewritten from the SSD1327 OLED example:
   - Display : ST7789 172x320 IPS over 4-wire SPI (on-board panel, no wiring needed)
   - Graphics: Arduino_GFX_Library ("GFX Library for Arduino" by moononournation)
   - JSON    : ArduinoJson (v7)
   - API     : OpenWeatherMap (https://openweathermap.org/)

  Board settings (Tools menu):
   - Board            : ESP32S3 Dev Module
   - Flash Size       : 16MB (64Mb)
   - PSRAM            : OPI PSRAM (or "Enabled" for QSPI modules)
   - USB CDC On Boot  : Enabled
   - Partition Scheme : Default 4MB with spiffs (or any)

  Libraries to install:
   - "GFX Library for Arduino"  (moononournation)
   - "ArduinoJson"              (Benoit Blanchon, v7.x)
*/

#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Arduino_GFX_Library.h>
#include <time.h>
#include "arduino_secrets.h"

/* ======================= USER CONFIGURATION ======================= */
// Set the SECRET_ values in arduino_secrets.h, not here
static const char* WIFI_SSID = SECRET_SSID;
static const char* WIFI_PASS = SECRET_PASS;

// OpenWeatherMap key -> https://home.openweathermap.org/api_keys
static const char* API_KEY  = SECRET_API_KEY;

// City and time zone also live in arduino_secrets.h, to keep your location private
static const char* LOCATION = SECRET_LOCATION;

static const bool  USE_METRIC = true;              // false -> Fahrenheit / mph
static const char* TZ_INFO    = SECRET_TZ;

static const uint32_t UPDATE_INTERVAL_MS = 30UL * 60UL * 1000UL;  // 30 min
static const uint32_t WIFI_TIMEOUT_MS    = 20UL * 1000UL;
/* ================================================================== */

/* ============== DISPLAY PINS — ESP32-S3-LCD-1.47 ================== */
/* These match Waveshare's ESP32-S3-LCD-1.47 demo (pin_config.h).     */
/* If your board revision differs, verify against the schematic or    */
/* override from build flags, e.g. -DLCD_SCLK=40                      */
#ifndef LCD_SCLK
#define LCD_SCLK 40
#endif
#ifndef LCD_MOSI
#define LCD_MOSI 45
#endif
#ifndef LCD_CS
#define LCD_CS   42
#endif
#ifndef LCD_DC
#define LCD_DC   41
#endif
#ifndef LCD_RST
#define LCD_RST  39
#endif
#ifndef LCD_BL
#define LCD_BL   48
#endif
/* ================================================================== */

// 172x320 ST7789 inside a 240x320 GRAM -> 34 px x-offset both sides
Arduino_DataBus* bus = new Arduino_ESP32SPI(
    LCD_DC, LCD_CS, LCD_SCLK, LCD_MOSI, GFX_NOT_DEFINED /* MISO not needed */);
Arduino_GFX* gfx = new Arduino_ST7789(
    bus, LCD_RST, /*rotation=*/0, /*ips=*/true,
    /*w=*/172, /*h=*/320,
    /*r0=*/34, /*r1=*/0, /*r2=*/34, /*r3=*/0);

/* ============================ COLORS ============================== */
static const uint16_t COL_BG     = 0x0861;  // dark slate
static const uint16_t COL_PANEL  = 0x18E3;  // slightly lighter panel
static const uint16_t COL_WHITE  = 0xFFFF;
static const uint16_t COL_DIM    = 0x8C71;
static const uint16_t COL_ACCENT = 0x07FF;  // cyan
static const uint16_t COL_WARM   = 0xFD20;  // orange
static const uint16_t COL_RED    = 0xF9A6;

/* ============================ DATA ================================ */
struct Weather {
  String city     = "-";
  String main     = "-";
  String desc     = "-";
  float  temp     = 0.0f;
  float  feels    = 0.0f;
  int    humidity = 0;
  float  wind     = 0.0f;
  int    pressure = 0;
  int    clouds   = 0;
};

/* ========================= PROTOTYPES ============================= */
void initDisplay();
void connectWiFi();
bool updateWeather();
void drawWeather(const Weather& w);
void showMessage(const String& title, const String& l1, const String& l2 = "", const String& l3 = "");
void showError(const String& title, const String& detail);
void drawCentered(const String& s, int16_t y, uint8_t size, uint16_t color);
void drawRight(const String& s, int16_t y, uint8_t size, uint16_t color, int16_t rightX);
void drawRow(int16_t y, const String& label, const String& value);
String unitTemp();
String timeString();

/* ============================ SETUP =============================== */
void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\nESP32-S3-LCD-1.47 Weather Display");

  initDisplay();

  showMessage("WEATHER", "Connecting to WiFi...", WIFI_SSID);
  connectWiFi();

  if (WiFi.status() == WL_CONNECTED) {
    configTzTime(TZ_INFO, "pool.ntp.org", "time.nist.gov");
    updateWeather();
  }
}

/* ============================ LOOP ================================ */
void loop() {
  static uint32_t lastAttempt = 0;

  if (millis() - lastAttempt >= UPDATE_INTERVAL_MS) {
    lastAttempt = millis();

    if (WiFi.status() != WL_CONNECTED) {
      showMessage("WIFI", "Reconnecting...", WIFI_SSID);
      connectWiFi();
    }
    if (WiFi.status() == WL_CONNECTED) {
      updateWeather();
    } else {
      showError("WiFi down", "Check SSID / password");
    }
  }
  delay(20);
}

/* ========================= DISPLAY INIT =========================== */
void initDisplay() {
  if (!gfx->begin()) {
    Serial.println("ERROR: gfx->begin() failed!");
  }
  gfx->fillScreen(COL_BG);

  pinMode(LCD_BL, OUTPUT);
  digitalWrite(LCD_BL, HIGH);   // backlight on (active high on this board)

  Serial.printf("Display ready: %dx%d\n", gfx->width(), gfx->height());
}

/* ============================ HELPERS ============================= */
void drawCentered(const String& s, int16_t y, uint8_t size, uint16_t color) {
  gfx->setTextSize(size);
  gfx->setTextColor(color);
  int16_t w = (int16_t)s.length() * 6 * size;
  int16_t x = (gfx->width() - w) / 2;
  if (x < 4) x = 4;
  gfx->setCursor(x, y);
  gfx->print(s);
}

void drawRight(const String& s, int16_t y, uint8_t size, uint16_t color, int16_t rightX) {
  gfx->setTextSize(size);
  gfx->setTextColor(color);
  int16_t w = (int16_t)s.length() * 6 * size;
  gfx->setCursor(rightX - w, y);
  gfx->print(s);
}

void drawRow(int16_t y, const String& label, const String& value) {
  gfx->setTextSize(2);
  gfx->setTextColor(COL_DIM);
  gfx->setCursor(16, y);
  gfx->print(label);
  drawRight(value, y, 2, COL_WHITE, (int16_t)gfx->width() - 16);
}

String unitTemp() { return USE_METRIC ? "C" : "F"; }

String timeString() {
  time_t now = time(nullptr);
  if (now < 1600000000) return "--:--";  // NTP not synced yet
  struct tm t;
  localtime_r(&now, &t);
  char buf[16];
  strftime(buf, sizeof(buf), "%H:%M", &t);
  return String(buf);
}

/* ========================= STATUS SCREENS ========================= */
void showMessage(const String& title, const String& l1, const String& l2, const String& l3) {
  gfx->fillScreen(COL_BG);
  gfx->fillRect(0, 0, gfx->width(), 6, COL_ACCENT);

  drawCentered(title, 96, 3, COL_ACCENT);
  if (l1.length()) drawCentered(l1, 150, 2, COL_WHITE);
  if (l2.length()) drawCentered(l2, 182, 2, COL_WARM);
  if (l3.length()) drawCentered(l3, 214, 1, COL_DIM);
}

void showError(const String& title, const String& detail) {
  gfx->fillScreen(COL_BG);
  gfx->fillRect(0, 0, gfx->width(), 6, COL_RED);

  drawCentered("WEATHER ERROR", 92, 2, COL_RED);
  drawCentered(title, 132, 2, COL_WHITE);

  // naive wrapping for the detail line (size 1 -> ~28 chars per line)
  String d = detail;
  for (uint8_t i = 0; i < 3 && d.length() > 0; i++) {
    drawCentered(d.substring(0, 26), 168 + i * 14, 1, COL_DIM);
    d = (d.length() > 26) ? d.substring(26) : "";
  }

  drawCentered("Retry in " + String(UPDATE_INTERVAL_MS / 60000UL) + " min", 240, 1, COL_DIM);

  Serial.printf("Displayed error: %s | %s\n", title.c_str(), detail.c_str());
}

/* ============================ WIFI ================================ */
void connectWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.persistent(false);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  Serial.print("Connecting to WiFi");

  uint32_t t0 = millis();
  uint8_t dots = 0;

  while (WiFi.status() != WL_CONNECTED && millis() - t0 < WIFI_TIMEOUT_MS) {
    delay(300);
    Serial.print(".");

    gfx->fillRect(0, 246, gfx->width(), 24, COL_BG);
    String d;
    for (uint8_t i = 0; i < (dots % 4) + 1; i++) d += ".";
    drawCentered(d, 246, 2, COL_DIM);
    dots++;
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("Connected, IP: ");
    Serial.println(WiFi.localIP());

    gfx->fillScreen(COL_BG);
    gfx->fillRect(0, 0, gfx->width(), 6, COL_ACCENT);
    drawCentered("WIFI OK", 110, 3, COL_ACCENT);
    drawCentered(WiFi.SSID(), 160, 2, COL_WHITE);
    drawCentered(WiFi.localIP().toString(), 190, 2, COL_WARM);
    delay(1500);
  } else {
    Serial.println("WiFi connect timed out");
    showError("WiFi failed", String("Cannot join ") + WIFI_SSID);
    delay(2000);
  }
}

/* ========================= WEATHER FETCH ========================== */
bool updateWeather() {
  showMessage("WEATHER", "Fetching data...", LOCATION);

  String url = "http://api.openweathermap.org/data/2.5/weather?appid=";
  url += API_KEY;
  url += "&q=";
  url += LOCATION;
  url += USE_METRIC ? "&units=metric" : "&units=imperial";

  Serial.print("GET ");
  Serial.println(url);

  HTTPClient http;
  http.setConnectTimeout(8000);
  http.setTimeout(10000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);

  if (!http.begin(url)) {
    showError("HTTP begin failed", "Bad URL");
    return false;
  }

  int code = http.GET();

  if (code != HTTP_CODE_OK) {
    String detail = (code > 0) ? ("HTTP " + String(code)) : http.errorToString(code);
    if (code > 0) {
      Serial.println("API body: " + http.getString());
    }
    http.end();
    Serial.printf("Request failed: %s\n", detail.c_str());
    showError("Request failed", detail);
    return false;
  }

  String payload = http.getString();
  http.end();

  Serial.println("API response:");
  Serial.println(payload);

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, payload);
  if (err) {
    Serial.printf("deserializeJson failed: %s\n", err.c_str());
    showError("JSON parse error", err.c_str());
    return false;
  }

  if (doc["main"].isNull()) {
    const char* msg = doc["message"] | "unknown error";
    showError("API error", String(msg));
    return false;
  }

  Weather w;
  w.city     = (const char*)(doc["name"]                    | "Unknown");
  w.main     = (const char*)(doc["weather"][0]["main"]      | "-");
  w.desc     = (const char*)(doc["weather"][0]["description"] | "");
  w.temp     = doc["main"]["temp"]       | 0.0f;
  w.feels    = doc["main"]["feels_like"] | 0.0f;
  w.humidity = doc["main"]["humidity"]   | 0;
  w.pressure = doc["main"]["pressure"]   | 0;
  w.wind     = doc["wind"]["speed"]      | 0.0f;
  w.clouds   = doc["clouds"]["all"]      | 0;

  w.main.toUpperCase();
  w.desc.toUpperCase();

  drawWeather(w);

  Serial.printf("Updated: %s | %s | %.1f%s | %d%% | %.1f wind | %d hPa\n",
                w.city.c_str(), w.main.c_str(), w.temp,
                unitTemp().c_str(), w.humidity, w.wind, w.pressure);
  return true;
}

/* ========================= WEATHER SCREEN ========================= */
void drawWeather(const Weather& w) {
  const int16_t W = gfx->width();

  gfx->fillScreen(COL_BG);
  gfx->fillRect(0, 0, W, 6, COL_ACCENT);

  // --- City ---
  drawCentered(w.city, 16, 2, COL_WHITE);

  // --- Big temperature ---
  String tempStr = String(w.temp, 1) + unitTemp();
  drawCentered(tempStr, 50, 4, COL_WARM);

  // --- Condition ---
  drawCentered(w.main, 106, 2, COL_ACCENT);
  if (w.desc.length()) drawCentered(w.desc, 130, 1, COL_DIM);

  // --- Info panel ---
  const int16_t px = 6, py = 152, pw = W - 12, ph = 118;
  gfx->fillRoundRect(px, py, pw, ph, 8, COL_PANEL);
  gfx->drawRoundRect(px, py, pw, ph, 8, COL_DIM);

  String windUnit = USE_METRIC ? " m/s" : " mph";
  drawRow(py + 8,  "HUMIDITY", String(w.humidity) + " %");
  drawRow(py + 30, "FEELS",    String(w.feels, 1) + unitTemp());
  drawRow(py + 52, "WIND",     String(w.wind, 1) + windUnit);
  drawRow(py + 74, "PRESS",    String(w.pressure) + " hPa");
  drawRow(py + 96, "CLOUDS",   String(w.clouds) + " %");

  // --- Footer ---
  gfx->fillRect(0, 278, W, 1, COL_DIM);
  drawCentered("UPDATED " + timeString(), 286, 1, COL_DIM);
  drawCentered(WiFi.localIP().toString(), 300, 1, COL_DIM);
}
