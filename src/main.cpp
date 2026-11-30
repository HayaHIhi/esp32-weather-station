// Required libraries: Adafruit GFX Library, Adafruit SSD1306, ArduinoJson (v7).
// WiFi, WiFiClientSecure, HTTPClient, Wire and FreeRTOS ship with ESP32 Arduino.
#include <Arduino.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <Wire.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <cmath>
#include <ctime>

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif
#include "weather_ca.h"

constexpr uint8_t SDA_PIN = 26;
constexpr uint8_t SCL_PIN = 27;
constexpr uint8_t NEXT_PIN = 33;
constexpr uint8_t PREVIOUS_PIN = 25;
constexpr uint8_t RED_LED_PIN = 32;
constexpr uint8_t BLUE_LED_PIN = 19;
constexpr float HOT_THRESHOLD_C = 25.0f;
constexpr uint8_t OLED_ADDRESS = 0x3C;
constexpr uint32_t DEBOUNCE_MS = 35;
constexpr uint32_t REFRESH_MS = 10UL * 60UL * 1000UL;
constexpr uint32_t RETRY_MS = 60UL * 1000UL;
constexpr uint32_t WIFI_RETRY_MS = 15UL * 1000UL;
constexpr time_t MIN_VALID_TIME = 1704067200;  // 2024-01-01, before TLS validation.

struct City {
    const char *name;
    const char *query;
};

// Country codes disambiguate city names; queries are already URL-encoded.
constexpr City CITIES[] = {
    {"Haifa", "Haifa,IL"},
    {"Tel Aviv", "Tel%20Aviv,IL"},
    {"Jerusalem", "Jerusalem,IL"},
    {"Eilat", "Eilat,IL"},
    {"London", "London,GB"},
    {"Darwin", "Darwin,AU"},
};
constexpr size_t CITY_COUNT = sizeof(CITIES) / sizeof(CITIES[0]);

// Custom 16x16 monochrome bitmaps: two bytes per row, MSB first.
const uint8_t SUN[] PROGMEM = {
    0x01,0x80, 0x01,0x80, 0x21,0x84, 0x11,0x88,
    0x03,0xC0, 0x07,0xE0, 0x0F,0xF0, 0xCF,0xF3,
    0xCF,0xF3, 0x0F,0xF0, 0x07,0xE0, 0x03,0xC0,
    0x11,0x88, 0x21,0x84, 0x01,0x80, 0x01,0x80,
};
const uint8_t CLOUD[] PROGMEM = {
    0x00,0x00, 0x00,0x00, 0x03,0xC0, 0x07,0xE0,
    0x0F,0xF0, 0x1F,0xF8, 0x7F,0xFC, 0xFF,0xFE,
    0xFF,0xFF, 0xFF,0xFF, 0x7F,0xFE, 0x3F,0xFC,
    0x00,0x00, 0x00,0x00, 0x00,0x00, 0x00,0x00,
};
const uint8_t RAIN[] PROGMEM = {
    0x03,0xC0, 0x07,0xE0, 0x0F,0xF0, 0x3F,0xFC,
    0x7F,0xFE, 0xFF,0xFF, 0xFF,0xFF, 0x7F,0xFE,
    0x00,0x00, 0x11,0x10, 0x22,0x20, 0x44,0x40,
    0x00,0x00, 0x08,0x88, 0x11,0x10, 0x22,0x20,
};
const uint8_t STORM[] PROGMEM = {
    0x03,0xC0, 0x07,0xE0, 0x0F,0xF0, 0x3F,0xFC,
    0x7F,0xFE, 0xFF,0xFF, 0x7F,0xFE, 0x00,0x00,
    0x03,0x80, 0x07,0x00, 0x0E,0x00, 0x1F,0xC0,
    0x03,0x80, 0x07,0x00, 0x06,0x00, 0x04,0x00,
};
const uint8_t SNOW[] PROGMEM = {
    0x01,0x80, 0x11,0x88, 0x09,0x90, 0x05,0xA0,
    0x81,0x81, 0x43,0xC2, 0x25,0xA4, 0x1F,0xF8,
    0x1F,0xF8, 0x25,0xA4, 0x43,0xC2, 0x81,0x81,
    0x05,0xA0, 0x09,0x90, 0x11,0x88, 0x01,0x80,
};
const uint8_t MIST[] PROGMEM = {
    0x00,0x00, 0x00,0x00, 0x7F,0xFC, 0x7F,0xFC,
    0x00,0x00, 0x00,0x00, 0x1F,0xFF, 0x1F,0xFF,
    0x00,0x00, 0x00,0x00, 0xFF,0xF0, 0xFF,0xF0,
    0x00,0x00, 0x00,0x00, 0x3F,0xFC, 0x3F,0xFC,
};
const uint8_t UNKNOWN[] PROGMEM = {
    0x07,0xE0, 0x0F,0xF0, 0x1C,0x38, 0x18,0x18,
    0x00,0x38, 0x00,0x70, 0x00,0xE0, 0x01,0xC0,
    0x03,0x80, 0x03,0x00, 0x03,0x00, 0x00,0x00,
    0x00,0x00, 0x03,0x00, 0x03,0x00, 0x00,0x00,
};

