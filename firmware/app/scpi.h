#ifndef APP_SCPI_H_
#define APP_SCPI_H_

#include <stdbool.h>
#include <stdint.h>

extern bool g_rwl; // Remote With Lock (disables front panel keys until SYST:LOC)

void scpi_init(void);
void scpi_process_line(char *line);

#endif
