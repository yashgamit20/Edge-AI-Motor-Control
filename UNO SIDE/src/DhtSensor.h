#ifndef DHT_SENSOR_H
#define DHT_SENSOR_H

#include <Arduino.h>
#include <DHT.h>

class DhtSensor
{
public:
    DhtSensor(uint8_t pin, uint8_t type);
    void begin();
    void update();

    float temperatureC() const { return _temperatureC; }
    float humidity()     const { return _humidity; }
    bool  isValid()      const { return _valid; }

private:
    DHT           _dht;
    float         _temperatureC;
    float         _humidity;
    bool          _valid;
    unsigned long _lastReadTime;

    static const unsigned long READ_INTERVAL_MS = 2000;
};

#endif