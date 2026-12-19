#include "Controls.h"
#include "Robot.h"
#include "Modes.h"
#include "Sensors.h"

Controls controls;

void Controls::update(uint32_t now) {
  (void)now;
  if (sensors.keyEvent()) keyCycle_();
}

// زر اللوحة: خط ← تجنّب ← متابعة ← رقص ← خمول
void Controls::keyCycle_() {
  uint8_t next;
  switch (modes.mode()) {
    case MODE_LINE:     next = MODE_OBSTACLE; break;
    case MODE_OBSTACLE: next = MODE_FOLLOW;   break;
    case MODE_FOLLOW:   next = MODE_DANCE;    break;
    case MODE_DANCE:    next = MODE_STANDBY;  break;
    default:            next = MODE_LINE;     break;
  }
  modes.setMode(next, 0);
}
