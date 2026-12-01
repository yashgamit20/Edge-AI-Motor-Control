#include "DhtSensor.h"

DhtSensor::DhtSensor(uint8_t pin, uint8_t type) : _dht(pin, type)
{
    _temperatureC = 0.0f;
    _humidity     = 0.0f;
    _valid        = false;
    _lastReadTime = 0;
}

void DhtSensor::begin()
{
    _dht.begin();
    _lastReadTime = millis() - READ_INTERVAL_MS;
}

void DhtSensor::update()
{
    unsigned long now = millis();
    if (now - _lastReadTime < READ_INTERVAL_MS) return;
    _lastReadTime = now;

    float h = _dht.readHumidity();
    float t = _dht.readTemperature();

    if (isnan(h) || isnan(t)) {
        _valid = false;
        return;
    }
    _humidity     = h;
    _temperatureC = t;
    _valid        = true;
}