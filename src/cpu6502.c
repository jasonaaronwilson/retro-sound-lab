#include "cpu6502.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>

#define FLAG_C 0x01
#define FLAG_Z 0x02
#define FLAG_I 0x04
#define FLAG_D 0x08
#define FLAG_B 0x10
#define FLAG_U 0x20
#define FLAG_V 0x40
#define FLAG_N 0x80

void cpu6502_init(Cpu6502 *cpu, CpuWriteHook hook, void *userdata) {
    memset(cpu, 0, sizeof(*cpu));
    cpu->write_hook = hook;
    cpu->hook_user = userdata;
    cpu6502_reset(cpu);
}

void cpu6502_set_stats(Cpu6502 *cpu, Cpu6502Stats *stats) {
    cpu->stats = stats;
}

void cpu6502_reset(Cpu6502 *cpu) {
    cpu->a = cpu->x = cpu->y = 0;
    cpu->sp = 0xFD;
    cpu->p = FLAG_U | FLAG_I;
    cpu->pc = 0;
    cpu->cycles = 0;
}

/* Instruction stream fetch (not counted as data read) */
static inline uint8_t ifetch(Cpu6502 *c, uint16_t addr) {
    return c->mem[addr];
}

static inline uint16_t ifetch16(Cpu6502 *c, uint16_t addr) {
    return (uint16_t)c->mem[addr] | ((uint16_t)c->mem[(uint16_t)(addr + 1)] << 8);
}

/* Data read (counted in stats->read_count) */
static inline uint8_t rd(Cpu6502 *c, uint16_t addr) {
    if (c->stats) c->stats->read_count[addr]++;
    return c->mem[addr];
}

static inline void wr(Cpu6502 *c, uint16_t addr, uint8_t val) {
    c->mem[addr] = val;
    if (c->stats) c->stats->write_count[addr]++;
    if (c->write_hook && addr >= 0xD400 && addr <= 0xD7FF) {
        c->write_hook(c->hook_user, addr, val);
    }
}

static inline void push(Cpu6502 *c, uint8_t v) {
    c->mem[0x0100 + c->sp--] = v;
}

static inline uint8_t pop(Cpu6502 *c) {
    return c->mem[0x0100 + ++c->sp];
}

static inline void set_zn(Cpu6502 *c, uint8_t v) {
    c->p = (c->p & ~(FLAG_Z | FLAG_N)) | (v == 0 ? FLAG_Z : 0) | (v & 0x80 ? FLAG_N : 0);
}

static inline void adc(Cpu6502 *c, uint8_t v) {
    uint16_t sum = (uint16_t)c->a + (uint16_t)v + (c->p & FLAG_C ? 1 : 0);
    bool ov = (~((uint16_t)c->a ^ (uint16_t)v) & ((uint16_t)c->a ^ sum) & 0x80) != 0;
    c->p = (c->p & ~(FLAG_C | FLAG_V)) | (sum > 0xFF ? FLAG_C : 0) | (ov ? FLAG_V : 0);
    c->a = (uint8_t)sum;
    set_zn(c, c->a);
}

static inline void sbc(Cpu6502 *c, uint8_t v) {
    adc(c, (uint8_t)(v ^ 0xFF));
}

static inline void cmp(Cpu6502 *c, uint8_t reg, uint8_t v) {
    uint16_t diff = (uint16_t)reg - (uint16_t)v;
    c->p = (c->p & ~FLAG_C) | (reg >= v ? FLAG_C : 0);
    set_zn(c, (uint8_t)diff);
}

static inline uint8_t  am_imm_val(Cpu6502 *c) { return ifetch(c, c->pc++); }
static inline uint16_t am_zp(Cpu6502 *c)      { return ifetch(c, c->pc++); }
static inline uint16_t am_zpx(Cpu6502 *c)     { return (uint8_t)(ifetch(c, c->pc++) + c->x); }
static inline uint16_t am_zpy(Cpu6502 *c)     { return (uint8_t)(ifetch(c, c->pc++) + c->y); }
static inline uint16_t am_abs(Cpu6502 *c)     { uint16_t a = ifetch16(c, c->pc); c->pc += 2; return a; }
static inline uint16_t am_absx(Cpu6502 *c)    { uint16_t a = ifetch16(c, c->pc); c->pc += 2; return (uint16_t)(a + c->x); }
static inline uint16_t am_absy(Cpu6502 *c)    { uint16_t a = ifetch16(c, c->pc); c->pc += 2; return (uint16_t)(a + c->y); }
static inline uint16_t am_izx(Cpu6502 *c)     {
    uint8_t zp = (uint8_t)(ifetch(c, c->pc++) + c->x);
    return (uint16_t)rd(c, zp) | ((uint16_t)rd(c, (uint8_t)(zp + 1)) << 8);
}
static inline uint16_t am_izy(Cpu6502 *c)     {
    uint8_t zp = ifetch(c, c->pc++);
    uint16_t base = (uint16_t)rd(c, zp) | ((uint16_t)rd(c, (uint8_t)(zp + 1)) << 8);
    return (uint16_t)(base + c->y);
}

static inline void branch(Cpu6502 *c, bool cond) {
    int8_t rel = (int8_t)ifetch(c, c->pc++);
    if (cond) {
        c->pc = (uint16_t)(c->pc + rel);
        if (c->stats) c->stats->jump_target_count[c->pc]++;
        c->cycles++;
    }
}

