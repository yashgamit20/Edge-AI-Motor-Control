#include "DhtSensor.h"
#include "edgeai_config.h"

DhtSensor::DhtSensor(uint8_t pin, uint8_t type) : _dht(pin, type)
{
    _temperatureC        = 0.0f;
    _humidity            = 0.0f;
    _valid               = false;
    _consecutiveFailures = 0U;
    _lastReadTime        = 0;
    _lastSuccessTime     = 0;
}

void DhtSensor::begin()
{
    _dht.begin();
    unsigned long now = millis();
    _lastReadTime    = now - READ_INTERVAL_MS;
    _lastSuccessTime = now;
}

void DhtSensor::update()
{
    unsigned long now = millis();
    if (now - _lastReadTime < READ_INTERVAL_MS) {
        return;
    }
    _lastReadTime = now;

    float h = _dht.readHumidity();
    float t = _dht.readTemperature();

    if (isnan(h) || isnan(t) ||
        t < EDGEAI_TEMP_MIN_VALID_C || t > EDGEAI_TEMP_MAX_VALID_C ||
        h < 0.0f || h > 100.0f) {
        if (_consecutiveFailures < 255U) {
            _consecutiveFailures++;
        }
        /* Keep _valid true for a single transient glitch, mark invalid after 2 failures */
        if (_consecutiveFailures >= 2U) {
            _valid = false;
        }
        return;
    }

    _humidity            = h;
    _temperatureC        = t;
    _valid               = true;
    _consecutiveFailures = 0U;
    _lastSuccessTime     = now;
}

unsigned long DhtSensor::ageMs(unsigned long nowMs) const
{
    return nowMs - _lastSuccessTime;
}