struct WeatherStyle {
    const uint8_t *bitmap;
    const char *label;
};

WeatherStyle weatherStyle(int id) {
    if (id >= 200 && id < 300) return {STORM, "Storm"};
    if (id >= 300 && id < 400) return {RAIN, "Drizzle"};
    if (id >= 500 && id < 600) return {RAIN, "Rain"};
    if (id >= 600 && id < 700) return {SNOW, "Snow"};
    if (id >= 700 && id < 800) return {MIST, "Haze / fog"};
    if (id == 800) return {SUN, "Clear"};
    if (id > 800 && id <= 804) return {CLOUD, "Clouds"};
    return {UNKNOWN, "Unknown"};
}

class DebouncedButton {
public:
    explicit DebouncedButton(uint8_t pin) : pin_(pin) {}

    void begin() {
        pinMode(pin_, INPUT_PULLUP);
        raw_ = stable_ = digitalRead(pin_);
        changedAt_ = millis();
    }

    // Emit one event on a stable falling edge, never repeatedly while held.
    bool pressed(uint32_t now) {
        const int reading = digitalRead(pin_);
        if (reading != raw_) {
            raw_ = reading;
            changedAt_ = now;
        }
        if (stable_ != raw_ && uint32_t(now - changedAt_) >= DEBOUNCE_MS) {
            stable_ = raw_;
            return stable_ == LOW;
        }
        return false;
    }

private:
    uint8_t pin_;
    int raw_ = HIGH;
    int stable_ = HIGH;
    uint32_t changedAt_ = 0;
};

struct WeatherResult {
    size_t city = 0;
    bool ok = false;
    float temperature = 0;
    int condition = 0;
    char error[32] = {};
};

struct CachedWeather {
    bool valid = false;
    bool attempted = false;
    bool ledEligible = false;
    float temperature = 0;
    int condition = 0;
    uint32_t updatedAt = 0;
    uint32_t attemptedAt = 0;
    char error[32] = {};
};

enum class LedState { Off, Red, Blue };

LedState ledStateFor(const CachedWeather &weather, bool connected, uint32_t now) {
    if (!connected || !weather.valid || !weather.ledEligible ||
        weather.error[0] || uint32_t(now - weather.updatedAt) >= REFRESH_MS) {
        return LedState::Off;
    }
    return weather.temperature > HOT_THRESHOLD_C ? LedState::Red : LedState::Blue;
}

Adafruit_SSD1306 display(128, 64, &Wire, -1);
DebouncedButton nextButton(NEXT_PIN);
DebouncedButton previousButton(PREVIOUS_PIN);
CachedWeather cache[CITY_COUNT];
QueueHandle_t requestQueue = nullptr;
QueueHandle_t resultQueue = nullptr;
size_t selectedCity = 0;
size_t fetchingCity = 0;
bool fetching = false;
bool configured = false;
bool dirty = true;
bool wasConnected = false;
bool clockReady = false;
uint32_t lastWifiAttempt = 0;
LedState ledState = LedState::Off;

