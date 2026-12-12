/* USB Host HID stack fetched from GitHub: https://github.com/hathach/tinyusb (tag 0.21.0) */
#ifndef USB_INPUT_H_
#define USB_INPUT_H_

#include <stdint.h>
#include <stdbool.h>

typedef enum {
  KEY_NONE   = 0,
  KEY_BS     = 8,
  KEY_TAB    = 9,
  KEY_ENTER  = 10,
  KEY_ESC    = 27,

  KEY_UP     = 0x80,
  KEY_DOWN   = 0x81,
  KEY_LEFT   = 0x82,
  KEY_RIGHT  = 0x83,
  KEY_HOME   = 0x84,
  KEY_END    = 0x85,
  KEY_PGUP   = 0x86,
  KEY_PGDN   = 0x87,
  KEY_DEL    = 0x88,
  KEY_INS    = 0x89,

  KEY_F1     = 0x90,
  KEY_F2     = 0x91,
  KEY_F3     = 0x92,
  KEY_F4     = 0x93,
  KEY_F5     = 0x94,
  KEY_F6     = 0x95,
  KEY_F7     = 0x96,
  KEY_F8     = 0x97,
  KEY_F9     = 0x98,
  KEY_F10    = 0x99,
  KEY_F11    = 0x9A,
  KEY_F12    = 0x9B,

  KEY_CTRL_C = 0x03,
  KEY_CTRL_L = 0x0C,
  KEY_CTRL_N = 0x0E,
  KEY_CTRL_Q = 0x11,
  KEY_CTRL_R = 0x12,
  KEY_CTRL_S = 0x13,
  KEY_CTRL_X = 0x18
} key_code_t;

typedef struct {
  int16_t x;
  int16_t y;
  uint8_t buttons;
  int8_t  wheel;
} mouse_state_t;

typedef struct {
  int16_t x;
  int16_t y;
  uint8_t button;
  bool    pressed;
} mouse_event_t;

void usb_input_init(void);
void usb_input_task(void);

uint16_t usb_key_pop(void);
uint16_t usb_key_peek(void);
bool usb_key_available(void);

void usb_mouse_get_state(mouse_state_t *out);
bool usb_mouse_pop_event(mouse_event_t *out);
void usb_mouse_inject(int16_t dx, int16_t dy, uint8_t btn_mask, bool click_pulse);
void usb_mouse_set_speed(uint8_t mult);

bool usb_kbd_connected(void);
bool usb_mouse_connected(void);
uint8_t usb_hid_device_count(void);

#endif
