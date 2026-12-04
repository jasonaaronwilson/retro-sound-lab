#include "cpu6502.h"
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

void cpu6502_reset(Cpu6502 *cpu) {
    cpu->a = cpu->x = cpu->y = 0;
    cpu->sp = 0xFD;
    cpu->p = FLAG_U | FLAG_I;
    cpu->pc = 0;
    cpu->cycles = 0;
}

static inline uint8_t rd(Cpu6502 *c, uint16_t addr) {
    return c->mem[addr];
}

static inline uint16_t rd16(Cpu6502 *c, uint16_t addr) {
    return (uint16_t)rd(c, addr) | ((uint16_t)rd(c, (uint16_t)(addr + 1)) << 8);
}

static inline void wr(Cpu6502 *c, uint16_t addr, uint8_t val) {
    c->mem[addr] = val;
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

static inline uint16_t am_imm(Cpu6502 *c)  { return c->pc++; }
static inline uint16_t am_zp(Cpu6502 *c)   { return rd(c, c->pc++); }
static inline uint16_t am_zpx(Cpu6502 *c)  { return (uint8_t)(rd(c, c->pc++) + c->x); }
static inline uint16_t am_zpy(Cpu6502 *c)  { return (uint8_t)(rd(c, c->pc++) + c->y); }
static inline uint16_t am_abs(Cpu6502 *c)  { uint16_t a = rd16(c, c->pc); c->pc += 2; return a; }
static inline uint16_t am_absx(Cpu6502 *c) { uint16_t a = rd16(c, c->pc); c->pc += 2; return (uint16_t)(a + c->x); }
static inline uint16_t am_absy(Cpu6502 *c) { uint16_t a = rd16(c, c->pc); c->pc += 2; return (uint16_t)(a + c->y); }
static inline uint16_t am_izx(Cpu6502 *c)  {
    uint8_t zp = (uint8_t)(rd(c, c->pc++) + c->x);
    return (uint16_t)rd(c, zp) | ((uint16_t)rd(c, (uint8_t)(zp + 1)) << 8);
}
static inline uint16_t am_izy(Cpu6502 *c)  {
    uint8_t zp = rd(c, c->pc++);
    uint16_t base = (uint16_t)rd(c, zp) | ((uint16_t)rd(c, (uint8_t)(zp + 1)) << 8);
    return (uint16_t)(base + c->y);
}

static inline void branch(Cpu6502 *c, bool cond) {
    int8_t rel = (int8_t)rd(c, c->pc++);
    if (cond) {
        c->pc = (uint16_t)(c->pc + rel);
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

    while ((c->cycles - start_cycles) < max_cycles) {
        if (c->pc == 0xFFFF) break;
        uint8_t op = rd(c, c->pc++);
        c->cycles += 2;

        switch (op) {
            /* LDA */
            case 0xA9: c->a = rd(c, am_imm(c));  set_zn(c, c->a); break;
            case 0xA5: c->a = rd(c, am_zp(c));   set_zn(c, c->a); break;
            case 0xB5: c->a = rd(c, am_zpx(c));  set_zn(c, c->a); break;
            case 0xAD: c->a = rd(c, am_abs(c));  set_zn(c, c->a); break;
            case 0xBD: c->a = rd(c, am_absx(c)); set_zn(c, c->a); break;
            case 0xB9: c->a = rd(c, am_absy(c)); set_zn(c, c->a); break;
            case 0xA1: c->a = rd(c, am_izx(c));  set_zn(c, c->a); break;
            case 0xB1: c->a = rd(c, am_izy(c));  set_zn(c, c->a); break;
            /* LDX */
            case 0xA2: c->x = rd(c, am_imm(c));  set_zn(c, c->x); break;
            case 0xA6: c->x = rd(c, am_zp(c));   set_zn(c, c->x); break;
            case 0xB6: c->x = rd(c, am_zpy(c));  set_zn(c, c->x); break;
            case 0xAE: c->x = rd(c, am_abs(c));  set_zn(c, c->x); break;
            case 0xBE: c->x = rd(c, am_absy(c)); set_zn(c, c->x); break;
            /* LDY */
            case 0xA0: c->y = rd(c, am_imm(c));  set_zn(c, c->y); break;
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
            case 0x29: c->a &= rd(c, am_imm(c));  set_zn(c, c->a); break;
            case 0x25: c->a &= rd(c, am_zp(c));   set_zn(c, c->a); break;
            case 0x35: c->a &= rd(c, am_zpx(c));  set_zn(c, c->a); break;
            case 0x2D: c->a &= rd(c, am_abs(c));  set_zn(c, c->a); break;
            case 0x3D: c->a &= rd(c, am_absx(c)); set_zn(c, c->a); break;
            case 0x39: c->a &= rd(c, am_absy(c)); set_zn(c, c->a); break;
            case 0x21: c->a &= rd(c, am_izx(c));  set_zn(c, c->a); break;
            case 0x31: c->a &= rd(c, am_izy(c));  set_zn(c, c->a); break;
            /* ORA */
            case 0x09: c->a |= rd(c, am_imm(c));  set_zn(c, c->a); break;
            case 0x05: c->a |= rd(c, am_zp(c));   set_zn(c, c->a); break;
            case 0x15: c->a |= rd(c, am_zpx(c));  set_zn(c, c->a); break;
            case 0x0D: c->a |= rd(c, am_abs(c));  set_zn(c, c->a); break;
            case 0x1D: c->a |= rd(c, am_absx(c)); set_zn(c, c->a); break;
            case 0x19: c->a |= rd(c, am_absy(c)); set_zn(c, c->a); break;
            case 0x01: c->a |= rd(c, am_izx(c));  set_zn(c, c->a); break;
            case 0x11: c->a |= rd(c, am_izy(c));  set_zn(c, c->a); break;
            /* EOR */
            case 0x49: c->a ^= rd(c, am_imm(c));  set_zn(c, c->a); break;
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
            case 0x69: adc(c, rd(c, am_imm(c)));  break;
            case 0x65: adc(c, rd(c, am_zp(c)));   break;
            case 0x75: adc(c, rd(c, am_zpx(c)));  break;
            case 0x6D: adc(c, rd(c, am_abs(c)));  break;
            case 0x7D: adc(c, rd(c, am_absx(c))); break;
            case 0x79: adc(c, rd(c, am_absy(c))); break;
            case 0x61: adc(c, rd(c, am_izx(c)));  break;
            case 0x71: adc(c, rd(c, am_izy(c)));  break;
            /* SBC */
            case 0xE9: sbc(c, rd(c, am_imm(c)));  break;
            case 0xE5: sbc(c, rd(c, am_zp(c)));   break;
            case 0xF5: sbc(c, rd(c, am_zpx(c)));  break;
            case 0xED: sbc(c, rd(c, am_abs(c)));  break;
            case 0xFD: sbc(c, rd(c, am_absx(c))); break;
            case 0xF9: sbc(c, rd(c, am_absy(c))); break;
            case 0xE1: sbc(c, rd(c, am_izx(c)));  break;
            case 0xF1: sbc(c, rd(c, am_izy(c)));  break;
            /* CMP / CPX / CPY */
            case 0xC9: cmp(c, c->a, rd(c, am_imm(c)));  break;
            case 0xC5: cmp(c, c->a, rd(c, am_zp(c)));   break;
            case 0xD5: cmp(c, c->a, rd(c, am_zpx(c)));  break;
            case 0xCD: cmp(c, c->a, rd(c, am_abs(c)));  break;
            case 0xDD: cmp(c, c->a, rd(c, am_absx(c))); break;
            case 0xD9: cmp(c, c->a, rd(c, am_absy(c))); break;
            case 0xC1: cmp(c, c->a, rd(c, am_izx(c)));  break;
            case 0xD1: cmp(c, c->a, rd(c, am_izy(c)));  break;
            case 0xE0: cmp(c, c->x, rd(c, am_imm(c)));  break;
            case 0xE4: cmp(c, c->x, rd(c, am_zp(c)));   break;
            case 0xEC: cmp(c, c->x, rd(c, am_abs(c)));  break;
            case 0xC0: cmp(c, c->y, rd(c, am_imm(c)));  break;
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
            case 0x4C: c->pc = rd16(c, c->pc); break;
            case 0x6C: {
                uint16_t ptr = rd16(c, c->pc);
                uint16_t lo = rd(c, ptr);
                uint16_t hi = rd(c, (uint16_t)((ptr & 0xFF00) | ((ptr + 1) & 0x00FF)));
                c->pc = lo | (hi << 8);
                break;
            }
            case 0x20: {
                uint16_t target = rd16(c, c->pc);
                uint16_t ret = (uint16_t)(c->pc + 1);
                push(c, (uint8_t)(ret >> 8));
                push(c, (uint8_t)(ret & 0xFF));
                c->pc = target;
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
                uint8_t v = rd(c, am_imm(c));
                uint8_t ax = c->a & c->x;
                c->p = (c->p & ~FLAG_C) | (ax >= v ? FLAG_C : 0);
                c->x = (uint8_t)(ax - v);
                set_zn(c, c->x);
                break;
            }
            /* ANC #imm */
            case 0x0B: case 0x2B:
                c->a &= rd(c, am_imm(c)); set_zn(c, c->a);
                c->p = (c->p & ~FLAG_C) | (c->a >> 7);
                break;
            /* ALR #imm */
            case 0x4B:
                c->a &= rd(c, am_imm(c));
                c->p = (c->p & ~FLAG_C) | (c->a & 1);
                c->a >>= 1; set_zn(c, c->a);
                break;
            /* ARR #imm */
            case 0x6B: {
                uint8_t ci = (c->p & FLAG_C) << 7;
                c->a = ((c->a & rd(c, am_imm(c))) >> 1) | ci;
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