void cpu6502_jsr(Cpu6502 *c, uint16_t addr, uint64_t max_cycles) {
    if (addr == 0) return;
    uint64_t start_cycles = c->cycles;
    /* Sentinel return address 0xFFFE -> RTS lands at 0xFFFF */
    push(c, 0xFF);
    push(c, 0xFE);
    c->pc = addr;
    if (c->stats) c->stats->jump_target_count[addr]++;

    while ((c->cycles - start_cycles) < max_cycles) {
        if (c->pc == 0xFFFF) break;
        if (c->stats) c->stats->exec_count[c->pc]++;
        uint8_t op = ifetch(c, c->pc++);
        c->cycles += 2;

        switch (op) {
            /* LDA */
            case 0xA9: c->a = am_imm_val(c);  set_zn(c, c->a); break;
            case 0xA5: c->a = rd(c, am_zp(c));   set_zn(c, c->a); break;
            case 0xB5: c->a = rd(c, am_zpx(c));  set_zn(c, c->a); break;
            case 0xAD: c->a = rd(c, am_abs(c));  set_zn(c, c->a); break;
            case 0xBD: c->a = rd(c, am_absx(c)); set_zn(c, c->a); break;
            case 0xB9: c->a = rd(c, am_absy(c)); set_zn(c, c->a); break;
            case 0xA1: c->a = rd(c, am_izx(c));  set_zn(c, c->a); break;
            case 0xB1: c->a = rd(c, am_izy(c));  set_zn(c, c->a); break;
            /* LDX */
            case 0xA2: c->x = am_imm_val(c);  set_zn(c, c->x); break;
            case 0xA6: c->x = rd(c, am_zp(c));   set_zn(c, c->x); break;
            case 0xB6: c->x = rd(c, am_zpy(c));  set_zn(c, c->x); break;
            case 0xAE: c->x = rd(c, am_abs(c));  set_zn(c, c->x); break;
            case 0xBE: c->x = rd(c, am_absy(c)); set_zn(c, c->x); break;
            /* LDY */
            case 0xA0: c->y = am_imm_val(c);  set_zn(c, c->y); break;
            case 0xA4: c->y = rd(c, am_zp(c));   set_zn(c, c->y); break;
            case 0xB4: c->y = rd(c, am_zpx(c));  set_zn(c, c->y); break;
            case 0xAC: c->y = rd(c, am_abs(c));  set_zn(c, c->y); break;
            case 0xBC: c->y = rd(c, am_absx(c)); set_zn(c, c->y); break;
            /* STA */
            case 0x85: wr(c, am_zp(c), c->a);   break;
            case 0x95: wr(c, am_zpx(c), c->a);  break;
            case 0x8D: wr(c, am_abs(c), c->a);  break;
            case 0x9D: wr(c, am_absx(c), c->a); break;
            case 0x99: wr(c, am_absy(c), c->a); break;
            case 0x81: wr(c, am_izx(c), c->a);  break;
            case 0x91: wr(c, am_izy(c), c->a);  break;
            /* STX */
            case 0x86: wr(c, am_zp(c), c->x);   break;
            case 0x96: wr(c, am_zpy(c), c->x);  break;
            case 0x8E: wr(c, am_abs(c), c->x);  break;
            /* STY */
            case 0x84: wr(c, am_zp(c), c->y);   break;
            case 0x94: wr(c, am_zpx(c), c->y);  break;
            case 0x8C: wr(c, am_abs(c), c->y);  break;
            /* Transfers */
            case 0xAA: c->x = c->a; set_zn(c, c->x); break;
            case 0xA8: c->y = c->a; set_zn(c, c->y); break;
            case 0xBA: c->x = c->sp; set_zn(c, c->x); break;
            case 0x8A: c->a = c->x; set_zn(c, c->a); break;
            case 0x9A: c->sp = c->x; break;
            case 0x98: c->a = c->y; set_zn(c, c->a); break;
            /* Stack */
            case 0x48: push(c, c->a); break;
            case 0x68: c->a = pop(c); set_zn(c, c->a); break;
            case 0x08: push(c, c->p | FLAG_B | FLAG_U); break;
            case 0x28: c->p = (pop(c) & ~FLAG_B) | FLAG_U; break;
            /* Logical AND */
            case 0x29: c->a &= am_imm_val(c);  set_zn(c, c->a); break;
            case 0x25: c->a &= rd(c, am_zp(c));   set_zn(c, c->a); break;
            case 0x35: c->a &= rd(c, am_zpx(c));  set_zn(c, c->a); break;
            case 0x2D: c->a &= rd(c, am_abs(c));  set_zn(c, c->a); break;
            case 0x3D: c->a &= rd(c, am_absx(c)); set_zn(c, c->a); break;
            case 0x39: c->a &= rd(c, am_absy(c)); set_zn(c, c->a); break;
            case 0x21: c->a &= rd(c, am_izx(c));  set_zn(c, c->a); break;
            case 0x31: c->a &= rd(c, am_izy(c));  set_zn(c, c->a); break;
            /* ORA */
            case 0x09: c->a |= am_imm_val(c);  set_zn(c, c->a); break;
            case 0x05: c->a |= rd(c, am_zp(c));   set_zn(c, c->a); break;
            case 0x15: c->a |= rd(c, am_zpx(c));  set_zn(c, c->a); break;
            case 0x0D: c->a |= rd(c, am_abs(c));  set_zn(c, c->a); break;
            case 0x1D: c->a |= rd(c, am_absx(c)); set_zn(c, c->a); break;
            case 0x19: c->a |= rd(c, am_absy(c)); set_zn(c, c->a); break;
            case 0x01: c->a |= rd(c, am_izx(c));  set_zn(c, c->a); break;
            case 0x11: c->a |= rd(c, am_izy(c));  set_zn(c, c->a); break;
            /* EOR */
            case 0x49: c->a ^= am_imm_val(c);  set_zn(c, c->a); break;
            case 0x45: c->a ^= rd(c, am_zp(c));   set_zn(c, c->a); break;
            case 0x55: c->a ^= rd(c, am_zpx(c));  set_zn(c, c->a); break;
            case 0x4D: c->a ^= rd(c, am_abs(c));  set_zn(c, c->a); break;
            case 0x5D: c->a ^= rd(c, am_absx(c)); set_zn(c, c->a); break;
            case 0x59: c->a ^= rd(c, am_absy(c)); set_zn(c, c->a); break;
            case 0x41: c->a ^= rd(c, am_izx(c));  set_zn(c, c->a); break;
            case 0x51: c->a ^= rd(c, am_izy(c));  set_zn(c, c->a); break;
            /* BIT */
            case 0x24: { uint8_t v = rd(c, am_zp(c));  c->p = (c->p & ~(FLAG_Z|FLAG_V|FLAG_N)) | ((c->a & v)==0 ? FLAG_Z : 0) | (v & (FLAG_V|FLAG_N)); break; }
            case 0x2C: { uint8_t v = rd(c, am_abs(c)); c->p = (c->p & ~(FLAG_Z|FLAG_V|FLAG_N)) | ((c->a & v)==0 ? FLAG_Z : 0) | (v & (FLAG_V|FLAG_N)); break; }
            /* ADC */
            case 0x69: adc(c, am_imm_val(c));  break;
            case 0x65: adc(c, rd(c, am_zp(c)));   break;
            case 0x75: adc(c, rd(c, am_zpx(c)));  break;
            case 0x6D: adc(c, rd(c, am_abs(c)));  break;
            case 0x7D: adc(c, rd(c, am_absx(c))); break;
            case 0x79: adc(c, rd(c, am_absy(c))); break;
            case 0x61: adc(c, rd(c, am_izx(c)));  break;
            case 0x71: adc(c, rd(c, am_izy(c)));  break;
            /* SBC */
            case 0xE9: sbc(c, am_imm_val(c));  break;
            case 0xE5: sbc(c, rd(c, am_zp(c)));   break;
            case 0xF5: sbc(c, rd(c, am_zpx(c)));  break;
            case 0xED: sbc(c, rd(c, am_abs(c)));  break;
            case 0xFD: sbc(c, rd(c, am_absx(c))); break;
            case 0xF9: sbc(c, rd(c, am_absy(c))); break;
            case 0xE1: sbc(c, rd(c, am_izx(c)));  break;
            case 0xF1: sbc(c, rd(c, am_izy(c)));  break;
            /* CMP / CPX / CPY */
            case 0xC9: cmp(c, c->a, am_imm_val(c));  break;
            case 0xC5: cmp(c, c->a, rd(c, am_zp(c)));   break;
            case 0xD5: cmp(c, c->a, rd(c, am_zpx(c)));  break;
            case 0xCD: cmp(c, c->a, rd(c, am_abs(c)));  break;
            case 0xDD: cmp(c, c->a, rd(c, am_absx(c))); break;
            case 0xD9: cmp(c, c->a, rd(c, am_absy(c))); break;
            case 0xC1: cmp(c, c->a, rd(c, am_izx(c)));  break;
            case 0xD1: cmp(c, c->a, rd(c, am_izy(c)));  break;
            case 0xE0: cmp(c, c->x, am_imm_val(c));  break;
            case 0xE4: cmp(c, c->x, rd(c, am_zp(c)));   break;
            case 0xEC: cmp(c, c->x, rd(c, am_abs(c)));  break;
            case 0xC0: cmp(c, c->y, am_imm_val(c));  break;
            case 0xC4: cmp(c, c->y, rd(c, am_zp(c)));   break;
            case 0xCC: cmp(c, c->y, rd(c, am_abs(c)));  break;
            /* INC / DEC */
            case 0xE6: { uint16_t a=am_zp(c);   uint8_t v=rd(c,a)+1; wr(c,a,v); set_zn(c,v); break; }
            case 0xF6: { uint16_t a=am_zpx(c);  uint8_t v=rd(c,a)+1; wr(c,a,v); set_zn(c,v); break; }
            case 0xEE: { uint16_t a=am_abs(c);  uint8_t v=rd(c,a)+1; wr(c,a,v); set_zn(c,v); break; }
            case 0xFE: { uint16_t a=am_absx(c); uint8_t v=rd(c,a)+1; wr(c,a,v); set_zn(c,v); break; }
            case 0xC6: { uint16_t a=am_zp(c);   uint8_t v=rd(c,a)-1; wr(c,a,v); set_zn(c,v); break; }
            case 0xD6: { uint16_t a=am_zpx(c);  uint8_t v=rd(c,a)-1; wr(c,a,v); set_zn(c,v); break; }
            case 0xCE: { uint16_t a=am_abs(c);  uint8_t v=rd(c,a)-1; wr(c,a,v); set_zn(c,v); break; }
            case 0xDE: { uint16_t a=am_absx(c); uint8_t v=rd(c,a)-1; wr(c,a,v); set_zn(c,v); break; }
            case 0xE8: c->x++; set_zn(c, c->x); break;
            case 0xC8: c->y++; set_zn(c, c->y); break;
            case 0xCA: c->x--; set_zn(c, c->x); break;
            case 0x88: c->y--; set_zn(c, c->y); break;
            /* Shifts: ASL / LSR / ROL / ROR */
            case 0x0A: { c->p=(c->p&~FLAG_C)|(c->a>>7); c->a<<=1; set_zn(c,c->a); break; }
            case 0x06: { uint16_t a=am_zp(c);   uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v>>7); v<<=1; wr(c,a,v); set_zn(c,v); break; }
            case 0x16: { uint16_t a=am_zpx(c);  uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v>>7); v<<=1; wr(c,a,v); set_zn(c,v); break; }
            case 0x0E: { uint16_t a=am_abs(c);  uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v>>7); v<<=1; wr(c,a,v); set_zn(c,v); break; }
            case 0x1E: { uint16_t a=am_absx(c); uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v>>7); v<<=1; wr(c,a,v); set_zn(c,v); break; }
            case 0x4A: { c->p=(c->p&~FLAG_C)|(c->a&1);  c->a>>=1; set_zn(c,c->a); break; }
            case 0x46: { uint16_t a=am_zp(c);   uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v&1); v>>=1; wr(c,a,v); set_zn(c,v); break; }
            case 0x56: { uint16_t a=am_zpx(c);  uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v&1); v>>=1; wr(c,a,v); set_zn(c,v); break; }
            case 0x4E: { uint16_t a=am_abs(c);  uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v&1); v>>=1; wr(c,a,v); set_zn(c,v); break; }
            case 0x5E: { uint16_t a=am_absx(c); uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v&1); v>>=1; wr(c,a,v); set_zn(c,v); break; }
            case 0x2A: { uint8_t ci=c->p&FLAG_C; c->p=(c->p&~FLAG_C)|(c->a>>7); c->a=(c->a<<1)|ci; set_zn(c,c->a); break; }
            case 0x26: { uint16_t a=am_zp(c);   uint8_t v=rd(c,a), ci=c->p&FLAG_C; c->p=(c->p&~FLAG_C)|(v>>7); v=(v<<1)|ci; wr(c,a,v); set_zn(c,v); break; }
            case 0x36: { uint16_t a=am_zpx(c);  uint8_t v=rd(c,a), ci=c->p&FLAG_C; c->p=(c->p&~FLAG_C)|(v>>7); v=(v<<1)|ci; wr(c,a,v); set_zn(c,v); break; }
            case 0x2E: { uint16_t a=am_abs(c);  uint8_t v=rd(c,a), ci=c->p&FLAG_C; c->p=(c->p&~FLAG_C)|(v>>7); v=(v<<1)|ci; wr(c,a,v); set_zn(c,v); break; }
            case 0x3E: { uint16_t a=am_absx(c); uint8_t v=rd(c,a), ci=c->p&FLAG_C; c->p=(c->p&~FLAG_C)|(v>>7); v=(v<<1)|ci; wr(c,a,v); set_zn(c,v); break; }
            case 0x6A: { uint8_t ci=(c->p&FLAG_C)<<7; c->p=(c->p&~FLAG_C)|(c->a&1); c->a=(c->a>>1)|ci; set_zn(c,c->a); break; }
            case 0x66: { uint16_t a=am_zp(c);   uint8_t v=rd(c,a), ci=(c->p&FLAG_C)<<7; c->p=(c->p&~FLAG_C)|(v&1); v=(v>>1)|ci; wr(c,a,v); set_zn(c,v); break; }
            case 0x76: { uint16_t a=am_zpx(c);  uint8_t v=rd(c,a), ci=(c->p&FLAG_C)<<7; c->p=(c->p&~FLAG_C)|(v&1); v=(v>>1)|ci; wr(c,a,v); set_zn(c,v); break; }
            case 0x6E: { uint16_t a=am_abs(c);  uint8_t v=rd(c,a), ci=(c->p&FLAG_C)<<7; c->p=(c->p&~FLAG_C)|(v&1); v=(v>>1)|ci; wr(c,a,v); set_zn(c,v); break; }
            case 0x7E: { uint16_t a=am_absx(c); uint8_t v=rd(c,a), ci=(c->p&FLAG_C)<<7; c->p=(c->p&~FLAG_C)|(v&1); v=(v>>1)|ci; wr(c,a,v); set_zn(c,v); break; }
            /* Branches */
            case 0x10: branch(c, (c->p & FLAG_N) == 0); break;
            case 0x30: branch(c, (c->p & FLAG_N) != 0); break;
            case 0x50: branch(c, (c->p & FLAG_V) == 0); break;
            case 0x70: branch(c, (c->p & FLAG_V) != 0); break;
            case 0x90: branch(c, (c->p & FLAG_C) == 0); break;
            case 0xB0: branch(c, (c->p & FLAG_C) != 0); break;
            case 0xD0: branch(c, (c->p & FLAG_Z) == 0); break;
            case 0xF0: branch(c, (c->p & FLAG_Z) != 0); break;
            /* Jumps & Subroutines */
            case 0x4C:
                c->pc = ifetch16(c, c->pc);
                if (c->stats) c->stats->jump_target_count[c->pc]++;
                break;
            case 0x6C: {
                uint16_t ptr = ifetch16(c, c->pc);
                uint16_t lo = rd(c, ptr);
                uint16_t hi = rd(c, (uint16_t)((ptr & 0xFF00) | ((ptr + 1) & 0x00FF)));
                c->pc = lo | (hi << 8);
                if (c->stats) c->stats->jump_target_count[c->pc]++;
                break;
            }
            case 0x20: {
                uint16_t target = ifetch16(c, c->pc);
                uint16_t ret = (uint16_t)(c->pc + 1);
                push(c, (uint8_t)(ret >> 8));
                push(c, (uint8_t)(ret & 0xFF));
                c->pc = target;
                if (c->stats) c->stats->jump_target_count[target]++;
                break;
            }
            case 0x60: {
                uint8_t lo = pop(c);
                uint8_t hi = pop(c);
                c->pc = (uint16_t)(((uint16_t)lo | ((uint16_t)hi << 8)) + 1);
                break;
            }
            case 0x40: {
                c->p = (pop(c) & ~FLAG_B) | FLAG_U;
                uint8_t lo = pop(c);
                uint8_t hi = pop(c);
                c->pc = (uint16_t)lo | ((uint16_t)hi << 8);
                break;
            }
            /* Flags & NOP */
            case 0x18: c->p &= ~FLAG_C; break;
            case 0x38: c->p |= FLAG_C;  break;
            case 0x58: c->p &= ~FLAG_I; break;
            case 0x78: c->p |= FLAG_I;  break;
            case 0xB8: c->p &= ~FLAG_V; break;
            case 0xD8: c->p &= ~FLAG_D; break;
            case 0xF8: c->p |= FLAG_D;  break;
            case 0xEA: break;
            /* Undocumented 6502 opcodes (widely used in C64 SID players) */
            /* 1-byte NOPs */
            case 0x1A: case 0x3A: case 0x5A: case 0x7A: case 0xDA: case 0xFA: break;
            /* 2-byte NOPs */
            case 0x80: case 0x82: case 0x89: case 0xC2: case 0xE2:
            case 0x04: case 0x44: case 0x64:
            case 0x14: case 0x34: case 0x54: case 0x74: case 0xD4: case 0xF4:
                c->pc++; break;
            /* 3-byte NOPs */
            case 0x0C: case 0x1C: case 0x3C: case 0x5C: case 0x7C: case 0xDC: case 0xFC:
                c->pc += 2; break;
            /* AXS / SBX #imm: X = (A & X) - imm */
            case 0xCB: {
                uint8_t v = am_imm_val(c);
                uint8_t ax = c->a & c->x;
                c->p = (c->p & ~FLAG_C) | (ax >= v ? FLAG_C : 0);
                c->x = (uint8_t)(ax - v);
                set_zn(c, c->x);
                break;
            }
            /* ANC #imm */
            case 0x0B: case 0x2B:
                c->a &= am_imm_val(c); set_zn(c, c->a);
                c->p = (c->p & ~FLAG_C) | (c->a >> 7);
                break;
            /* ALR #imm */
            case 0x4B:
                c->a &= am_imm_val(c);
                c->p = (c->p & ~FLAG_C) | (c->a & 1);
                c->a >>= 1; set_zn(c, c->a);
                break;
            /* ARR #imm */
            case 0x6B: {
                uint8_t ci = (c->p & FLAG_C) << 7;
                c->a = ((c->a & am_imm_val(c)) >> 1) | ci;
                set_zn(c, c->a);
                c->p = (c->p & ~FLAG_C) | ((c->a >> 6) & 1);
                break;
            }
            /* LAX (LDA + LDX) */
            case 0xA7: c->a = c->x = rd(c, am_zp(c));   set_zn(c, c->a); break;
            case 0xB7: c->a = c->x = rd(c, am_zpy(c));  set_zn(c, c->a); break;
            case 0xAF: c->a = c->x = rd(c, am_abs(c));  set_zn(c, c->a); break;
            case 0xBF: c->a = c->x = rd(c, am_absy(c)); set_zn(c, c->a); break;
            case 0xA3: c->a = c->x = rd(c, am_izx(c));  set_zn(c, c->a); break;
            case 0xB3: c->a = c->x = rd(c, am_izy(c));  set_zn(c, c->a); break;
            /* SAX (STA & STX) */
            case 0x87: wr(c, am_zp(c),  c->a & c->x); break;
            case 0x97: wr(c, am_zpy(c), c->a & c->x); break;
            case 0x8F: wr(c, am_abs(c), c->a & c->x); break;
            case 0x83: wr(c, am_izx(c), c->a & c->x); break;
            /* DCP (DEC + CMP) */
            case 0xC7: { uint16_t a=am_zp(c);   uint8_t v=rd(c,a)-1; wr(c,a,v); cmp(c,c->a,v); break; }
            case 0xD7: { uint16_t a=am_zpx(c);  uint8_t v=rd(c,a)-1; wr(c,a,v); cmp(c,c->a,v); break; }
            case 0xCF: { uint16_t a=am_abs(c);  uint8_t v=rd(c,a)-1; wr(c,a,v); cmp(c,c->a,v); break; }
            case 0xDF: { uint16_t a=am_absx(c); uint8_t v=rd(c,a)-1; wr(c,a,v); cmp(c,c->a,v); break; }
            case 0xDB: { uint16_t a=am_absy(c); uint8_t v=rd(c,a)-1; wr(c,a,v); cmp(c,c->a,v); break; }
            case 0xC3: { uint16_t a=am_izx(c);  uint8_t v=rd(c,a)-1; wr(c,a,v); cmp(c,c->a,v); break; }
            case 0xD3: { uint16_t a=am_izy(c);  uint8_t v=rd(c,a)-1; wr(c,a,v); cmp(c,c->a,v); break; }
            /* ISC (INC + SBC) */
            case 0xE7: { uint16_t a=am_zp(c);   uint8_t v=rd(c,a)+1; wr(c,a,v); sbc(c,v); break; }
            case 0xF7: { uint16_t a=am_zpx(c);  uint8_t v=rd(c,a)+1; wr(c,a,v); sbc(c,v); break; }
            case 0xEF: { uint16_t a=am_abs(c);  uint8_t v=rd(c,a)+1; wr(c,a,v); sbc(c,v); break; }
            case 0xFF: { uint16_t a=am_absx(c); uint8_t v=rd(c,a)+1; wr(c,a,v); sbc(c,v); break; }
            case 0xFB: { uint16_t a=am_absy(c); uint8_t v=rd(c,a)+1; wr(c,a,v); sbc(c,v); break; }
            case 0xE3: { uint16_t a=am_izx(c);  uint8_t v=rd(c,a)+1; wr(c,a,v); sbc(c,v); break; }
            case 0xF3: { uint16_t a=am_izy(c);  uint8_t v=rd(c,a)+1; wr(c,a,v); sbc(c,v); break; }
            /* SLO (ASL + ORA) */
            case 0x07: { uint16_t a=am_zp(c);   uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v>>7); v<<=1; wr(c,a,v); c->a|=v; set_zn(c,c->a); break; }
            case 0x17: { uint16_t a=am_zpx(c);  uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v>>7); v<<=1; wr(c,a,v); c->a|=v; set_zn(c,c->a); break; }
            case 0x0F: { uint16_t a=am_abs(c);  uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v>>7); v<<=1; wr(c,a,v); c->a|=v; set_zn(c,c->a); break; }
            case 0x1F: { uint16_t a=am_absx(c); uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v>>7); v<<=1; wr(c,a,v); c->a|=v; set_zn(c,c->a); break; }
            case 0x1B: { uint16_t a=am_absy(c); uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v>>7); v<<=1; wr(c,a,v); c->a|=v; set_zn(c,c->a); break; }
            case 0x03: { uint16_t a=am_izx(c);  uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v>>7); v<<=1; wr(c,a,v); c->a|=v; set_zn(c,c->a); break; }
            case 0x13: { uint16_t a=am_izy(c);  uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v>>7); v<<=1; wr(c,a,v); c->a|=v; set_zn(c,c->a); break; }
            /* SRE (LSR + EOR) */
            case 0x47: { uint16_t a=am_zp(c);   uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v&1); v>>=1; wr(c,a,v); c->a^=v; set_zn(c,c->a); break; }
            case 0x57: { uint16_t a=am_zpx(c);  uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v&1); v>>=1; wr(c,a,v); c->a^=v; set_zn(c,c->a); break; }
            case 0x4F: { uint16_t a=am_abs(c);  uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v&1); v>>=1; wr(c,a,v); c->a^=v; set_zn(c,c->a); break; }
            case 0x5F: { uint16_t a=am_absx(c); uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v&1); v>>=1; wr(c,a,v); c->a^=v; set_zn(c,c->a); break; }
            case 0x5B: { uint16_t a=am_absy(c); uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v&1); v>>=1; wr(c,a,v); c->a^=v; set_zn(c,c->a); break; }
            case 0x43: { uint16_t a=am_izx(c);  uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v&1); v>>=1; wr(c,a,v); c->a^=v; set_zn(c,c->a); break; }
            case 0x53: { uint16_t a=am_izy(c);  uint8_t v=rd(c,a); c->p=(c->p&~FLAG_C)|(v&1); v>>=1; wr(c,a,v); c->a^=v; set_zn(c,c->a); break; }
            /* BRK / unknown -> return */
            case 0x00: return;
            default:   return;
        }
    }
}

