#ifndef CPU6502_H
#define CPU6502_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

typedef void (*CpuWriteHook)(void *userdata, uint16_t addr, uint8_t val);

typedef struct {
    uint8_t  a, x, y, sp, p;
    uint16_t pc;
    uint8_t  mem[65536];
    uint64_t cycles;

    CpuWriteHook write_hook;
    void        *hook_user;
} Cpu6502;

void cpu6502_init(Cpu6502 *cpu, CpuWriteHook hook, void *userdata);
void cpu6502_reset(Cpu6502 *cpu);

/* Execute JSR to `addr` until matching RTS (or max_cycles reached) */
void cpu6502_jsr(Cpu6502 *cpu, uint16_t addr, uint64_t max_cycles);

/* Two-pass 6502 disassembler for PSID/RSID byte buffers */
typedef struct {
    char **lines;
    int    count;
    int    cap;
} DisasmListing;

bool cpu6502_disasm_sid(const uint8_t *sid_bytes, size_t sid_len, DisasmListing *out);
void cpu6502_disasm_free(DisasmListing *out);

#endif /* CPU6502_H */
