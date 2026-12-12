/* USB Host HID stack fetched from GitHub: https://github.com/hathach/tinyusb (tag 0.21.0) */
#include "usb_input.h"
#include "main.h"
#include "tusb.h"
#include <string.h>
#include <stdio.h>

#define KEY_QUEUE_SIZE    32
#define MOUSE_QUEUE_SIZE  16
#define MAX_HID_SLOTS     8
#define MAX_REPORT_INFO   4

static uint8_t const s_keycode2ascii[128][2] = { HID_KEYCODE_TO_ASCII };

typedef struct {
  bool in_use;
  uint8_t dev_addr;
  uint8_t instance;
  uint8_t protocol;
  uint8_t report_count;
  tuh_hid_report_info_t report_info[MAX_REPORT_INFO];
  hid_keyboard_report_t prev_kbd;
  uint8_t prev_buttons;
} hid_slot_t;

static hid_slot_t s_slots[MAX_HID_SLOTS];

static volatile uint16_t s_key_q[KEY_QUEUE_SIZE];
static volatile uint8_t s_key_head = 0;
static volatile uint8_t s_key_tail = 0;

static uint8_t s_repeat_hid_code = 0;
static uint8_t s_repeat_mod = 0;
static uint32_t s_repeat_next_ms = 0;
static bool s_caps_lock = false;

static mouse_state_t s_mouse = { 160, 120, 0, 0 };
static uint8_t s_mouse_mult = 1u;
static mouse_event_t s_mouse_q[MOUSE_QUEUE_SIZE];
static volatile uint8_t s_mouse_head = 0;
static volatile uint8_t s_mouse_tail = 0;

static void key_push(uint16_t k) {
  if (k == 0) return;
  uint8_t next = (uint8_t)((s_key_head + 1u) % KEY_QUEUE_SIZE);
  if (next != s_key_tail) {
    s_key_q[s_key_head] = k;
    s_key_head = next;
  }
}

static void mouse_push_event(int16_t x, int16_t y, uint8_t btn, bool pressed) {
  uint8_t next = (uint8_t)((s_mouse_head + 1u) % MOUSE_QUEUE_SIZE);
  if (next != s_mouse_tail) {
    s_mouse_q[s_mouse_head].x = x;
    s_mouse_q[s_mouse_head].y = y;
    s_mouse_q[s_mouse_head].button = btn;
    s_mouse_q[s_mouse_head].pressed = pressed;
    s_mouse_head = next;
  }
}

