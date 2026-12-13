#include "bms.h"

/* Capability null implementation for boards without a BMS link. */
int bms_init(void) { return -1; }
int bms_read_soc(uint16_t *soc) { (void)soc; return -1; }
int bms_read_soh(uint16_t *soh) { (void)soh; return -1; }
