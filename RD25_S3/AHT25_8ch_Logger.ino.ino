#include <WiFi.h>
#include <WebServer.h>
#include <Wire.h>
#include <Adafruit_AHTX0.h>
#include <SPIFFS.h>
#include <time.h>
#include <Preferences.h>

#include "config.h"
#include "types.h"
#include "wifi_ntp.h"
#include "sensors.h"
#include "logging.h"
#include "web_server.h"
#include "html_page.h"

// ======================= ОПРЕДЕЛЕНИЯ ГЛОБАЛЬНЫХ ПЕРЕМЕННЫХ =======================
char ssid[64] = "";
char password[64] = "";
const char* ntpServer = "pool.ntp.org";
const long gmtOffset_sec = 25200;
const int daylightOffset_sec = 0;

unsigned long pollingInterval = 1000;
bool loggingEnabled = false;
bool autoStopEnabled = false;
unsigned long logInterval = 60000;
unsigned long logDuration = 0;
String currentLogFile = "";

const unsigned long MAX_LOG_INTERVAL = 86400000;
const unsigned long MIN_LOG_INTERVAL = 10000;

unsigned long lastSensorRead = 0;
unsigned long lastLogWrite = 0;
unsigned long logStartTime = 0;

// ======================= ГЛОБАЛЬНЫЕ ОБЪЕКТЫ =======================
WebServer server(80);
TimeManager timeManager;
SensorManager sensorManager;
LogManager logManager;
WebServerManager webManager(&server, &sensorManager, &logManager, &timeManager);

Preferences prefs;
bool webServerRunning = false;

// ======================= ВСПОМОГАТЕЛЬНЫЕ ФУНКЦИИ =======================
String formatInterval(unsigned long ms) {
    unsigned long seconds = ms / 1000;
    if (seconds < 60) return String(seconds) + " сек";
    if (seconds < 3600) return String(seconds / 60) + " мин " + String(seconds % 60) + " сек";
    if (seconds < 86400) return String(seconds / 3600) + " час " + String((seconds % 3600) / 60) + " мин";
    return String(seconds / 86400) + " дн " + String((seconds % 86400) / 3600) + " час";
}

void loadWiFiCredentials() {
    prefs.begin("wifi", false);
    String saved_ssid = prefs.getString("ssid", "");
    String saved_pass = prefs.getString("pass", "");
    if (saved_ssid.length() > 0 && saved_ssid.length() < 64) {
        saved_ssid.toCharArray(ssid, 64);
        saved_pass.toCharArray(password, 64);
        Serial.println("WiFi credentials loaded from NVS");
    } else {
        Serial.println("No WiFi credentials in NVS, WiFi disabled");
    }
    prefs.end();
}

void saveWiFiCredentials(const char* new_ssid, const char* new_pass) {
    prefs.begin("wifi", false);
    prefs.putString("ssid", new_ssid);
    prefs.putString("pass", new_pass);
    prefs.end();
    Serial.println("WiFi credentials saved to NVS");
}

void clearWiFiCredentials() {
    prefs.begin("wifi", false);
    prefs.remove("ssid");
    prefs.remove("pass");
    prefs.end();
    Serial.println("WiFi credentials cleared from NVS");
    ssid[0] = '\0';
    password[0] = '\0';
}

void sendDataToPC() {
    SensorData* data = sensorManager.getData();
    Serial.print("DATA:");
    for (int i = 0; i < 8; i++) {
        if (data->present[i]) {
            Serial.print(data->temperature[i], 3);
            Serial.print(",");
            Serial.print(data->humidity[i], 3);
        } else {
            Serial.print("---,---");
        }
        if (i < 7) Serial.print(",");
    }
    Serial.println();
}

