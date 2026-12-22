// Commander X16 Emulator
// Copyright (c) 2019 Michael Steil
// All rights reserved. License: 2-clause BSD

#ifndef _FAKE6502_H_
#define _FAKE6502_H_

#include <stdint.h>

// Interrupt context tracking, so a debugger can tell whether the machine is
// inside a handler and where it will return to.
#include "irq_ctx.h"

#ifdef __cplusplus
extern "C" {
#endif

extern void reset6502(bool c816);
extern void step6502();
extern void exec6502(uint32_t tickcount);
extern void irq6502();
// Make the next irq6502() decide on the registers as they stand, not on the
// last instruction's poll: for an interrupt raised from outside a step.
void cpu_irq_poll_sync(void);
extern void nmi6502();
extern uint32_t clockticks6502;
extern uint8_t cpu_bus_index;
extern uint32_t cpu_step_base;
extern uint8_t waiting;
extern bool warn_rockwell;

#ifdef __cplusplus
}
#endif

#endif
