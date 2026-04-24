#ifndef CONFIG_H
#define CONFIG_H

#include <Arduino.h>

// ======================= НАСТРОЙКИ WiFi =======================
extern char ssid[64];
extern char password[64];

// ======================= НАСТРОЙКИ NTP  =======================
extern const char* ntpServer;
extern const long gmtOffset_sec;
extern const int daylightOffset_sec;

// ======================= АДРЕС МУЛЬТИПЛЕКСОРА =======================
#define TCA9548A_ADDR 0x70

// ======================= ПИНЫ I2C (ESP32-S3) =======================
#define I2C_SDA 8
#define I2C_SCL 9
#define I2C_FREQ 400000

// ======================= НАСТРОЙКИ ОПРОСА ДАТЧИКОВ =======================
extern unsigned long pollingInterval;

// ======================= НАСТРОЙКИ ЛОГИРОВАНИЯ =======================
extern bool loggingEnabled;
extern bool autoStopEnabled;
extern unsigned long logInterval;
extern unsigned long logDuration;
extern String currentLogFile;

// ======================= ОГРАНИЧЕНИЯ =======================
extern const unsigned long MAX_LOG_INTERVAL;
extern const unsigned long MIN_LOG_INTERVAL;

// ======================= ГЛОБАЛЬНЫЕ СЧЁТЧИКИ =======================
extern unsigned long lastSensorRead;
extern unsigned long lastLogWrite;
extern unsigned long logStartTime;

#endif