WeatherResult fetchWeather(size_t city) {
    WeatherResult result;
    result.city = city;
    WiFiClientSecure client;
    client.setCACert(WEATHER_ROOT_CA);
    client.setHandshakeTimeout(8);
    HTTPClient http;
    http.setConnectTimeout(5000);
    http.setTimeout(8000);
    // HTTP/1.0 avoids chunked transfer encoding when parsing the response stream.
    http.useHTTP10(true);
    const String url = String("https://api.openweathermap.org/data/2.5/weather?q=")
        + CITIES[city].query + "&units=metric&appid=" + OPENWEATHER_API_KEY;
    if (!http.begin(client, url)) {
        snprintf(result.error, sizeof(result.error), "HTTPS setup failed");
        return result;
    }

    const int status = http.GET();
    if (status != HTTP_CODE_OK) {
        if (status > 0) {
            snprintf(result.error, sizeof(result.error), "HTTP %d", status);
        } else {
            snprintf(result.error, sizeof(result.error), "Network/TLS %d", status);
        }
    } else {
        JsonDocument filter;
        filter["main"]["temp"] = true;
        filter["weather"][0]["id"] = true;
        JsonDocument document;
        const DeserializationError error = deserializeJson(
            document, http.getStream(), DeserializationOption::Filter(filter));
        if (error) {
            snprintf(result.error, sizeof(result.error), "JSON: %s", error.c_str());
        } else if (!document["main"]["temp"].is<float>() ||
                   !document["weather"][0]["id"].is<int>()) {
            snprintf(result.error, sizeof(result.error), "Missing weather fields");
        } else {
            result.temperature = document["main"]["temp"].as<float>();
            result.condition = document["weather"][0]["id"].as<int>();
            result.ok = std::isfinite(result.temperature);
            if (!result.ok) {
                snprintf(result.error, sizeof(result.error), "Invalid temperature");
            }
        }
    }
    http.end();
    return result;
}

// Only this worker uses HTTP/TLS. Only loop() accesses buttons, OLED and cache.
void weatherTask(void *) {
    size_t city;
    for (;;) {
        if (xQueueReceive(requestQueue, &city, portMAX_DELAY) == pdTRUE) {
            const WeatherResult result = fetchWeather(city);
            xQueueSend(resultQueue, &result, portMAX_DELAY);
        }
    }
}

void drawDisplay() {
    const CachedWeather &weather = cache[selectedCity];
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setTextWrap(false);
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.print(CITIES[selectedCity].name);
    display.drawFastHLine(0, 11, 128, SSD1306_WHITE);

    if (weather.valid) {
        char temperature[20];
        snprintf(temperature, sizeof(temperature), "%.1f C", weather.temperature);
        // Keep unusually wide (e.g. negative) temperatures clear of the icon.
        display.setTextSize(strlen(temperature) <= 7 ? 2 : 1);
        display.setCursor(0, 19);
        display.print(temperature);
        const WeatherStyle style = weatherStyle(weather.condition);
        display.drawBitmap(108, 18, style.bitmap, 16, 16, SSD1306_WHITE);
        display.setTextSize(1);
        display.setCursor(0, 40);
        display.print(style.label);
    } else {
        display.setCursor(0, 23);
        display.print("No reading yet");
        display.drawBitmap(108, 18, UNKNOWN, 16, 16, SSD1306_WHITE);
    }

    display.setTextSize(1);
    display.setCursor(100, 40);
    display.print(ledState == LedState::Red ? "RED" :
                  ledState == LedState::Blue ? "BLUE" : "OFF");
    display.setCursor(0, 55);
    if (!configured) {
        display.print("Set secrets.h");
    } else if (WiFi.status() != WL_CONNECTED) {
        display.print(weather.valid ? "Offline - cached" : "Connecting WiFi...");
    } else if (!clockReady) {
        display.print("Syncing clock...");
    } else if (fetching && fetchingCity == selectedCity) {
        display.print("Updating...");
    } else if (weather.error[0]) {
        display.print(weather.valid ? "Cached; see Serial" : weather.error);
    } else if (!weather.valid) {
        display.print("Waiting to fetch...");
    } else if (!weather.ledEligible || uint32_t(millis() - weather.updatedAt) >= REFRESH_MS) {
        display.print("Cached; awaiting update");
    } else {
        display.print("Live / 10 min refresh");
    }
    display.display();
}

void fatalError(const char *message) {
    digitalWrite(RED_LED_PIN, LOW);
    digitalWrite(BLUE_LED_PIN, LOW);
    Serial.println(message);
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 0);
    display.setTextWrap(true);
    display.println(message);
    display.display();
    for (;;) delay(1000);
}

