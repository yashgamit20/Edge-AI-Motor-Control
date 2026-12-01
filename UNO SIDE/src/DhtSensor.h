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

    float         temperatureC() const { return _temperatureC; }
    float         humidity()     const { return _humidity; }
    bool          isValid()      const { return _valid; }
    unsigned long ageMs(unsigned long nowMs) const;
    uint8_t       consecutiveFailures() const { return _consecutiveFailures; }

private:
    DHT           _dht;
    float         _temperatureC;
    float         _humidity;
    bool          _valid;
    uint8_t       _consecutiveFailures;
    unsigned long _lastReadTime;
    unsigned long _lastSuccessTime;

    static const unsigned long READ_INTERVAL_MS = 2500;
};

#endif /* DHT_SENSOR_H */
