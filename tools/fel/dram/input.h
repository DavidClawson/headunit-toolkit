/* input.h: one event queue for touch (GT911) and front-panel keys (MCU). */
#pragma once
#include <stdint.h>

enum { EV_TOUCH_DOWN = 1, EV_TOUCH_MOVE, EV_TOUCH_UP, EV_KEY };
typedef struct { uint8_t type; uint8_t key; int16_t x, y; uint32_t ms; } event;

int  input_init(void);              /* 0 ok; touch failure is reported but keys still work */
int  input_next(event *e);
void input_touch_pause(int on);    /* 1: leave the GT911 alone (CarPlay reads it); keys still come */
uint32_t input_t0(void);            /* millis() when input_init ran: event ms are relative to it */          /* poll the sources, then pop one event; 0 if none */