/* ---- Two-Pass 6502 Disassembler ---- */
typedef enum {
    AM_IMP = 0, AM_ACC, AM_IMM, AM_ZP, AM_ZPX, AM_ZPY,
    AM_REL, AM_ABS, AM_ABSX, AM_ABSY, AM_IND, AM_IZX, AM_IZY, AM_UNK
} DisAddrMode;

typedef struct {
    const char *mnem;
    DisAddrMode mode;
} DisOp;

static const DisOp dis_ops[256] = {
    [0x00]={"BRK",AM_IMP}, [0x01]={"ORA",AM_IZX}, [0x03]={"SLO",AM_IZX}, [0x04]={"NOP",AM_ZP},
    [0x05]={"ORA",AM_ZP},  [0x06]={"ASL",AM_ZP},  [0x07]={"SLO",AM_ZP},  [0x08]={"PHP",AM_IMP},
    [0x09]={"ORA",AM_IMM}, [0x0A]={"ASL",AM_ACC}, [0x0B]={"ANC",AM_IMM}, [0x0C]={"NOP",AM_ABS},
    [0x0D]={"ORA",AM_ABS}, [0x0E]={"ASL",AM_ABS}, [0x0F]={"SLO",AM_ABS},
    [0x10]={"BPL",AM_REL}, [0x11]={"ORA",AM_IZY}, [0x13]={"SLO",AM_IZY}, [0x14]={"NOP",AM_ZPX},
    [0x15]={"ORA",AM_ZPX}, [0x16]={"ASL",AM_ZPX}, [0x17]={"SLO",AM_ZPX}, [0x18]={"CLC",AM_IMP},
    [0x19]={"ORA",AM_ABSY},[0x1A]={"NOP",AM_IMP}, [0x1B]={"SLO",AM_ABSY},[0x1C]={"NOP",AM_ABSX},
    [0x1D]={"ORA",AM_ABSX},[0x1E]={"ASL",AM_ABSX},[0x1F]={"SLO",AM_ABSX},
    [0x20]={"JSR",AM_ABS}, [0x21]={"AND",AM_IZX}, [0x24]={"BIT",AM_ZP},  [0x25]={"AND",AM_ZP},
    [0x26]={"ROL",AM_ZP},  [0x28]={"PLP",AM_IMP}, [0x29]={"AND",AM_IMM}, [0x2A]={"ROL",AM_ACC},
    [0x2B]={"ANC",AM_IMM}, [0x2C]={"BIT",AM_ABS}, [0x2D]={"AND",AM_ABS}, [0x2E]={"ROL",AM_ABS},
    [0x30]={"BMI",AM_REL}, [0x31]={"AND",AM_IZY}, [0x34]={"NOP",AM_ZPX}, [0x35]={"AND",AM_ZPX},
    [0x36]={"ROL",AM_ZPX}, [0x38]={"SEC",AM_IMP}, [0x39]={"AND",AM_ABSY},[0x3A]={"NOP",AM_IMP},
    [0x3C]={"NOP",AM_ABSX},[0x3D]={"AND",AM_ABSX},[0x3E]={"ROL",AM_ABSX},
    [0x40]={"RTI",AM_IMP}, [0x41]={"EOR",AM_IZX}, [0x43]={"SRE",AM_IZX}, [0x44]={"NOP",AM_ZP},
    [0x45]={"EOR",AM_ZP},  [0x46]={"LSR",AM_ZP},  [0x47]={"SRE",AM_ZP},  [0x48]={"PHA",AM_IMP},
    [0x49]={"EOR",AM_IMM}, [0x4A]={"LSR",AM_ACC}, [0x4B]={"ALR",AM_IMM}, [0x4C]={"JMP",AM_ABS},
    [0x4D]={"EOR",AM_ABS}, [0x4E]={"LSR",AM_ABS}, [0x4F]={"SRE",AM_ABS},
    [0x50]={"BVC",AM_REL}, [0x51]={"EOR",AM_IZY}, [0x53]={"SRE",AM_IZY}, [0x54]={"NOP",AM_ZPX},
    [0x55]={"EOR",AM_ZPX}, [0x56]={"LSR",AM_ZPX}, [0x57]={"SRE",AM_ZPX}, [0x58]={"CLI",AM_IMP},
    [0x59]={"EOR",AM_ABSY},[0x5A]={"NOP",AM_IMP}, [0x5B]={"SRE",AM_ABSY},[0x5C]={"NOP",AM_ABSX},
    [0x5D]={"EOR",AM_ABSX},[0x5E]={"LSR",AM_ABSX},[0x5F]={"SRE",AM_ABSX},
    [0x60]={"RTS",AM_IMP}, [0x61]={"ADC",AM_IZX}, [0x64]={"NOP",AM_ZP},  [0x65]={"ADC",AM_ZP},
    [0x66]={"ROR",AM_ZP},  [0x68]={"PLA",AM_IMP}, [0x69]={"ADC",AM_IMM}, [0x6A]={"ROR",AM_ACC},
    [0x6B]={"ARR",AM_IMM}, [0x6C]={"JMP",AM_IND}, [0x6D]={"ADC",AM_ABS}, [0x6E]={"ROR",AM_ABS},
    [0x70]={"BVS",AM_REL}, [0x71]={"ADC",AM_IZY}, [0x74]={"NOP",AM_ZPX}, [0x75]={"ADC",AM_ZPX},
    [0x76]={"ROR",AM_ZPX}, [0x78]={"SEI",AM_IMP}, [0x79]={"ADC",AM_ABSY},[0x7A]={"NOP",AM_IMP},
    [0x7C]={"NOP",AM_ABSX},[0x7D]={"ADC",AM_ABSX},[0x7E]={"ROR",AM_ABSX},
    [0x80]={"NOP",AM_IMM}, [0x81]={"STA",AM_IZX}, [0x82]={"NOP",AM_IMM}, [0x83]={"SAX",AM_IZX},
    [0x84]={"STY",AM_ZP},  [0x85]={"STA",AM_ZP},  [0x86]={"STX",AM_ZP},  [0x87]={"SAX",AM_ZP},
    [0x88]={"DEY",AM_IMP}, [0x89]={"NOP",AM_IMM}, [0x8A]={"TXA",AM_IMP}, [0x8C]={"STY",AM_ABS},
    [0x8D]={"STA",AM_ABS}, [0x8E]={"STX",AM_ABS}, [0x8F]={"SAX",AM_ABS},
    [0x90]={"BCC",AM_REL}, [0x91]={"STA",AM_IZY}, [0x94]={"STY",AM_ZPX}, [0x95]={"STA",AM_ZPX},
    [0x96]={"STX",AM_ZPY}, [0x97]={"SAX",AM_ZPY}, [0x98]={"TYA",AM_IMP}, [0x99]={"STA",AM_ABSY},
    [0x9A]={"TXS",AM_IMP}, [0x9D]={"STA",AM_ABSX},
    [0xA0]={"LDY",AM_IMM}, [0xA1]={"LDA",AM_IZX}, [0xA2]={"LDX",AM_IMM}, [0xA3]={"LAX",AM_IZX},
    [0xA4]={"LDY",AM_ZP},  [0xA5]={"LDA",AM_ZP},  [0xA6]={"LDX",AM_ZP},  [0xA7]={"LAX",AM_ZP},
    [0xA8]={"TAY",AM_IMP}, [0xA9]={"LDA",AM_IMM}, [0xAA]={"TAX",AM_IMP}, [0xAC]={"LDY",AM_ABS},
    [0xAD]={"LDA",AM_ABS}, [0xAE]={"LDX",AM_ABS}, [0xAF]={"LAX",AM_ABS},
    [0xB0]={"BCS",AM_REL}, [0xB1]={"LDA",AM_IZY}, [0xB3]={"LAX",AM_IZY}, [0xB4]={"LDY",AM_ZPX},
    [0xB5]={"LDA",AM_ZPX}, [0xB6]={"LDX",AM_ZPY}, [0xB7]={"LAX",AM_ZPY}, [0xB8]={"CLV",AM_IMP},
    [0xB9]={"LDA",AM_ABSY},[0xBA]={"TSX",AM_IMP}, [0xBC]={"LDY",AM_ABSX},[0xBD]={"LDA",AM_ABSX},
    [0xBE]={"LDX",AM_ABSY},[0xBF]={"LAX",AM_ABSY},
    [0xC0]={"CPY",AM_IMM}, [0xC1]={"CMP",AM_IZX}, [0xC2]={"NOP",AM_IMM}, [0xC3]={"DCP",AM_IZX},
    [0xC4]={"CPY",AM_ZP},  [0xC5]={"CMP",AM_ZP},  [0xC6]={"DEC",AM_ZP},  [0xC7]={"DCP",AM_ZP},
    [0xC8]={"INY",AM_IMP}, [0xC9]={"CMP",AM_IMM}, [0xCA]={"DEX",AM_IMP}, [0xCB]={"AXS",AM_IMM},
    [0xCC]={"CPY",AM_ABS}, [0xCD]={"CMP",AM_ABS}, [0xCE]={"DEC",AM_ABS}, [0xCF]={"DCP",AM_ABS},
    [0xD0]={"BNE",AM_REL}, [0xD1]={"CMP",AM_IZY}, [0xD3]={"DCP",AM_IZY}, [0xD4]={"NOP",AM_ZPX},
    [0xD5]={"CMP",AM_ZPX}, [0xD6]={"DEC",AM_ZPX}, [0xD7]={"DCP",AM_ZPX}, [0xD8]={"CLD",AM_IMP},
    [0xD9]={"CMP",AM_ABSY},[0xDA]={"NOP",AM_IMP}, [0xDB]={"DCP",AM_ABSY},[0xDC]={"NOP",AM_ABSX},
    [0xDD]={"CMP",AM_ABSX},[0xDE]={"DEC",AM_ABSX},[0xDF]={"DCP",AM_ABSX},
    [0xE0]={"CPX",AM_IMM}, [0xE1]={"SBC",AM_IZX}, [0xE2]={"NOP",AM_IMM}, [0xE3]={"ISC",AM_IZX},
    [0xE4]={"CPX",AM_ZP},  [0xE5]={"SBC",AM_ZP},  [0xE6]={"INC",AM_ZP},  [0xE7]={"ISC",AM_ZP},
    [0xE8]={"INX",AM_IMP}, [0xE9]={"SBC",AM_IMM}, [0xEA]={"NOP",AM_IMP}, [0xEB]={"SBC",AM_IMM},
    [0xEC]={"CPX",AM_ABS}, [0xED]={"SBC",AM_ABS}, [0xEE]={"INC",AM_ABS}, [0xEF]={"ISC",AM_ABS},
    [0xF0]={"BEQ",AM_REL}, [0xF1]={"SBC",AM_IZY}, [0xF3]={"ISC",AM_IZY}, [0xF4]={"NOP",AM_ZPX},
    [0xF5]={"SBC",AM_ZPX}, [0xF6]={"INC",AM_ZPX}, [0xF7]={"ISC",AM_ZPX}, [0xF8]={"SED",AM_IMP},
    [0xF9]={"SBC",AM_ABSY},[0xFA]={"NOP",AM_IMP}, [0xFB]={"ISC",AM_ABSY},[0xFC]={"NOP",AM_ABSX},
    [0xFD]={"SBC",AM_ABSX},[0xFE]={"INC",AM_ABSX},[0xFF]={"ISC",AM_ABSX}
};

