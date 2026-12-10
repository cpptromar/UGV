#include "phoenix_stm32_bus.h"

#define I2C_TRANSFER_TIMEOUT_MS 25U
#define I2C_PROBE_TIMEOUT_MS 10U

static BusResult bus_result(I2C_HandleTypeDef *i2c, HAL_StatusTypeDef result)
{
    if (result == HAL_OK) { return BUS_OK; }
    if (result == HAL_TIMEOUT) { return BUS_TIMEOUT; }
    if (result == HAL_ERROR && HAL_I2C_GetError(i2c) == HAL_I2C_ERROR_AF)
    { return BUS_NACK; }
    return BUS_ERROR;
}

static BusResult probe(void *context, uint8_t address)
{
    I2C_HandleTypeDef *i2c = context;
    return bus_result(i2c, HAL_I2C_IsDeviceReady(i2c,
        (uint16_t)((uint16_t)address << 1), 1U, I2C_PROBE_TIMEOUT_MS));
}

static BusResult write_data(void *context, uint8_t address,
                            const uint8_t *data, size_t length)
{
    I2C_HandleTypeDef *i2c = context;
    if (length == 0U || length > 10U) { return BUS_ERROR; }
    /* HAL uses a mutable TX pointer; copy rather than casting away const. */
    uint8_t tx[10];
    for (size_t i = 0; i < length; ++i) { tx[i] = data[i]; }
    return bus_result(i2c, HAL_I2C_Master_Transmit(i2c,
        (uint16_t)((uint16_t)address << 1), tx, (uint16_t)length,
        I2C_TRANSFER_TIMEOUT_MS));
}

static BusResult read_data(void *context, uint8_t address,
                           uint8_t *data, size_t length)
{
    I2C_HandleTypeDef *i2c = context;
    if (length == 0U || length > 60U) { return BUS_ERROR; }
    return bus_result(i2c, HAL_I2C_Master_Receive(i2c,
        (uint16_t)((uint16_t)address << 1), data, (uint16_t)length,
        I2C_TRANSFER_TIMEOUT_MS));
}

static uint32_t tick_ms(void *context)
{
    (void)context;
    return HAL_GetTick();
}

SensorBus phoenix_stm32_bus(I2C_HandleTypeDef *i2c)
{
    return (SensorBus){i2c, probe, write_data, read_data, tick_ms};
}
