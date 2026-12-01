#include "telemetry.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


bool telemetry_parse(const char *line, telemetry_t *out) {
  if (line == NULL || out == NULL)
    return false;
  if (strncmp(line, "DATA,", 5) != 0)
    return false;

  char buf[128];
  strncpy(buf, line, sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = '\0';

  char *save = NULL;
  char *tok = strtok_r(buf, ",", &save);

  int field = 0;
  float t_motor = 0, t_amb = 0, hum = 0;
  unsigned int vib = 0;
  int motor = 0;

  while (tok != NULL) {
    switch (field) {
    case 0:
      if (strcmp(tok, "DATA") != 0)
        return false;
      break;
    case 1:
      t_motor = strtof(tok, NULL);
      break;
    case 2:
      t_amb = strtof(tok, NULL);
      break;
    case 3:
      hum = strtof(tok, NULL);
      break;
    case 4:
      vib = (unsigned int)strtoul(tok, NULL, 10);
      break;
    case 5:
      motor = (strcmp(tok, "RUNNING") == 0) ? 1 : 0;
      break;
    default:
      return false;
    }
    field++;
    tok = strtok_r(NULL, ",", &save);
  }

  if (field != 6)
    return false;
  if (isnan(t_motor) || isnan(t_amb) || isnan(hum))
    return false;

  out->t_motor = t_motor;
  out->t_amb = t_amb;
  out->humidity = hum;
  out->vib = vib;
  out->motor_on = motor;
  return true;
}