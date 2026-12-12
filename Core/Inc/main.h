#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

#include "stm32f4xx_hal.h"
#include <stdint.h>
#include <stdbool.h>

#define VGA_HSYNC_Pin       GPIO_PIN_0
#define VGA_HSYNC_Port      GPIOA
#define VGA_VSYNC_Pin       GPIO_PIN_1
#define VGA_VSYNC_Port      GPIOA

#define VGA_R_Pin           GPIO_PIN_0
#define VGA_G_Pin           GPIO_PIN_1
#define VGA_B_Pin           GPIO_PIN_2
#define VGA_RGB_Port        GPIOC

#define SD_CS_Pin           GPIO_PIN_12
#define SD_CS_Port          GPIOB
#define SD_SCK_Pin          GPIO_PIN_13
#define SD_MISO_Pin         GPIO_PIN_14
#define SD_MOSI_Pin         GPIO_PIN_15
#define SD_SPI_Port         GPIOB

#define LD2_Pin             GPIO_PIN_5
#define LD2_Port            GPIOA
#define B1_Pin              GPIO_PIN_13
#define B1_Port             GPIOC

#define USER_LED1_Port      GPIOB
#define USER_LED1_Pin       GPIO_PIN_5
#define USER_LED2_Port      GPIOB
#define USER_LED2_Pin       GPIO_PIN_4
#define USER_LED3_Port      GPIOB
#define USER_LED3_Pin       GPIO_PIN_10
#define USER_LED4_Port      GPIOA
#define USER_LED4_Pin       GPIO_PIN_8
#define USER_LED5_Port      GPIOA
#define USER_LED5_Pin       GPIO_PIN_9

extern SPI_HandleTypeDef hspi2;
extern UART_HandleTypeDef huart2;

void Error_Handler(void);
void debug_print(const char *s);

#ifdef __cplusplus
}
#endif

#endif