static int dis_op_len(DisAddrMode m) {
    switch (m) {
        case AM_IMP: case AM_ACC: case AM_UNK: return 1;
        case AM_IMM: case AM_ZP: case AM_ZPX: case AM_ZPY:
        case AM_REL: case AM_IZX: case AM_IZY: return 2;
        case AM_ABS: case AM_ABSX: case AM_ABSY: case AM_IND: return 3;
    }
    return 1;
}

static void dis_add_line(DisasmListing *out, const char *fmt, ...) {
    if (out->count >= out->cap) {
        int ncap = out->cap ? out->cap * 2 : 256;
        char **nl = (char **)realloc(out->lines, (size_t)ncap * sizeof(char *));
        if (!nl) return;
        out->lines = nl;
        out->cap = ncap;
    }
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    size_t len = strlen(buf) + 1;
    char *copy = (char *)malloc(len);
    if (copy) {
        memcpy(copy, buf, len);
        out->lines[out->count++] = copy;
    }
}

static void format_label(uint16_t addr, uint8_t ltype, char *buf, size_t cap) {
    if (ltype == 3) snprintf(buf, cap, "init");
    else if (ltype == 4) snprintf(buf, cap, "play");
    else if (ltype == 2) snprintf(buf, cap, "sub_%04X", addr);
    else if (ltype == 5) snprintf(buf, cap, "jmp_%04X", addr);
    else snprintf(buf, cap, "loc_%04X", addr);
}

