#ifndef SENSOR_MANAGER_H
#define SENSOR_MANAGER_H

#include "phoenix_types.h"
#include "gas_index.h"

typedef enum { DEV_SHT40, DEV_SGP41, DEV_SCD41, DEV_SPS30, DEV_CO, DEV_COUNT } SensorDevice;
typedef enum { BUS_OK, BUS_NACK, BUS_TIMEOUT, BUS_ERROR } BusResult;
typedef enum { HEALTH_ABSENT, HEALTH_PREPARING, HEALTH_QUALIFIED, HEALTH_DEGRADED, HEALTH_FAULT } SensorHealth;
typedef enum { ACQ_OK, ACQ_NOT_READY, ACQ_BUS, ACQ_CRC, ACQ_RANGE, ACQ_PROTOCOL } AcquisitionResult;
typedef enum { COMP_DEFAULT, COMP_SCD41, COMP_SHT40 } CompensationSource;

/* Synchronous, bounded transfers. All addresses here are unshifted 7-bit.
 * Only the platform adapter shifts them for STM32 HAL. */
typedef struct
{
    void *context;
    BusResult (*probe)(void *, uint8_t);
    BusResult (*write)(void *, uint8_t, const uint8_t *, size_t);
    BusResult (*read)(void *, uint8_t, uint8_t *, size_t);
    uint32_t (*now_ms)(void *);
} SensorBus;

typedef enum
{
    STEP_PROBE, STEP_RESET, STEP_START, STEP_IDLE, STEP_REPLY,
    STEP_DATA_COMMAND, STEP_DATA_REPLY, STEP_CO_REGISTER
} AcquisitionStep;

typedef struct
{
    AcquisitionStep step;
    SensorHealth health;
    AcquisitionResult last_result;
    BusResult last_bus;
    uint32_t wait_start_ms, wait_ms, started_ms, command_ms;
    uint32_t epoch, last_sample_ms, samples, errors;
    uint8_t conditioning_count;
    bool conditioning, initialized, has_sample;
    CompensationSource compensation;
} SensorDeviceState;

typedef struct
{
    SensorBus bus;
    SensorDeviceState device[DEV_COUNT];
    SensorSnapshot raw;
    unsigned next_device;
    GasIndex voc_algorithm, nox_algorithm;
    SensorSample gas_index[2]; /* VOC and NOx, dimensionless */
    bool sgp_index_started;
    uint32_t sgp_index_command_ms;
} SensorManager;

bool sensor_manager_init(SensorManager *manager, SensorBus bus);
/* At most one bus transfer per call, no deliberate blocking waits. */
void sensor_manager_service(SensorManager *manager);
/* Snapshot with explicit freshness checks. Does not advance timestamps. */
void sensor_manager_snapshot(const SensorManager *manager, SensorSnapshot *out);
uint8_t sensor_crc8(const uint8_t *data, size_t length);

#endif
