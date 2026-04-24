#ifndef SENSORS_H
#define SENSORS_H

#include <Wire.h>
#include <Adafruit_AHTX0.h>
#include "config.h"
#include "types.h"

class SensorManager {
private:
    SensorData data;
    Adafruit_AHTX0 aht;
    bool aht_initialized[8] = {false};

    void selectChannel(uint8_t channel) {
        if (channel > 7) return;
        Wire.beginTransmission(TCA9548A_ADDR);
        Wire.write(1 << channel);
        Wire.endTransmission();
        delay(1);  // минимальная задержка
    }
    
    void readSensor(uint8_t channel) {
        if (channel > 7 || !aht_initialized[channel]) return;
        
        selectChannel(channel);
        sensors_event_t humidity_event, temp_event;
        
        if (aht.getEvent(&temp_event, &humidity_event)) {
            data.temperature[channel] = temp_event.temperature;
            data.humidity[channel] = humidity_event.relative_humidity;
            data.present[channel] = true;
        } else {
            if (data.present[channel]) {
                data.present[channel] = false;
            }
        }
    }
    
public:
    void scanSensors() {
        Serial.println("Сканирование датчиков...");
        for (int channel = 0; channel < 8; channel++) {
            selectChannel(channel);
            if (aht.begin()) {
                data.present[channel] = true;
                aht_initialized[channel] = true;
                Serial.print("Датчик найден на канале ");
                Serial.println(channel + 1);
                readSensor(channel);
            } else {
                data.present[channel] = false;
                aht_initialized[channel] = false;
                Serial.print("Датчик не найден на канале ");
                Serial.println(channel + 1);
            }
            delay(50);
        }
    }
    
    void readAllSensors() {
        for (int channel = 0; channel < 8; channel++) {
            if (aht_initialized[channel]) {
                readSensor(channel);
            }
        }
    }
    
    Stats calculateStats() {
        Stats stats = {0, 0.0f, 0.0f};
        for (int i = 0; i < 8; i++) {
            if (data.present[i]) {
                stats.avgTemp += data.temperature[i];
                stats.avgHum += data.humidity[i];
                stats.activeSensors++;
            }
        }
        if (stats.activeSensors > 0) {
            stats.avgTemp /= stats.activeSensors;
            stats.avgHum /= stats.activeSensors;
        }
        return stats;
    }
    
    SensorData* getData() { return &data; }
    
    String generateSensorsGrid() {
        String grid = "";
        for (int i = 0; i < 8; i++) {
            String cardClass = "sensor-card sensor-" + String(i);
            if (!data.present[i]) cardClass += " sensor-offline";
            grid += "<div class='" + cardClass + "' id='sensor" + String(i) + "'>";
            grid += "<div class='sensor-header'>Датчик " + String(i + 1) + "</div>";
            grid += "<div><span class='value temp-value' id='temp" + String(i) + "'>";
            grid += data.present[i] ? String(data.temperature[i], 1) : "--.-";
            grid += "</span> C</div>";
            grid += "<div><span class='value hum-value' id='hum" + String(i) + "'>";
            grid += data.present[i] ? String(data.humidity[i], 1) : "--.-";
            grid += "</span> %</div>";
            grid += "<div class='sensor-status " + String(data.present[i] ? "online" : "offline") + "' id='status" + String(i) + "'>";
            grid += data.present[i] ? "[OK] ВКЛ" : "[X] ВЫКЛ";
            grid += "</div></div>";
        }
        return grid;
    }
    
    String getDataJSON() {
        Stats stats = calculateStats();
        String json = "{\"sensors\":[";
        for (int i = 0; i < 8; i++) {
            json += "{";
            json += "\"channel\":" + String(i) + ",";
            json += "\"present\":" + String(data.present[i] ? "true" : "false") + ",";
            json += "\"temperature\":" + String(data.temperature[i], 1) + ",";
            json += "\"humidity\":" + String(data.humidity[i], 1);
            json += "}";
            if (i < 7) json += ",";
        }
        json += "],\"stats\":{";
        json += "\"activeSensors\":" + String(stats.activeSensors) + ",";
        json += "\"avgTemp\":" + String(stats.avgTemp, 1) + ",";
        json += "\"avgHum\":" + String(stats.avgHum, 1);
        json += "}}";
        return json;
    }
};

#endif