static uint16_t translate_hid_key(uint8_t code, uint8_t mod) {
  if (code == 0u) return 0u;

  bool shift = (mod & (KEYBOARD_MODIFIER_LEFTSHIFT | KEYBOARD_MODIFIER_RIGHTSHIFT)) != 0;
  bool ctrl  = (mod & (KEYBOARD_MODIFIER_LEFTCTRL  | KEYBOARD_MODIFIER_RIGHTCTRL))  != 0;

  switch (code) {
    case HID_KEY_ENTER:
    case HID_KEY_KEYPAD_ENTER:    return KEY_ENTER;
    case HID_KEY_ESCAPE:          return KEY_ESC;
    case HID_KEY_BACKSPACE:       return KEY_BS;
    case HID_KEY_TAB:             return KEY_TAB;
    case HID_KEY_ARROW_UP:        return KEY_UP;
    case HID_KEY_ARROW_DOWN:      return KEY_DOWN;
    case HID_KEY_ARROW_LEFT:      return KEY_LEFT;
    case HID_KEY_ARROW_RIGHT:     return KEY_RIGHT;
    case HID_KEY_HOME:            return KEY_HOME;
    case HID_KEY_END:             return KEY_END;
    case HID_KEY_PAGE_UP:         return KEY_PGUP;
    case HID_KEY_PAGE_DOWN:       return KEY_PGDN;
    case HID_KEY_DELETE:          return KEY_DEL;
    case HID_KEY_INSERT:          return KEY_INS;
    case HID_KEY_F1:              return KEY_F1;
    case HID_KEY_F2:              return KEY_F2;
    case HID_KEY_F3:              return KEY_F3;
    case HID_KEY_F4:              return KEY_F4;
    case HID_KEY_F5:              return KEY_F5;
    case HID_KEY_F6:              return KEY_F6;
    case HID_KEY_F7:              return KEY_F7;
    case HID_KEY_F8:              return KEY_F8;
    case HID_KEY_F9:              return KEY_F9;
    case HID_KEY_F10:             return KEY_F10;
    case HID_KEY_F11:             return KEY_F11;
    case HID_KEY_F12:             return KEY_F12;
    default: break;
  }

  if (code >= HID_KEY_KEYPAD_1 && code <= HID_KEY_KEYPAD_9) {
    return (uint16_t)('1' + (code - HID_KEY_KEYPAD_1));
  }
  if (code == HID_KEY_KEYPAD_0) return '0';
  if (code == HID_KEY_KEYPAD_DECIMAL) return '.';
  if (code == HID_KEY_KEYPAD_DIVIDE) return '/';
  if (code == HID_KEY_KEYPAD_MULTIPLY) return '*';
  if (code == HID_KEY_KEYPAD_SUBTRACT) return '-';
  if (code == HID_KEY_KEYPAD_ADD) return '+';

  if (code < 128u) {
    uint8_t ch = s_keycode2ascii[code][shift ? 1 : 0];
    if (s_caps_lock && ch >= 'a' && ch <= 'z') {
      ch = (uint8_t)(ch - 'a' + 'A');
    } else if (s_caps_lock && ch >= 'A' && ch <= 'Z' && shift) {
      ch = (uint8_t)(ch - 'A' + 'a');
    }
    if (ctrl && ch >= 'a' && ch <= 'z') {
      return (uint16_t)(ch - 'a' + 1);
    }
    if (ctrl && ch >= 'A' && ch <= 'Z') {
      return (uint16_t)(ch - 'A' + 1);
    }
    if (ch == '\r') return KEY_ENTER;
    return ch;
  }
  return 0u;
}

static hid_slot_t *find_slot(uint8_t dev_addr, uint8_t instance) {
  for (int i = 0; i < MAX_HID_SLOTS; i++) {
    if (s_slots[i].in_use && s_slots[i].dev_addr == dev_addr && s_slots[i].instance == instance) {
      return &s_slots[i];
    }
  }
  return NULL;
}

static bool key_in_report(const hid_keyboard_report_t *rep, uint8_t code) {
  for (int i = 0; i < 6; i++) {
    if (rep->keycode[i] == code) return true;
  }
  return false;
}

static void handle_kbd_report(hid_slot_t *slot, const hid_keyboard_report_t *rep) {
  for (int i = 0; i < 6; i++) {
    uint8_t code = rep->keycode[i];
    if (code == 0u) continue;
    if (!key_in_report(&slot->prev_kbd, code)) {
      if (code == HID_KEY_CAPS_LOCK) {
        s_caps_lock = !s_caps_lock;
        uint8_t led = s_caps_lock ? KEYBOARD_LED_CAPSLOCK : 0;
        tuh_hid_set_report(slot->dev_addr, slot->instance, 0, HID_REPORT_TYPE_OUTPUT, &led, 1);
      } else {
        uint16_t k = translate_hid_key(code, rep->modifier);
        key_push(k);
        s_repeat_hid_code = code;
        s_repeat_mod = rep->modifier;
        s_repeat_next_ms = HAL_GetTick() + 420u;
      }
    }
  }

  if (s_repeat_hid_code != 0u && !key_in_report(rep, s_repeat_hid_code)) {
    s_repeat_hid_code = 0u;
  } else {
    s_repeat_mod = rep->modifier;
  }

  slot->prev_kbd = *rep;
}

static void handle_mouse_report(hid_slot_t *slot, const hid_mouse_report_t *rep) {
  int16_t nx = s_mouse.x + (int16_t)rep->x * (int16_t)s_mouse_mult;
  int16_t ny = s_mouse.y + (int16_t)rep->y * (int16_t)s_mouse_mult;
  if (nx < 0) nx = 0;
  if (nx > 319) nx = 319;
  if (ny < 0) ny = 0;
  if (ny > 239) ny = 239;

  s_mouse.x = nx;
  s_mouse.y = ny;
  s_mouse.wheel = (int8_t)(s_mouse.wheel + rep->wheel);

  uint8_t btn = rep->buttons & 0x07u;
  uint8_t changed = btn ^ slot->prev_buttons;
  for (uint8_t mask = 1u; mask <= 4u; mask <<= 1) {
    if (changed & mask) {
      mouse_push_event(nx, ny, mask, (btn & mask) != 0u);
    }
  }
  slot->prev_buttons = btn;
  s_mouse.buttons = btn;
}

