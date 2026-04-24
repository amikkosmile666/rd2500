#ifndef TYPES_H
#define TYPES_H

struct SensorData {
    float temperature[8] = {0};
    float humidity[8] = {0};
    bool present[8] = {false};
};

struct TimeInfo {
    bool timeSynced;
    unsigned long lastSync;
    char timeStr[20];
    char dateStr[20];
    
    TimeInfo() : timeSynced(false), lastSync(0) {
        timeStr[0] = '\0';
        dateStr[0] = '\0';
    }
};

struct Stats {
    int activeSensors;
    float avgTemp;
    float avgHum;
};

#endif