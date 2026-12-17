#pragma once
// MCU include dispatcher: F072 builds pull the small hand-written register
// map, everything else the full CMSIS-style F722 header.
#ifdef STM32F072xx
#include "stm32f072xx.h"
#else
#include "stm32f7xx.h"
#endif