static void fmt_stat_col(uint32_t v, char *buf, size_t cap) {
    if (v == 0) snprintf(buf, cap, "   .");
    else if (v < 10000) snprintf(buf, cap, "%4u", v);
    else if (v < 1000000) snprintf(buf, cap, "%3uk", v / 1000);
    else snprintf(buf, cap, "%3uM", v / 1000000);
}

bool cpu6502_disasm_sid(const uint8_t *sid_bytes, size_t sid_len, const Cpu6502Stats *stats, DisasmListing *out) {
    memset(out, 0, sizeof(*out));
    if (!sid_bytes || sid_len < 0x76) return false;
    if (memcmp(sid_bytes, "PSID", 4) != 0 && memcmp(sid_bytes, "RSID", 4) != 0) return false;

    uint16_t data_off  = (uint16_t)((sid_bytes[0x06] << 8) | sid_bytes[0x07]);
    uint16_t load_addr = (uint16_t)((sid_bytes[0x08] << 8) | sid_bytes[0x09]);
    uint16_t init_addr = (uint16_t)((sid_bytes[0x0A] << 8) | sid_bytes[0x0B]);
    uint16_t play_addr = (uint16_t)((sid_bytes[0x0C] << 8) | sid_bytes[0x0D]);
    if (data_off >= sid_len) return false;

    const uint8_t *payload = sid_bytes + data_off;
    size_t plen = sid_len - data_off;
    if (load_addr == 0) {
        if (plen < 2) return false;
        load_addr = (uint16_t)payload[0] | ((uint16_t)payload[1] << 8);
        payload += 2;
        plen -= 2;
    }
    if (init_addr == 0) init_addr = load_addr;
    if ((size_t)load_addr + plen > 65536) plen = 65536 - load_addr;
    uint32_t end_addr = (uint32_t)load_addr + (uint32_t)plen;

    /* Pass 1: Discover branch/jump/subroutine labels */
    uint8_t *ltype = (uint8_t *)calloc(65536, 1);
    if (!ltype) return false;
    if (init_addr >= load_addr && init_addr < end_addr) ltype[init_addr] = 3;
    if (play_addr != 0 && play_addr != init_addr && play_addr >= load_addr && play_addr < end_addr) {
        ltype[play_addr] = 4;
    }

    size_t off = 0;
    while (off < plen) {
        uint16_t pc = (uint16_t)(load_addr + off);
        if (stats && stats->exec_count[pc] == 0) {
            off++;
            continue;
        }
        uint8_t op = payload[off];
        DisAddrMode m = dis_ops[op].mnem ? dis_ops[op].mode : AM_UNK;
        int len = dis_op_len(m);
        if (off + (size_t)len > plen) len = 1;

        if (len == 3 && op == 0x20) { /* JSR */
            uint16_t tgt = (uint16_t)payload[off + 1] | ((uint16_t)payload[off + 2] << 8);
            if (tgt >= load_addr && tgt < end_addr && ltype[tgt] < 2) ltype[tgt] = 2;
        } else if (len == 3 && op == 0x4C) { /* JMP abs */
            uint16_t tgt = (uint16_t)payload[off + 1] | ((uint16_t)payload[off + 2] << 8);
            if (tgt >= load_addr && tgt < end_addr && ltype[tgt] == 0) ltype[tgt] = 1;
        } else if (len == 2 && m == AM_REL) {
            int8_t rel = (int8_t)payload[off + 1];
            uint32_t tgt = (uint32_t)pc + 2 + (int32_t)rel;
            if (tgt >= load_addr && tgt < end_addr && ltype[tgt] == 0) ltype[tgt] = 1;
        }
        off += (size_t)len;
    }

    int prof_exec = 0, prof_data_r = 0, prof_data_w = 0, prof_jmps = 0;
    if (stats) {
        for (uint32_t a = load_addr; a < end_addr; a++) {
            if (stats->jump_target_count[a] > 0) {
                prof_jmps++;
                if (ltype[a] == 0) ltype[a] = 5;
            }
            if (stats->exec_count[a] > 0) {
                prof_exec++;
            } else {
                if (stats->read_count[a] > 0) prof_data_r++;
                if (stats->write_count[a] > 0) prof_data_w++;
            }
        }
    }

    /* Pass 2: Emit clean labeled assembly */
    char name[33] = {0}, author[33] = {0};
    memcpy(name, sid_bytes + 0x16, 32);
    memcpy(author, sid_bytes + 0x36, 32);
    dis_add_line(out, "; 6502 Two-Pass Disassembly: %s (%s)", name[0] ? name : "Untitled", author[0] ? author : "Unknown");
    dis_add_line(out, "; Load: $%04X  Init: $%04X  Play: $%04X  Size: %zu bytes", load_addr, init_addr, play_addr, plen);
    if (stats) {
        dis_add_line(out, "; Profile: %d exec insns, %d data-R bytes, %d data-W bytes, %d jump targets",
                     prof_exec, prof_data_r, prof_data_w, prof_jmps);
        dis_add_line(out, "; Columns: [Exec    R    W    J]  Addr   Bytes     Code / Data");
    }

    off = 0;
    uint32_t expected_pc = load_addr;
    bool first_emitted = true;
    while (off < plen) {
        uint16_t pc = (uint16_t)(load_addr + off);
        bool is_exec = (stats == NULL) || (stats->exec_count[pc] > 0);
        bool is_data = (stats != NULL) && (stats->exec_count[pc] == 0) &&
                       (stats->read_count[pc] > 0 || stats->write_count[pc] > 0);
        if (stats && !is_exec && !is_data) {
            off++;
            continue;
        }

        if (stats && (first_emitted || (uint32_t)pc != expected_pc)) {
            if (!first_emitted) dis_add_line(out, "");
            dis_add_line(out, "  .ORG $%04X", pc);
            first_emitted = false;
        }

        if (ltype[pc] != 0) {
            char lbl[24];
            format_label(pc, ltype[pc], lbl, sizeof(lbl));
            dis_add_line(out, "");
            if (stats && stats->jump_target_count[pc] > 0) {
                dis_add_line(out, "%s:  ; J=%u", lbl, stats->jump_target_count[pc]);
            } else {
                dis_add_line(out, "%s:", lbl);
            }
        }

        if (is_data) {
            int n = 0;
            uint32_t max_r = 0, max_w = 0;
            char hex[16] = "", ops[24] = "";
            size_t hpos = 0, opos = 0;
            while (n < 4 && off + (size_t)n < plen) {
                uint16_t a = (uint16_t)(pc + n);
                if (n > 0 && ltype[a] != 0) break;
                if (stats->exec_count[a] > 0) break;
                if (stats->read_count[a] == 0 && stats->write_count[a] == 0) break;
                if (stats->read_count[a] > max_r) max_r = stats->read_count[a];
                if (stats->write_count[a] > max_w) max_w = stats->write_count[a];
                uint8_t b = payload[off + n];
                hpos += (size_t)snprintf(hex + hpos, sizeof(hex) - hpos, "%s%02X", n ? " " : "", b);
                opos += (size_t)snprintf(ops + opos, sizeof(ops) - opos, "%s$%02X", n ? "," : "", b);
                n++;
            }
            char cr[8], cw[8], cj[8];
            fmt_stat_col(max_r, cr, sizeof(cr));
            fmt_stat_col(max_w, cw, sizeof(cw));
            fmt_stat_col(stats->jump_target_count[pc], cj, sizeof(cj));
            dis_add_line(out, "[   . %s %s %s]  $%04X  %-8s  .DATA %s", cr, cw, cj, pc, hex, ops);
            off += (size_t)n;
            expected_pc = (uint32_t)pc + (uint32_t)n;
            continue;
        }

        uint8_t op = payload[off];
        const char *mnem = dis_ops[op].mnem;
        DisAddrMode m = mnem ? dis_ops[op].mode : AM_UNK;
        int len = dis_op_len(m);
        if (off + (size_t)len > plen) {
            mnem = NULL;
            m = AM_UNK;
            len = 1;
        }

        char bytes_str[16];
        if (len == 1)      snprintf(bytes_str, sizeof(bytes_str), "%02X      ", op);
        else if (len == 2) snprintf(bytes_str, sizeof(bytes_str), "%02X %02X   ", op, payload[off + 1]);
        else               snprintf(bytes_str, sizeof(bytes_str), "%02X %02X %02X", op, payload[off + 1], payload[off + 2]);

        char oper[32] = "";
        if (!mnem) {
            mnem = ".BYTE";
            snprintf(oper, sizeof(oper), "$%02X", op);
        } else {
            uint8_t b1 = (len >= 2) ? payload[off + 1] : 0;
            uint16_t w = (len == 3) ? ((uint16_t)b1 | ((uint16_t)payload[off + 2] << 8)) : 0;
            switch (m) {
                case AM_IMP:  break;
                case AM_ACC:  snprintf(oper, sizeof(oper), "A"); break;
                case AM_IMM:  snprintf(oper, sizeof(oper), "#$%02X", b1); break;
                case AM_ZP:   snprintf(oper, sizeof(oper), "$%02X", b1); break;
                case AM_ZPX:  snprintf(oper, sizeof(oper), "$%02X,X", b1); break;
                case AM_ZPY:  snprintf(oper, sizeof(oper), "$%02X,Y", b1); break;
                case AM_IZX:  snprintf(oper, sizeof(oper), "($%02X,X)", b1); break;
                case AM_IZY:  snprintf(oper, sizeof(oper), "($%02X),Y", b1); break;
                case AM_ABSX: snprintf(oper, sizeof(oper), "$%04X,X", w); break;
                case AM_ABSY: snprintf(oper, sizeof(oper), "$%04X,Y", w); break;
                case AM_IND:  snprintf(oper, sizeof(oper), "($%04X)", w); break;
                case AM_ABS:
                    if ((op == 0x20 || op == 0x4C) && ltype[w] != 0) {
                        format_label(w, ltype[w], oper, sizeof(oper));
                    } else {
                        snprintf(oper, sizeof(oper), "$%04X", w);
                    }
                    break;
                case AM_REL: {
                    uint16_t tgt = (uint16_t)((uint32_t)pc + 2 + (int32_t)(int8_t)b1);
                    if (ltype[tgt] != 0) {
                        format_label(tgt, ltype[tgt], oper, sizeof(oper));
                    } else {
                        snprintf(oper, sizeof(oper), "$%04X", tgt);
                    }
                    break;
                }
                default: break;
            }
        }

        if (stats) {
            uint32_t max_r = 0, max_w = 0;
            for (int k = 0; k < len; k++) {
                uint16_t a = (uint16_t)(pc + k);
                if (stats->read_count[a] > max_r) max_r = stats->read_count[a];
                if (stats->write_count[a] > max_w) max_w = stats->write_count[a];
            }
            char ce[8], cr[8], cw[8], cj[8];
            fmt_stat_col(stats->exec_count[pc], ce, sizeof(ce));
            fmt_stat_col(max_r, cr, sizeof(cr));
            fmt_stat_col(max_w, cw, sizeof(cw));
            fmt_stat_col(stats->jump_target_count[pc], cj, sizeof(cj));
            dis_add_line(out, "[%s %s %s %s]  $%04X  %s  %-4s %s", ce, cr, cw, cj, pc, bytes_str, mnem, oper);
        } else {
            dis_add_line(out, "  $%04X  %s  %-4s %s", pc, bytes_str, mnem, oper);
        }
        off += (size_t)len;
        expected_pc = (uint32_t)pc + (uint32_t)len;
    }

    free(ltype);
    return true;
}

void cpu6502_disasm_free(DisasmListing *out) {
    if (!out) return;
    for (int i = 0; i < out->count; i++) {
        free(out->lines[i]);
    }
    free(out->lines);
    out->lines = NULL;
    out->count = 0;
    out->cap = 0;
}
