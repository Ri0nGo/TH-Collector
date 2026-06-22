#ifndef JSONHELPER_H
#define JSONHELPER_H

#include <time.h>
#include <Arduino.h>
#include "model.h"

class TimeHelper
{
public:
    // 获取当前时间（链式调用入口）
    static TimeHelper now()
    {
        return TimeHelper();
    }

    // 是否已同步 NTP
    bool isValid() const
    {
        return time(nullptr) > 1700000000;
    }

    // 秒级时间戳（UTC 或 本地，取决于 configTime）
    time_t timestamp() const
    {
        time_t now = time(nullptr);
        if (now < 1700000000)
            return 0;
        return now;
    }

    // 格式化时间
    String format(const char *fmt = "%Y-%m-%d %H:%M:%S") const
    {
        time_t now = time(nullptr);
        if (now < 1700000000)
            return "NTP not synced";

        struct tm t;
        localtime_r(&now, &t);

        char buf[64];
        strftime(buf, sizeof(buf), fmt, &t);
        return String(buf);
    }

private:
    TimeHelper() {} // 不缓存时间
};
void buildTempHumPayloadJson(const TempHumPayload &payload, int ts, const DeviceConfig &config, char *buffer, size_t len)
{
    snprintf(buffer, len,
             "{\"key\":\"%s\",\"ts\":%d,\"data\":{\"%s\":%.2f,\"%s\":%.2f,\"%s\":%.2f}}",
             payload.key,
             ts,
             config.temperatureKey.c_str(),
             payload.data.temperature,
             config.humidityKey.c_str(),
             payload.data.humidity,
             config.heatIndexKey.c_str(),
             payload.data.heatIndex);
}

void buildDeviceStatusPayloadJson(char *buffer, int ts, const char *key, size_t len)
{
    snprintf(buffer, len,
             "{\"key\":\"%s\",\"ts\":%d}",
             key,
             ts);
}

#endif
