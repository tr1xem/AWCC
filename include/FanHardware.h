#pragma once
#include <string>
#include <vector>

struct SensorReading {
    std::string name;
    int value;
};

// What the fan curve needs of the machine. Thermals is the real one; the tests
// stand in for it.
class FanHardware {
  public:
    virtual ~FanHardware() = default;
    virtual std::vector<SensorReading> readTemps() = 0; // "CPU" and "GPU"
    virtual int getCpuBoost() = 0;                      // -1 if unreadable
    virtual int getGpuBoost() = 0;
    virtual void setCpuBoost(int boost) = 0;
    virtual void setGpuBoost(int boost) = 0;
    virtual bool isGmodeActive() = 0;
};
