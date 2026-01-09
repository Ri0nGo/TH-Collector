#ifndef MODEL_H
#define MODEL_H

struct TempHumData
{
    float temperature;
    float humidity;
    float heatIndex; // 体感温度
    bool valid;
};

struct TempHumPayload
{
    const char *key;  // 设备key
    const int ts;     // 时间戳
    TempHumData data; // 内部data对象
};

enum ResultCode
{
    RES_OK = 0,
    RES_TIMEOUT = 1,
    RES_FAIL = 2,
};

struct OperationResult
{
    int code;
    const char *msg;
};

#endif // MODEL_H
