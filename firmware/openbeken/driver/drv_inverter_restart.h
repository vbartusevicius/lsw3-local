#ifndef DRV_INVERTER_RESTART_H
#define DRV_INVERTER_RESTART_H

// Why the logger started again. The board has to provide these.
#ifdef __cplusplus
extern "C" {
#endif

const char* InverterRestart_Name(void);
// One line for each of the last restarts, the newest last
const char* InverterRestart_Log(void);

#ifdef __cplusplus
}
#endif

#endif
