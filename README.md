# ESP-WROOM-32 weather station

PlatformIO / Arduino project for an ESP32 Dev Module and a 128x64 SSD1306 OLED.
The default city is Haifa, followed by Tel Aviv, Jerusalem, Eilat, London and
Darwin, Australia. Darwin is often warm, but its temperature can change.

## Wiring

| Component | ESP32 connection |
| --- | --- |
| OLED SDA | GPIO 26 |
| OLED SCL | GPIO 27 |
| OLED VCC | 3.3 V (use a compatible SSD1306 module) |
| OLED GND | GND |
| Next-city button | GPIO 33 to GND |
| Previous-city button | GPIO 25 to GND |
| Red LED | GPIO 32 through a 330-ohm resistor to LED anode; cathode to GND |
| Blue LED | GPIO 19 through a 330-ohm resistor to LED anode; cathode to GND |

### Circuit Diagram

```
                           ESP32 Dev Module
                           ================
                                   
                    3.3V ──────┬──── OLED VCC
                               │
                    GPIO 26 ────┼──── OLED SDA (I2C)
                    GPIO 27 ────┼──── OLED SCL (I2C)
                       GND ─────┼──── OLED GND
                               │
                    GPIO 33 ────┼──── [Button] ──── GND  (Next City)
                               │
                    GPIO 25 ────┼──── [Button] ──── GND  (Previous City)
                               │
                    GPIO 32 ────┼──── [330Ω] ──── [Red LED] ──── GND
                               │                   (anode)
                    GPIO 19 ────┼──── [330Ω] ──── [Blue LED] ──── GND
                               │                   (anode)
                       GND ─────┴──── Common GND
```

Both buttons use internal pull-ups: pressed = LOW. All components share GND.
The OLED I2C address is `0x3C`; no reset pin is required.
Disconnect USB before wiring. Each bare LED needs its own series resistor;
do not connect an LED directly to a GPIO pin. The anode is usually the longer
leg; the cathode is usually the shorter leg and/or on the flat side. These
connections are for ordinary low-current LEDs, not high-power LEDs or modules
with different drive requirements. GPIO 35 is input-only and cannot drive an LED.

## Setup and upload

1. Install the PlatformIO IDE extension in VS Code and open this folder.
2. Copy [include/secrets.example.h](include/secrets.example.h) to
   `include/secrets.h`. Set your 2.4 GHz Wi-Fi SSID/password and OpenWeatherMap
   API key. The credentials file is excluded from Git.
3. Activate a key with access to OpenWeatherMap **Current Weather Data** (2.5).
   New keys can take time to activate. No One Call subscription is used.
4. Connect the ESP32 via USB. Use PlatformIO **Build**, then **Upload**.
   Open the serial monitor at **115200 baud**.

Equivalent commands in a PlatformIO terminal:

```text
pio run
pio run --target upload
pio device monitor --baud 115200
```

Dependencies are installed automatically from [platformio.ini](platformio.ini):
Adafruit GFX Library, Adafruit SSD1306 and ArduinoJson v7. WiFi, Wire, HTTPClient,
WiFiClientSecure and FreeRTOS are provided by the ESP32 Arduino framework.

## Behavior

- Each debounced press advances or reverses one city, wrapping at either end.
  Holding a button does not repeat. Simultaneous debounced presses cancel.
- The screen shows the selected city, Celsius temperature, a custom 16x16
  weather bitmap, condition label, LED state (RED, BLUE or OFF), and
  connection/update status.
- The red LED turns on when the selected city's unrounded temperature is above
  25 C; the blue LED turns on at 25 C or below. The displayed temperature is
  rounded to one decimal place, so a displayed 25.0 C can still be red.
  Both LEDs are off with no reading, after a failed update or a Wi-Fi
  disconnection, and when a reading reaches ten minutes old. Last-good data
  may remain visible on the OLED, but an LED turns on again only after a
  successful fresh reading. Returning to a recently fetched city while still
  connected can use its recent reading.
- Weather is fetched immediately when a city has no cached reading, then every
  ten minutes while that city is selected. Switching to a fresh cached city
  does not consume another API call. Edit `CITIES` in [src/main.cpp](src/main.cpp)
  to customize names and URL-encoded queries.
- Network requests run in a separate FreeRTOS task; both buttons remain
  responsive during Wi-Fi outages, TLS handshakes and API requests. One request
  runs at a time. If you switch during a fetch, the old result is cached only
  for its original city, then the latest selection is serviced if needed.
- Failed requests retry after 60 seconds while selected. Last-good data stays
  visible and is marked cached after an error or disconnection. Details are
  printed to Serial without printing credentials or the request URL.
- HTTPS validates the server using the Sectigo R46 root certificate in
  [include/weather_ca.h](include/weather_ca.h). Internet time is synchronized
  before the first request; allow outbound NTP (UDP 123). If the API changes
  its certificate authority, update the trust anchor rather than disabling TLS.
- No reading is fabricated when the station has no data. Clear weather uses
  a sun symbol even at night; unknown condition codes use a question mark.

## Troubleshooting

- **Set secrets.h:** credentials are still placeholders.
- **Connecting WiFi:** verify SSID/password and 2.4 GHz coverage.
- **Syncing clock:** check Internet and NTP access.
- **HTTP 401:** invalid or not-yet-active API key.
- **HTTP 404:** check the city query.
- **HTTP 429:** API quota exceeded; wait or reduce refresh frequency.
- **Network/TLS / JSON errors:** inspect Serial and check connectivity, clock,
  certificate trust and the API response.
- **Blank OLED:** check power, GND, SDA/SCL and `0x3C` address.
- **LEDs stay off:** wait for a successful fresh reading; check each LED's
  polarity, GPIO number, individual resistor, and common ground.

Build validation does not replace testing the actual OLED, switches and API
credentials on hardware.