void setup() {
    Serial.begin(115200);
    digitalWrite(RED_LED_PIN, LOW);
    digitalWrite(BLUE_LED_PIN, LOW);
    pinMode(RED_LED_PIN, OUTPUT);
    pinMode(BLUE_LED_PIN, OUTPUT);
    nextButton.begin();
    previousButton.begin();
    Wire.begin(SDA_PIN, SCL_PIN);
    // The final false preserves the custom Wire pins initialized above.
    if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDRESS, true, false)) {
        Serial.println("OLED allocation failed; check available memory.");
        for (;;) delay(1000);
    }
    Wire.beginTransmission(OLED_ADDRESS);
    if (Wire.endTransmission() != 0) {
        fatalError("OLED not found at 0x3C. Check wiring.");
    }

    configured = strlen(WIFI_SSID) > 0 && strlen(OPENWEATHER_API_KEY) > 0 &&
        strcmp(WIFI_SSID, "YOUR_WIFI_SSID") != 0 &&
        strcmp(OPENWEATHER_API_KEY, "YOUR_OPENWEATHERMAP_API_KEY") != 0;
    if (!configured) {
        Serial.println("Copy include/secrets.example.h to include/secrets.h and set credentials.");
        drawDisplay();
        return;
    }

    requestQueue = xQueueCreate(1, sizeof(size_t));
    resultQueue = xQueueCreate(1, sizeof(WeatherResult));
    if (!requestQueue || !resultQueue) fatalError("Queue allocation failed");
    if (xTaskCreate(weatherTask, "weather", 12288, nullptr, 1, nullptr) != pdPASS) {
        fatalError("Weather task failed");
    }

    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    lastWifiAttempt = millis();
    // TLS certificate validation requires a real clock; SNTP runs asynchronously.
    configTime(0, 0, "pool.ntp.org", "time.google.com");
    Serial.println("Connecting to WiFi; waiting for network time.");
    drawDisplay();
}

void loop() {
    const uint32_t now = millis();
    const bool next = nextButton.pressed(now);
    const bool previous = previousButton.pressed(now);
    // Simultaneous presses cancel; both debouncers still consume their edges.
    if (next != previous) {
        selectedCity = next ? (selectedCity + 1) % CITY_COUNT
                            : (selectedCity + CITY_COUNT - 1) % CITY_COUNT;
        dirty = true;
    }

    if (configured) {
        const bool connected = WiFi.status() == WL_CONNECTED;
        if (connected != wasConnected) {
            wasConnected = connected;
            Serial.println(connected ? "WiFi connected." : "WiFi disconnected.");
            if (!connected) {
                for (CachedWeather &weather : cache) weather.ledEligible = false;
            }
            dirty = true;
        }
        if (!connected && uint32_t(now - lastWifiAttempt) >= WIFI_RETRY_MS) {
            lastWifiAttempt = now;
            Serial.println("Retrying WiFi connection; check SSID/password and 2.4 GHz coverage.");
            WiFi.reconnect();
        }
        const bool synced = time(nullptr) >= MIN_VALID_TIME;
        if (synced != clockReady) {
            clockReady = synced;
            Serial.println(synced ? "Clock synchronized." : "Clock not synchronized.");
            dirty = true;
        }

        WeatherResult result;
        if (xQueueReceive(resultQueue, &result, 0) == pdTRUE) {
            fetching = false;
            CachedWeather &weather = cache[result.city];
            weather.attemptedAt = now;
            snprintf(weather.error, sizeof(weather.error), "%s", result.error);
            if (result.ok) {
                weather.valid = true;
                weather.ledEligible = connected;
                weather.temperature = result.temperature;
                weather.condition = result.condition;
                weather.updatedAt = now;
                Serial.printf("%s: %.1f C, condition %d\n", CITIES[result.city].name,
                              result.temperature, result.condition);
            } else {
                weather.ledEligible = false;
                Serial.printf("%s: %s. Retry after 60 seconds when selected.\n",
                              CITIES[result.city].name, result.error);
            }
            dirty = true;
        }

        CachedWeather &weather = cache[selectedCity];
        const bool stale = !weather.valid || !weather.ledEligible ||
            uint32_t(now - weather.updatedAt) >= REFRESH_MS;
        const bool retryDue = !weather.attempted ||
            uint32_t(now - weather.attemptedAt) >= RETRY_MS;
        if (connected && clockReady && !fetching && stale && retryDue) {
            if (xQueueSend(requestQueue, &selectedCity, 0) == pdTRUE) {
                fetching = true;
                fetchingCity = selectedCity;
                weather.attempted = true;
                weather.attemptedAt = now;
                dirty = true;
            } else {
                fatalError("Weather queue full");
            }
        }
    }

    const LedState newLedState = ledStateFor(cache[selectedCity], configured && wasConnected, now);
    if (newLedState != ledState) {
        digitalWrite(RED_LED_PIN, LOW);
        digitalWrite(BLUE_LED_PIN, LOW);
        if (newLedState == LedState::Red) digitalWrite(RED_LED_PIN, HIGH);
        if (newLedState == LedState::Blue) digitalWrite(BLUE_LED_PIN, HIGH);
        ledState = newLedState;
        dirty = true;
    }

    if (dirty) {
        drawDisplay();
        dirty = false;
    }
    delay(5);  // Yield to WiFi/RTOS, with no long waits in the button loop.
}