void processSerialCommand(String cmd) {
    cmd.trim();
    if (cmd.length() == 0) return;

    if (cmd.startsWith("SET_WIFI:")) {
        String rest = cmd.substring(9);
        int comma = rest.indexOf(',');
        if (comma > 0) {
            String newSSID = rest.substring(0, comma);
            String newPass = rest.substring(comma + 1);
            newSSID.toCharArray(ssid, 64);
            newPass.toCharArray(password, 64);
            saveWiFiCredentials(ssid, password);
            Serial.println("WiFi credentials saved. Restarting...");
            delay(100);
            ESP.restart();
        } else {
            Serial.println("ERROR: Invalid SET_WIFI format");
        }
    }
    else if (cmd.equals("CLEAR_WIFI")) {
        clearWiFiCredentials();
        Serial.println("WiFi credentials cleared. Restarting...");
        delay(100);
        ESP.restart();
    }
    else if (cmd.equals("START_WEB_SERVER")) {
        if (!webServerRunning) {
            if (WiFi.status() == WL_CONNECTED) {
                webManager.begin();
                webServerRunning = true;
                Serial.print("WEB_SERVER_STARTED:");
                Serial.println(WiFi.localIP());
            } else {
                Serial.println("ERROR: WiFi not connected");
            }
        } else {
            Serial.println("WEB_SERVER_ALREADY_RUNNING");
        }
    }
    else if (cmd.equals("STOP_WEB_SERVER")) {
        if (webServerRunning) {
            server.stop();
            webServerRunning = false;
            Serial.println("WEB_SERVER_STOPPED");
        } else {
            Serial.println("WEB_SERVER_NOT_RUNNING");
        }
    }
    else if (cmd.equals("GET_WEB_SERVER_STATUS")) {
        if (webServerRunning) {
            Serial.println("WEB_SERVER_STATUS:RUNNING");
        } else {
            Serial.println("WEB_SERVER_STATUS:STOPPED");
        }
    }
    else if (cmd.startsWith("SET_INTERVAL:")) {
        unsigned long newInterval = cmd.substring(13).toInt();
        if (newInterval >= 1000 && newInterval <= 86400000) {
            pollingInterval = newInterval;
            Serial.print("OK: Polling interval set to ");
            Serial.println(pollingInterval);
            lastSensorRead = millis() - pollingInterval + 100;
        } else {
            Serial.println("ERROR: Interval must be 1000-86400000 ms");
        }
    }
    else if (cmd.startsWith("SET_LOG_INTERVAL:")) {
        int sec = cmd.substring(17).toInt();
        if (sec >= 1 && sec <= 86400) {
            logInterval = sec * 1000UL;
            Serial.println("OK: Log interval set to " + String(sec) + " sec");
        } else {
            Serial.println("ERROR: Log interval must be 1-86400 sec");
        }
    }
    else if (cmd.startsWith("SET_LOG_DURATION:")) {
        int sec = cmd.substring(17).toInt();
        if (sec >= 0 && sec <= 86400*365) {
            logDuration = sec * 1000UL;
            Serial.println("OK: Log duration set to " + String(sec) + " sec");
        } else {
            Serial.println("ERROR: Invalid duration");
        }
    }
    else if (cmd.equals("READ_SENSORS_NOW")) {
        sensorManager.readAllSensors();
        sendDataToPC();
    }
    else if (cmd.equals("START_LOGGING")) {
        if (!loggingEnabled) {
            loggingEnabled = true;
            autoStopEnabled = (logDuration > 0);
            logStartTime = millis();
            currentLogFile = "";
            Serial.println("LOGGING_STARTED");
        } else {
            Serial.println("ERROR: Logging already active");
        }
    }
    else if (cmd.equals("STOP_LOGGING")) {
        if (loggingEnabled) {
            loggingEnabled = false;
            autoStopEnabled = false;
            logManager.finalizeLogFile();
            Serial.println("LOGGING_STOPPED");
        } else {
            Serial.println("ERROR: Logging not active");
        }
    }
    else if (cmd.equals("GET_LOG_REMAINING")) {
        if (loggingEnabled && autoStopEnabled && logDuration > 0) {
            unsigned long elapsed = millis() - logStartTime;
            long remaining = (elapsed >= logDuration) ? 0 : (logDuration - elapsed) / 1000;
            Serial.print("LOG_REMAINING:");
            Serial.println(remaining);
        } else {
            Serial.println("LOG_REMAINING:0");
        }
    }
    else if (cmd.equals("GET_IP")) {
        if (WiFi.status() == WL_CONNECTED) {
            Serial.print("IP_ADDRESS:");
            Serial.println(WiFi.localIP());
        } else {
            Serial.println("IP_ADDRESS:0.0.0.0");
        }
    }
    else if (cmd.equals("SCAN_SENSORS")) {
        sensorManager.scanSensors();
        sendDataToPC();
        Serial.println("SCAN_COMPLETE");
    }
    else if (cmd.equals("LIST_FILES")) {
        logManager.listFilesSerial();
    }
    else if (cmd.startsWith("DOWNLOAD_FILE:")) {
        String filename = cmd.substring(14);
        filename.trim();
        if (filename.length() == 0) {
            Serial.println("ERROR: empty filename");
            return;
        }
        if (!filename.startsWith("/")) filename = "/" + filename;
        File f = SPIFFS.open(filename, FILE_READ);
        if (!f) {
            Serial.println("ERROR: file not found");
            return;
        }
        Serial.print("FILE_START:");
        Serial.println(filename);
        while (f.available()) {
            Serial.write(f.read());
        }
        f.close();
        Serial.println();
        Serial.println("FILE_END");
    }
    else if (cmd.equals("CLEAR_FILES")) {
        logManager.clearAllLogs();
        Serial.println("CLEAR_COMPLETE");
    }
    else if (cmd.equals("SYNC_TIME")) {
        Serial.println("Time sync disabled in this version");
    }
    else if (cmd.equals("RECONNECT_WIFI")) {
        WiFi.disconnect();
        delay(1000);
        if (WiFiManager::connectWiFi()) {
            Serial.println("WIFI_CONNECTED");
        } else {
            Serial.println("WIFI_FAILED");
        }
    }
    else if (cmd.equals("GET_SETTINGS")) {
        Serial.print("SETTINGS: polling=");
        Serial.print(pollingInterval);
        Serial.print(",log_interval=");
        Serial.print(logInterval);
        Serial.print(",log_duration=");
        Serial.print(logDuration);
        Serial.print(",logging=");
        Serial.print(loggingEnabled ? "1" : "0");
        Serial.print(",wifi_ssid=");
        if (strlen(ssid) == 0) {
            Serial.println("none");
        } else {
            Serial.println(ssid);
        }
    }
    else {
        Serial.println("UNKNOWN_CMD");
    }
}

