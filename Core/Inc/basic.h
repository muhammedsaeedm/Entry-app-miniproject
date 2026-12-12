#ifndef BASIC_H_
#define BASIC_H_

#include <stdint.h>
#include <stdbool.h>

#define BASIC_MAX_LINES   160
#define BASIC_MAX_TEXT    6144

typedef void (*basic_print_fn)(const char *s);

void basic_init(basic_print_fn print_cb);
void basic_clear(void);
bool basic_set_line(int line_num, const char *code);
void basic_load_demo(void);
bool basic_load_file(const char *path);
bool basic_save_file(const char *path);
void basic_list(void);
void basic_run(void);
const char *basic_get_text(int *out_len);
void basic_load_from_buffer(const char *buf, int len);

#endif