void usb_input_init(void) {
  memset(s_slots, 0, sizeof(s_slots));
  s_key_head = s_key_tail = 0;
  s_mouse_head = s_mouse_tail = 0;
  s_mouse.x = 160;
  s_mouse.y = 120;
  s_mouse.buttons = 0;
  s_mouse.wheel = 0;

  __HAL_RCC_GPIOA_CLK_ENABLE();
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  GPIO_InitStruct.Pin = GPIO_PIN_11 | GPIO_PIN_12;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  GPIO_InitStruct.Alternate = GPIO_AF10_OTG_FS;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  __HAL_RCC_USB_OTG_FS_CLK_ENABLE();
  NVIC_SetPriority(OTG_FS_IRQn, 2u);

  tusb_rhport_init_t host_init = {
    .role = TUSB_ROLE_HOST,
    .speed = TUSB_SPEED_FULL
  };
  tusb_init(0, &host_init);
}

void usb_input_task(void) {
  tuh_task();

  if (s_repeat_hid_code != 0u) {
    uint32_t now = HAL_GetTick();
    if ((int32_t)(now - s_repeat_next_ms) >= 0) {
      uint16_t k = translate_hid_key(s_repeat_hid_code, s_repeat_mod);
      key_push(k);
      s_repeat_next_ms = now + 45u;
    }
  }
}

uint16_t usb_key_pop(void) {
  if (s_key_head == s_key_tail) return KEY_NONE;
  uint16_t k = s_key_q[s_key_tail];
  s_key_tail = (uint8_t)((s_key_tail + 1u) % KEY_QUEUE_SIZE);
  return k;
}

uint16_t usb_key_peek(void) {
  if (s_key_head == s_key_tail) return KEY_NONE;
  return s_key_q[s_key_tail];
}

bool usb_key_available(void) {
  return s_key_head != s_key_tail;
}

void usb_mouse_get_state(mouse_state_t *out) {
  if (!out) return;
  *out = s_mouse;
}

bool usb_mouse_pop_event(mouse_event_t *out) {
  if (s_mouse_head == s_mouse_tail) return false;
  *out = s_mouse_q[s_mouse_tail];
  s_mouse_tail = (uint8_t)((s_mouse_tail + 1u) % MOUSE_QUEUE_SIZE);
  return true;
}

void usb_mouse_set_speed(uint8_t mult) {
  if (mult < 1u) mult = 1u;
  if (mult > 3u) mult = 3u;
  s_mouse_mult = mult;
}

void usb_mouse_inject(int16_t dx, int16_t dy, uint8_t btn_mask, bool click_pulse) {
  int16_t nx = s_mouse.x + dx;
  int16_t ny = s_mouse.y + dy;
  if (nx < 0) nx = 0;
  if (nx > 319) nx = 319;
  if (ny < 0) ny = 0;
  if (ny > 239) ny = 239;
  s_mouse.x = nx;
  s_mouse.y = ny;
  s_mouse.buttons = btn_mask & 0x07u;
  if (click_pulse && btn_mask) {
    mouse_push_event(nx, ny, btn_mask, true);
    mouse_push_event(nx, ny, btn_mask, false);
  }
}

bool usb_kbd_connected(void) {
  for (int i = 0; i < MAX_HID_SLOTS; i++) {
    if (s_slots[i].in_use && s_slots[i].protocol == HID_ITF_PROTOCOL_KEYBOARD) return true;
  }
  return false;
}

bool usb_mouse_connected(void) {
  for (int i = 0; i < MAX_HID_SLOTS; i++) {
    if (s_slots[i].in_use && s_slots[i].protocol == HID_ITF_PROTOCOL_MOUSE) return true;
  }
  return false;
}

uint8_t usb_hid_device_count(void) {
  uint8_t cnt = 0;
  for (int i = 0; i < MAX_HID_SLOTS; i++) {
    if (s_slots[i].in_use) cnt++;
  }
  return cnt;
}