void setup() {
    Serial.begin(115200);
    delay(2000);
    Serial.println("\n=== RD25 для ESP32-S3 (быстрая версия, без синхронизации времени) ===");
    Serial.println("Работа через USB всегда активна, WiFi опционально.");

    loadWiFiCredentials();

    // I2C с высокой скоростью
    Wire.begin(I2C_SDA, I2C_SCL);
    Wire.setClock(I2C_FREQ);
    Wire.setTimeout(100);
    Serial.println("I2C инициализирован, частота 400 кГц, пины SDA=8, SCL=9");

    logManager.initSPIFFS();
    sensorManager.scanSensors();

    if (strlen(ssid) > 0) {
        Serial.println("Попытка подключения к WiFi...");
        if (WiFiManager::connectWiFi()) {
            Serial.println("\nWiFi подключен!");
            Serial.print("IP: ");
            Serial.println(WiFi.localIP());
            // Синхронизация времени ОТКЛЮЧЕНА
            // timeManager.syncTime();
        } else {
            Serial.println("Не удалось подключиться к WiFi, работа только по USB");
        }
    } else {
        Serial.println("WiFi не настроен, работа только по USB");
    }

    // Веб-сервер по умолчанию НЕ ЗАПУЩЕН, только по команде START_WEB_SERVER
    Serial.println("Веб-сервер выключен. Для запуска отправьте START_WEB_SERVER");
    Serial.println("Частота опроса: " + formatInterval(pollingInterval));
    Serial.println("Интервал записи: " + formatInterval(logInterval));
}

void loop() {
    // Обработка веб-сервера, если он запущен
    if (webServerRunning) {
        server.handleClient();
    }

    if (Serial.available()) {
        String command = Serial.readStringUntil('\n');
        processSerialCommand(command);
    }


    if (millis() - lastSensorRead >= pollingInterval) {
        sensorManager.readAllSensors();
        sendDataToPC();
        lastSensorRead = millis();
    }

    // Логирование (если включено)
    if (loggingEnabled) {
        if (autoStopEnabled && logDuration > 0 && (millis() - logStartTime >= logDuration)) {
            loggingEnabled = false;
            autoStopEnabled = false;
            logManager.finalizeLogFile();
            Serial.println("LOGGING_STOPPED");
        }
        if (millis() - lastLogWrite >= logInterval) {
            logManager.writeLogToFile();
            lastLogWrite = millis();
        }
    }

    if (strlen(ssid) > 0) {
        WiFiManager::checkConnection();
    }
    delay(5);
}