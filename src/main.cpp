#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Wire.h>
#include <Adafruit_BMP280.h>
#include <TFT_eSPI.h>
#include <time.h>

// ================= НАСТРОЙКИ WI-FI =================
const char* ssid     = "RT-WiFi_5FE8";
const char* password = "sgq4tRc9";

// Пины датчика BMP280 и подсветки
#define I2C_SDA 4
#define I2C_SCL 5
#define TFT_BL_PIN 8
// ===================================================

TFT_eSPI tft = TFT_eSPI();
Adafruit_BMP280 bmp;
WebServer server(80);
Preferences prefs;

// Переменные настроек (загружаются из памяти)
String lat = "63.90";
String lon = "38.10";
int gmtOffset = 3;
int brightness = 255;

bool bmpFound = false;
float outTemp = 0.0;
int weatherCode = 0;
float inTemp = 0.0;
float pressureMmHg = 0.0;

unsigned long lastWeatherUpdate = 0;
unsigned long lastSensorUpdate = 0;
unsigned long lastClockUpdate = 0;

#define BG_COLOR      0x10A2
#define CARD_COLOR    0x2124
#define ACCENT_ORANGE 0xFD20
#define ACCENT_CYAN   0x07FF

void setup() {
  Serial.begin(115200);

  // Загружаем сохраненные настройки из памяти ESP32
  prefs.begin("weather", false);
  lat = prefs.getString("lat", "63.90");
  lon = prefs.getString("lon", "38.10");
  gmtOffset = prefs.getInt("gmt", 3);
  brightness = prefs.getInt("bright", 255);

  // Настройка ШИМ для регулировки яркости экрана
  ledcAttach(TFT_BL_PIN, 5000, 8);
  ledcWrite(TFT_BL_PIN, brightness);

  tft.init();
  tft.setRotation(0);
  tft.fillScreen(BG_COLOR);
  tft.setTextColor(TFT_WHITE, BG_COLOR);
  tft.drawCentreString("WiFi Connecting...", 120, 110, 4);

  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
  }

  // Показываем IP-адрес на экране на 4 секунды при старте
  tft.fillScreen(BG_COLOR);
  tft.drawCentreString("Web Interface IP:", 120, 85, 2);
  tft.setTextColor(ACCENT_CYAN, BG_COLOR);
  tft.drawCentreString(WiFi.localIP().toString(), 120, 115, 4);
  delay(4000);

  configTime(gmtOffset * 3600, 0, "pool.ntp.org", "ru.pool.ntp.org");

  Wire.begin(I2C_SDA, I2C_SCL);
  if (bmp.begin(0x76) || bmp.begin(0x77)) {
    bmpFound = true;
  }

  // Настройка маршрутов веб-сервера
  server.on("/", handleRoot);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/refresh", handleRefresh);
  server.begin();

  drawLayout();
  updateClock();
  updateWeather();
  updateSensors();
}

void loop() {
  server.handleClient(); // Обработка запросов браузера
  unsigned long now = millis();

  if (now - lastClockUpdate >= 1000) {
    lastClockUpdate = now;
    updateClock();
  }
  if (now - lastSensorUpdate >= 5000) {
    lastSensorUpdate = now;
    updateSensors();
  }
  if (now - lastWeatherUpdate >= 900000) {
    lastWeatherUpdate = now;
    updateWeather();
  }
}

// ================= ВЕБ-ИНТЕРФЕЙС =================
void handleRoot() {
  String html = "<!DOCTYPE html><html lang='ru'><head><meta charset='UTF-8'>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<title>ESP32-S3 Метеостанция</title>";
  html += "<style>body{font-family:sans-serif;background:#121212;color:#fff;max-width:420px;margin:20px auto;padding:15px;}";
  html += ".card{background:#1e1e1e;padding:15px;border-radius:12px;margin-bottom:15px;}";
  html += "input{width:100%;padding:8px;margin:6px 0 12px;border-radius:6px;border:1px solid #444;background:#2a2a2a;color:#fff;box-sizing:border-box;}";
  html += "button{width:100%;padding:10px;background:#00bcd4;color:#000;border:none;border-radius:6px;font-weight:bold;cursor:pointer;margin-top:5px;}";
  html += "button.sec{background:#ff9800;}</style></head><body>";

  html += "<h2>Метеостанция ESP32-S3</h2>";
  
  html += "<div class='card'><h3>Текущие показания</h3>";
  html += "<p>Улица (сеть): <b>" + String(outTemp, 1) + " &deg;C</b></p>";
  if (bmpFound) {
    html += "<p>Комната (BMP280): <b>" + String(inTemp, 1) + " &deg;C</b></p>";
    html += "<p>Давление: <b>" + String(pressureMmHg, 0) + " мм рт. ст.</b></p>";
  } else {
    html += "<p style='color:#ff5252;'>Датчик BMP280 не найден</p>";
  }
  html += "<form action='/refresh' method='GET'><button class='sec' type='submit'>Обновить погоду сейчас</button></form></div>";

  html += "<div class='card'><h3>Настройки</h3><form action='/save' method='POST'>";
  html += "Широта (Latitude):<input type='text' name='lat' value='" + lat + "'>";
  html += "Долгота (Longitude):<input type='text' name='lon' value='" + lon + "'>";
  html += "Часовой пояс (UTC +):<input type='number' name='gmt' value='" + String(gmtOffset) + "'>";
  html += "Яркость экрана (10 - 255):<input type='range' name='bright' min='10' max='255' value='" + String(brightness) + "'>";
  html += "<button type='submit'>Сохранить настройки</button></form></div>";

  html += "</body></html>";
  server.send(200, "text/html", html);
}