void tuh_hid_mount_cb(uint8_t dev_addr, uint8_t instance, uint8_t const *desc_report, uint16_t desc_len) {
  hid_slot_t *slot = NULL;
  for (int i = 0; i < MAX_HID_SLOTS; i++) {
    if (!s_slots[i].in_use) {
      slot = &s_slots[i];
      break;
    }
  }
  if (!slot) return;

  memset(slot, 0, sizeof(*slot));
  slot->in_use = true;
  slot->dev_addr = dev_addr;
  slot->instance = instance;
  slot->protocol = tuh_hid_interface_protocol(dev_addr, instance);

  if (slot->protocol == HID_ITF_PROTOCOL_NONE && desc_report && desc_len) {
    slot->report_count = tuh_hid_parse_report_descriptor(slot->report_info, MAX_REPORT_INFO, desc_report, desc_len);
  }

  char dbg[64];
  snprintf(dbg, sizeof(dbg), "[USB] HID mount addr=%u inst=%u proto=%u\r\n",
           dev_addr, instance, slot->protocol);
  debug_print(dbg);

  tuh_hid_receive_report(dev_addr, instance);
}

void tuh_hid_umount_cb(uint8_t dev_addr, uint8_t instance) {
  hid_slot_t *slot = find_slot(dev_addr, instance);
  if (slot) {
    char dbg[56];
    snprintf(dbg, sizeof(dbg), "[USB] HID umount addr=%u inst=%u\r\n", dev_addr, instance);
    debug_print(dbg);
    if (slot->protocol == HID_ITF_PROTOCOL_KEYBOARD) {
      s_repeat_hid_code = 0u;
    }
    memset(slot, 0, sizeof(*slot));
  }
}

void tuh_hid_report_received_cb(uint8_t dev_addr, uint8_t instance, uint8_t const *report, uint16_t len) {
  hid_slot_t *slot = find_slot(dev_addr, instance);
  if (slot && report && len > 0u) {
    if (slot->protocol == HID_ITF_PROTOCOL_KEYBOARD && len >= sizeof(hid_keyboard_report_t)) {
      handle_kbd_report(slot, (const hid_keyboard_report_t *)report);
    } else if (slot->protocol == HID_ITF_PROTOCOL_MOUSE && len >= 3u) {
      hid_mouse_report_t mrep = {0};
      mrep.buttons = report[0];
      mrep.x = (int8_t)report[1];
      mrep.y = (int8_t)report[2];
      mrep.wheel = (len >= 4u) ? (int8_t)report[3] : 0;
      handle_mouse_report(slot, &mrep);
    } else if (slot->protocol == HID_ITF_PROTOCOL_NONE && slot->report_count > 0u) {
      uint8_t rpt_id = report[0];
      const tuh_hid_report_info_t *info = NULL;
      uint8_t offset = 0u;
      for (uint8_t i = 0; i < slot->report_count; i++) {
        if (slot->report_info[i].report_id == 0u) {
          info = &slot->report_info[i];
          offset = 0u;
          break;
        }
        if (slot->report_info[i].report_id == rpt_id) {
          info = &slot->report_info[i];
          offset = 1u;
          break;
        }
      }
      if (info && info->usage_page == HID_USAGE_PAGE_DESKTOP && len >= offset) {
        uint16_t rem = (uint16_t)(len - offset);
        if (info->usage == HID_USAGE_DESKTOP_KEYBOARD && rem >= sizeof(hid_keyboard_report_t)) {
          handle_kbd_report(slot, (const hid_keyboard_report_t *)(report + offset));
        } else if (info->usage == HID_USAGE_DESKTOP_MOUSE && rem >= 3u) {
          hid_mouse_report_t mrep = {0};
          mrep.buttons = report[offset + 0u];
          mrep.x = (int8_t)report[offset + 1u];
          mrep.y = (int8_t)report[offset + 2u];
          mrep.wheel = (rem >= 4u) ? (int8_t)report[offset + 3u] : 0;
          handle_mouse_report(slot, &mrep);
        }
      }
    }
  }
  tuh_hid_receive_report(dev_addr, instance);
}
