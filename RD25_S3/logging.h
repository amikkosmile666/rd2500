#ifndef LOGGING_H
#define LOGGING_H

#include <SPIFFS.h>
#include "config.h"
#include "types.h"
#include "sensors.h"
#include "wifi_ntp.h"

extern unsigned long logStartTime;
extern String currentLogFile;
extern SensorManager sensorManager;

class LogManager {
private:
    static unsigned long measurementCounter;

    void writeFileHeader(File &file) {
        file.print("Начало измерений: ");
        file.print("(по времени ПК)");
        file.println();
        file.println();

        file.print("№\tdt");
        for (int i = 0; i < 8; i++) {
            file.print("\tКанал");
            file.print(i+1);
            file.print("_C");
            file.print("\tКанал");
            file.print(i+1);
            file.print("_%");
        }
        file.println();
        file.println();
        measurementCounter = 0;
    }

    void writeDataRow(File &file) {
        measurementCounter++;
        float dt = (millis() - logStartTime) / 1000.0;

        file.print(measurementCounter);
        file.print("\t");
        file.print(dt, 3);

        SensorData* data = sensorManager.getData();
        for (int i = 0; i < 8; i++) {
            file.print("\t");
            if (data->present[i]) {
                file.print(data->temperature[i], 3);
                file.print("\t");
                file.print(data->humidity[i], 3);
            } else {
                file.print("---\t---");
            }
        }
        file.println();
    }

    void writeFileFooter(File &file) {
        file.println();
        file.print("Конец измерений: ");
        file.println(millis() - logStartTime);
    }

public:
    void initSPIFFS() {
        if (!SPIFFS.begin(true)) {
            Serial.println("Ошибка монтирования SPIFFS");
        } else {
            Serial.println("SPIFFS инициализирован");
            listFiles();
            cleanupOldLogs();
        }
    }

    void listFiles() {
        Serial.println("=== СОДЕРЖИМОЕ SPIFFS ===");
        File root = SPIFFS.open("/");
        if (!root) return;
        File file = root.openNextFile();
        while (file) {
            Serial.print("Файл: ");
            Serial.print(file.name());
            Serial.print(" | Размер: ");
            Serial.print(file.size());
            Serial.println(" байт");
            file.close();
            file = root.openNextFile();
        }
        root.close();
        Serial.println("===========================\n");
    }

    void listFilesSerial() {
        File root = SPIFFS.open("/");
        if (!root) return;
        File file = root.openNextFile();
        while (file) {
            String name = file.name();
            if (name.endsWith(".txt")) {
                Serial.print("FILE:");
                Serial.print(name);
                Serial.print(",");
                Serial.println(file.size());
            }
            file.close();
            file = root.openNextFile();
        }
        root.close();
        Serial.println("END_OF_LIST");
    }

    void cleanupOldLogs() {
        File root = SPIFFS.open("/");
        if (!root) return;
        File file = root.openNextFile();
        int fileCount = 0;
        String files[100];
        while (file && fileCount < 100) {
            String fileName = String(file.name());
            if (fileName.endsWith(".txt")) files[fileCount++] = fileName;
            file.close();
            file = root.openNextFile();
        }
        root.close();
        if (fileCount > 10) {
            for (int i = 0; i < fileCount-1; i++) {
                for (int j = i+1; j < fileCount; j++) {
                    if (files[i] > files[j]) {
                        String temp = files[i];
                        files[i] = files[j];
                        files[j] = temp;
                    }
                }
            }
            for (int i = 0; i < fileCount-10; i++) {
                if (SPIFFS.remove(files[i])) Serial.println("Удален старый файл данных: " + files[i]);
            }
        }
    }

    void writeLogToFile() {
        if (currentLogFile == "") {
            currentLogFile = "/log_" + String(millis()) + ".txt";
            measurementCounter = 0;
        }
        File file = SPIFFS.open(currentLogFile, FILE_APPEND);
        if (!file) { Serial.println("Ошибка открытия файла данных"); return; }
        if (file.size() == 0) writeFileHeader(file);
        writeDataRow(file);
        file.close();

        file = SPIFFS.open(currentLogFile, FILE_READ);
        if (file.size() > 100000) {
            file.close();
            finalizeLogFile();
            currentLogFile = "/log_" + String(millis()) + ".txt";
            measurementCounter = 0;
            Serial.println("Создан новый файл данных, старый превысил 100KB");
        } else {
            file.close();
        }
        Serial.println("Данные записаны в файл: " + currentLogFile);
    }

    void finalizeLogFile() {
        if (currentLogFile == "") return;
        File file = SPIFFS.open(currentLogFile, FILE_APPEND);
        if (file) {
            writeFileFooter(file);
            file.close();
            Serial.println("Файл данных завершён: " + currentLogFile);
        }
    }

    void clearAllLogs() {
        if (loggingEnabled) {
            loggingEnabled = false;
            autoStopEnabled = false;
            finalizeLogFile();
        }
        File root = SPIFFS.open("/");
        if (!root) return;
        File file = root.openNextFile();
        while (file) {
            String name = file.name();
            if (name.endsWith(".txt")) {
                SPIFFS.remove("/" + name);
                Serial.print("Удалён: "); Serial.println(name);
            }
            file.close();
            file = root.openNextFile();
        }
        root.close();
        currentLogFile = "";
        Serial.println("Все файлы данных удалены");
    }

    String getLogStatusText() {
        if (!loggingEnabled) return "[Остановлено] Запись данных остановлена";
        if (autoStopEnabled && logDuration > 0) {
            unsigned long elapsed = millis() - logStartTime;
            if (elapsed >= logDuration) return "[Готово] Запись данных завершена";
            return "[Активно] Запись данных активна";
        }
        return "[Активно] Запись данных активна";
    }

    String getLogRemainingTime() {
        if (!loggingEnabled || !autoStopEnabled || logDuration <= 0) return "0";
        unsigned long elapsed = millis() - logStartTime;
        return (elapsed >= logDuration) ? "0" : String(logDuration - elapsed);
    }

    String listLogsJSON() {
        String json = "{\"files\":[";
        File root = SPIFFS.open("/");
        File file = root.openNextFile();
        bool first = true;
        while (file) {
            String fileName = String(file.name());
            if (fileName.endsWith(".txt")) {
                if (!first) json += ",";
                if (fileName.startsWith("/")) fileName = fileName.substring(1);
                json += "{\"name\":\"" + fileName + "\",\"size\":" + String(file.size()) + "}";
                first = false;
            }
            file.close();
            file = root.openNextFile();
        }
        root.close();
        json += "]}";
        return json;
    }

    String getCurrentLogFile() { return currentLogFile; }
};

unsigned long LogManager::measurementCounter = 0;

#endif