#include "main.h"
#include "tusb.h"

extern void vga_tim2_irq_handler(void);
extern void vga_dma_irq_handler(void);

volatile uint32_t tusb_ms_ticks = 0;

void NMI_Handler(void) {}

void HardFault_Handler(void)
{
  while (1) {}
}

void MemManage_Handler(void)
{
  while (1) {}
}

void BusFault_Handler(void)
{
  while (1) {}
}

void UsageFault_Handler(void)
{
  while (1) {}
}

void SVC_Handler(void) {}
void DebugMon_Handler(void) {}
void PendSV_Handler(void) {}

void SysTick_Handler(void)
{
  HAL_IncTick();
  tusb_ms_ticks++;
}

uint32_t tusb_time_millis_api(void)
{
  return tusb_ms_ticks;
}

void TIM2_IRQHandler(void)
{
  vga_tim2_irq_handler();
}

void DMA2_Stream5_IRQHandler(void)
{
  vga_dma_irq_handler();
}

void OTG_FS_IRQHandler(void)
{
  tusb_int_handler(0, true);
}
