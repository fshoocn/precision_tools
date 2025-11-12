#include "PrecisionSleepExport.h"
#include "PrecisionSleep.h"

// Note: ScheduledExecutor exports are in ScheduledExecutorExport.cpp

extern "C" {

PRECISIONSLEEP_API bool PrecisionSleep_initialize() {
    return PrecisionSleep::initialize();
}

PRECISIONSLEEP_API void PrecisionSleep_cleanup() {
    PrecisionSleep::cleanup();
}

PRECISIONSLEEP_API bool PrecisionSleep_sleep(double milliseconds) {
    return PrecisionSleep::sleep(milliseconds);
}

}