void handleSave() {
  if (server.hasArg("lat")) lat = server.arg("lat");
  if (server.hasArg("lon")) lon = server.arg("lon");
  if (server.hasArg("gmt")) gmtOffset = server.arg("gmt").toInt();
  if (server.hasArg("bright")) brightness = server.arg("bright").toInt();

  // Сохраняем в постоянную память
  prefs.putString("lat", lat);
  prefs.putString("lon", lon);
  prefs.putInt("gmt", gmtOffset);
  prefs.putInt("bright", brightness);

  // Применяем изменения сразу
  ledcWrite(TFT_BL_PIN, brightness);
  configTime(gmtOffset * 3600, 0, "pool.ntp.org", "ru.pool.ntp.org");
  updateWeather();

  server.sendHeader("Location", "/");
  server.send(303);
}

void handleRefresh() {
  updateWeather();
  updateSensors();
  server.sendHeader("Location", "/");
  server.send(303);
}

// ================= ОТРИСОВКА ЭКРАНА 240x240 =================
void drawLayout() {
  tft.fillScreen(BG_COLOR);
  tft.fillRoundRect(8, 8, 224, 68, 10, CARD_COLOR);
  tft.fillRoundRect(8, 84, 224, 72, 10, CARD_COLOR);
  tft.setTextColor(ACCENT_ORANGE, CARD_COLOR);
  tft.drawString("STREET", 18, 90, 2);

  tft.fillRoundRect(8, 164, 224, 68, 10, CARD_COLOR);
  tft.setTextColor(ACCENT_CYAN, CARD_COLOR);
  tft.drawString("ROOM (BMP280)", 18, 170, 2);
}

void drawWeatherIcon(int code) {
  int cx = 192, cy = 120;
  tft.fillRect(160, 90, 65, 60, CARD_COLOR);

  if (code == 0) {
    tft.fillCircle(cx, cy, 14, TFT_YELLOW);
    for (int i = 0; i < 360; i += 45) {
      float rad = i * 0.0174533;
      tft.drawLine(cx + cos(rad) * 18, cy + sin(rad) * 18, cx + cos(rad) * 23, cy + sin(rad) * 23, TFT_YELLOW);
    }
  } else if (code <= 3) {
    tft.fillCircle(cx - 6, cy + 4, 11, TFT_LIGHTGREY);
    tft.fillCircle(cx + 8, cy + 4, 10, TFT_LIGHTGREY);
    tft.fillCircle(cx + 1, cy - 3, 12, TFT_WHITE);
  } else if (code <= 67 || code >= 80) {
    tft.fillCircle(cx - 5, cy - 2, 10, TFT_LIGHTGREY);
    tft.fillCircle(cx + 7, cy - 2, 9, TFT_LIGHTGREY);
    tft.drawLine(cx - 6, cy + 12, cx - 10, cy + 20, ACCENT_CYAN);
    tft.drawLine(cx + 2, cy + 12, cx - 2, cy + 20, ACCENT_CYAN);
    tft.drawLine(cx + 10, cy + 12, cx + 6, cy + 20, ACCENT_CYAN);
  } else {
    tft.fillCircle(cx - 5, cy - 2, 10, TFT_WHITE);
    tft.fillCircle(cx + 7, cy - 2, 9, TFT_WHITE);
    tft.fillCircle(cx - 5, cy + 15, 2, TFT_WHITE);
    tft.fillCircle(cx + 5, cy + 15, 2, TFT_WHITE);
  }
}

void updateClock() {
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) return;

  char timeStr[6], secStr[4], dateStr[16];
  strftime(timeStr, sizeof(timeStr), "%H:%M", &timeinfo);
  strftime(secStr, sizeof(secStr), ":%S", &timeinfo);
  strftime(dateStr, sizeof(dateStr), "%d.%m.%Y", &timeinfo);

  tft.setTextColor(TFT_WHITE, CARD_COLOR);
  tft.drawString(timeStr, 18, 16, 6);
  tft.setTextColor(TFT_LIGHTGREY, CARD_COLOR);
  tft.drawString(secStr, 165, 22, 4);
  tft.drawString(dateStr, 160, 52, 2);
}

void updateWeather() {
  if (WiFi.status() != WL_CONNECTED) return;

  HTTPClient http;
  String url = "http://open-meteo.com" + lat + "&longitude=" + lon + "&current_weather=true";
  http.begin(url);
  if (http.GET() == 200) {
    JsonDocument doc;
    if (!deserializeJson(doc, http.getString())) {
      outTemp = doc["current_weather"]["temperature"];
      weatherCode = doc["current_weather"]["weathercode"];

      tft.fillRect(16, 110, 140, 40, CARD_COLOR);
      tft.setTextColor(TFT_WHITE, CARD_COLOR);
      tft.drawString(String(outTemp, 1) + " C", 18, 114, 4);
      drawWeatherIcon(weatherCode);
    }
  }
  http.end();
}

void updateSensors() {
  tft.fillRect(16, 190, 210, 36, CARD_COLOR);
  if (!bmpFound) {
    tft.setTextColor(TFT_RED, CARD_COLOR);
    tft.drawString("BMP280 ERROR", 18, 195, 4);
    return;
  }

  inTemp = bmp.readTemperature();
  pressureMmHg = bmp.readPressure() / 133.322;

  tft.setTextColor(TFT_WHITE, CARD_COLOR);
  tft.drawString(String(inTemp, 1) + " C", 18, 194, 4);
  tft.setTextColor(ACCENT_CYAN, CARD_COLOR);
  tft.drawString(String(pressureMmHg, 0) + " mm", 125, 194, 4);
}
