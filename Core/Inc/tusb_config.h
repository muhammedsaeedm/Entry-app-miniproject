/* USB Host HID stack fetched from GitHub: https://github.com/hathach/tinyusb (tag 0.21.0) */
#ifndef TUSB_CONFIG_H_
#define TUSB_CONFIG_H_

#ifdef __cplusplus
extern "C" {
#endif

#define CFG_TUSB_MCU              OPT_MCU_STM32F4
#define CFG_TUSB_OS               OPT_OS_NONE
#define CFG_TUSB_DEBUG            0

#define CFG_TUH_MEM_SECTION
#define CFG_TUH_MEM_ALIGN         __attribute__((aligned(4)))

#define CFG_TUH_ENABLED           1
#define BOARD_TUH_RHPORT          0
#define BOARD_TUH_MAX_SPEED       OPT_MODE_FULL_SPEED
#define CFG_TUH_MAX_SPEED         BOARD_TUH_MAX_SPEED

#define CFG_TUH_ENUMERATION_BUFSIZE 256

#define CFG_TUH_HUB               1
#define CFG_TUH_CDC               0
#define CFG_TUH_HID               4
#define CFG_TUH_MSC               0
#define CFG_TUH_VENDOR            0

#define CFG_TUH_DEVICE_MAX        5

#define CFG_TUH_HID_EP_BUFSIZE    64

#ifdef __cplusplus
}
#endif

#endif
