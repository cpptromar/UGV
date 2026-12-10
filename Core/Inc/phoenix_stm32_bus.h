#ifndef PHOENIX_STM32_BUS_H
#define PHOENIX_STM32_BUS_H

#include "i2c.h"
#include "sensor_manager.h"

/* Import only after verifying the actual CubeIDE project. */
SensorBus phoenix_stm32_bus(I2C_HandleTypeDef *i2c);

#endif
