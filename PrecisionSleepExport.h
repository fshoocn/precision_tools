#ifndef PRECISIONSLEEPEXPORT_H
#define PRECISIONSLEEPEXPORT_H

#if defined(_WIN32)
    #ifdef PRECISIONSLEEP_EXPORTS
        #define PRECISIONSLEEP_API __declspec(dllexport)
    #else
        #define PRECISIONSLEEP_API __declspec(dllimport)
    #endif
#else
    #define PRECISIONSLEEP_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

PRECISIONSLEEP_API bool PrecisionSleep_initialize();
PRECISIONSLEEP_API void PrecisionSleep_cleanup();
PRECISIONSLEEP_API bool PrecisionSleep_sleep(double milliseconds);

#ifdef __cplusplus
}
#endif

#endif // PRECISIONSLEEPEXPORT_H

