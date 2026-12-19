/*
 * harness.c — "virtual bench" for the NASSAR_CAR_V2 firmware, built on simavr.
 *
 * Runs the REAL compiled firmware (sketch.elf) on a simulated ATmega328P @16 MHz and exposes a tiny
 * line protocol on stdin/stdout so a script can act as the ESP32 / the world:
 *
 *   RUN <ms>            advance virtual time by <ms>
 *   TX <hex>            queue bytes for the UART RX line (injected at 9600 baud pacing)
 *   SONAR <cm>          obstacle distance seen by the HC-SR04 model (0 = no echo at all)
 *   ADC <ch> <mV>       analog input voltage (A0..A5) in millivolts
 *   GYRO <raw>          raw int16 value of QMI8658C GyrZ (regs 0x3F/0x40)
 *   GYROID <byte>       WHO_AM_I value (0 = gyro "absent": reads return 0 -> firmware must cope)
 *   PIN <B|C|D><n> <0|1> drive an input pin (e.g. D2 = key)
 *   WATCH <B|C|D><n>    log every change of a pin as  "P <us> <pin> <level>"
 *   REGS                dump a few registers
 *   EEGET <off> <len>   print EEPROM bytes as  "EE <hex>"
 *   EESET <off> <hex>   write EEPROM bytes directly (e.g. to corrupt a saved copy)
 *   RESET               hardware reset of the MCU (EEPROM content is kept, like a real power cycle)
 *   QUIT
 *
 * Output lines:  B <us> <byte>   (UART TX byte from the firmware)
 *                P <us> <pin> <level>
 *                REGS ...   /  RESET <us>  /  DONE
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "sim_avr.h"
#include "sim_elf.h"
#include "sim_time.h"
#include "sim_cycle_timers.h"
#include "avr_uart.h"
#include "avr_ioport.h"
#include "avr_adc.h"
#include "avr_twi.h"
#include "avr_eeprom.h"

#define F_CPU_HZ 16000000UL
#define CYC_PER_BYTE (F_CPU_HZ / 9600 * 10)

static avr_t *avr;
/* ── QMI8658C model: 7-bit address 0x6B, 8-bit register file, auto-increment, STOP between write and read allowed ── */
static avr_irq_t *qmi_irq;
static uint8_t qmi_mem[256];
static uint8_t qmi_sel = 0, qmi_reg = 0, qmi_present = 1;
static int qmi_idx = 0;
static void qmi_hook(struct avr_irq_t *irq, uint32_t value, void *param) {
  (void)irq; (void)param;
  avr_twi_msg_irq_t v; v.u.v = value;
  if (v.u.twi.msg & TWI_COND_STOP) { qmi_sel = 0; qmi_idx = 0; }
  if (v.u.twi.msg & TWI_COND_START) {
    qmi_sel = 0; qmi_idx = 0;
    if ((v.u.twi.addr >> 1) == 0x6B && qmi_present) {
      qmi_sel = v.u.twi.addr;
      avr_raise_irq(qmi_irq + TWI_IRQ_OUTPUT, avr_twi_irq_msg(TWI_COND_ACK, qmi_sel, 1));
    }
  }
  if (qmi_sel) {
    if (v.u.twi.msg & TWI_COND_WRITE) {
      avr_raise_irq(qmi_irq + TWI_IRQ_OUTPUT, avr_twi_irq_msg(TWI_COND_ACK, qmi_sel, 1));
      if (qmi_idx == 0) qmi_reg = v.u.twi.data; else qmi_mem[qmi_reg++] = v.u.twi.data;
      qmi_idx++;
    }
    if (v.u.twi.msg & TWI_COND_READ) {
      avr_raise_irq(qmi_irq + TWI_IRQ_OUTPUT, avr_twi_irq_msg(TWI_COND_READ, qmi_sel, qmi_mem[qmi_reg++]));
    }
  }
}
static avr_irq_t *uart_in, *uart_out;
static avr_irq_t *pin_irq[3][8];
static avr_irq_t *adc_irq[8];
static uint8_t txq[1 << 16];
static unsigned txh = 0, txt = 0;
static uint64_t next_tx_cycle = 0;
static int sonar_cm = 0;
static int pin_prev[3][8];
static uint16_t min_sp = 0xFFFF;
static uint32_t min_sp_pc = 0;

static unsigned long long now_us(void) { return (unsigned long long)avr_cycles_to_usec(avr, avr->cycle); }
static int port_idx(char p) { return p == 'B' ? 0 : p == 'C' ? 1 : p == 'D' ? 2 : -1; }

static void uart_out_cb(struct avr_irq_t *irq, uint32_t value, void *param) {
  (void)irq; (void)param;
  printf("B %llu %u\n", now_us(), value & 0xFF);
}

static void pin_cb(struct avr_irq_t *irq, uint32_t value, void *param) {
  (void)irq;
  int code = (int)(intptr_t)param;
  int pi = code >> 4, bit = code & 15;
  printf("P %llu %c%d %u\n", (unsigned long long)avr_cycles_to_nsec(avr, avr->cycle), "BCD"[pi], bit, value & 1);
}

/* ── HC-SR04 model: a rising edge on TRIG (D13 = PB5) produces an ECHO pulse (D12 = PB4) ── */
static avr_cycle_count_t echo_fall(struct avr_t *a, avr_cycle_count_t when, void *p) {
  (void)a; (void)when; (void)p;
  avr_raise_irq(pin_irq[0][4], 0);
  return 0;
}
static avr_cycle_count_t echo_rise(struct avr_t *a, avr_cycle_count_t when, void *p) {
  (void)when; (void)p;
  avr_raise_irq(pin_irq[0][4], 1);
  avr_cycle_timer_register_usec(a, (uint32_t)sonar_cm * 58u, echo_fall, NULL);
  return 0;
}
static void trig_cb(struct avr_irq_t *irq, uint32_t value, void *param) {
  (void)irq; (void)param;
  int v = value & 1;
  int prev = pin_prev[0][5];
  pin_prev[0][5] = v;
  if (v && !prev && sonar_cm > 0)
    avr_cycle_timer_register_usec(avr, 450, echo_rise, NULL);
}


/* ── IR receiver model (TSOP-like, active-low on D9 = PB1): plays back an NEC frame or a repeat frame ── */
typedef struct { uint32_t us; uint8_t level; } ir_ev_t;
static ir_ev_t ir_ev[200];
static int ir_n = 0, ir_i = 0;
static avr_cycle_count_t ir_step(struct avr_t *a, avr_cycle_count_t when, void *p) {
  (void)p;
  if (ir_i >= ir_n) return 0;
  avr_raise_irq(pin_irq[0][1], ir_ev[ir_i].level);
  uint32_t dur = ir_ev[ir_i].us;
  ir_i++;
  if (ir_i >= ir_n) return 0;
  return when + avr_usec_to_cycles(a, dur);
}
static void ir_add(int mark, uint32_t us) {            /* mark => line LOW */
  ir_ev[ir_n].level = mark ? 0 : 1; ir_ev[ir_n].us = us; ir_n++;
}
static void ir_play(void) {
  ir_i = 0;
  avr_cycle_timer_register_usec(avr, 10, (avr_cycle_timer_t)ir_step, NULL);
}

/* idle levels: key released (D2 high, pull-up), battery 7.4 V via the 1:~4.5 divider -> ~0.9 V at A3 */
static int batt_mv = 900;
static void idle_levels(void) {
  avr_raise_irq(pin_irq[2][2], 1);
  avr_raise_irq(pin_irq[0][1], 1);          /* IR receiver idles HIGH */
  avr_raise_irq(adc_irq[3], batt_mv);
}
/* after avr_reset() the port's PIN latch is cleared but the IRQ still remembers its old value, and simavr ignores a raise
   with an unchanged value: toggle the external inputs so the new (reset) port state really sees them HIGH again.
   No instruction runs between the two raises, so the firmware never sees the short LOW. */
static void reassert_inputs(void) {
  avr_raise_irq(pin_irq[2][2], 0); avr_raise_irq(pin_irq[2][2], 1);
  avr_raise_irq(pin_irq[0][1], 0); avr_raise_irq(pin_irq[0][1], 1);
  avr_raise_irq(adc_irq[3], batt_mv + 1); avr_raise_irq(adc_irq[3], batt_mv);
}

static int run_until(uint64_t target) {
  static int first = 1;
  while (avr->cycle < target) {
    if (txh < txt && avr->cycle >= next_tx_cycle) {
      avr_raise_irq(uart_in, txq[txh++]);
      next_tx_cycle = avr->cycle + CYC_PER_BYTE;
    }
    int st = avr_run(avr);
    uint16_t sp = (uint16_t)(avr->data[0x5D] | (avr->data[0x5E] << 8));
    if (sp > 0x100 && sp < min_sp) { min_sp = sp; min_sp_pc = avr->pc; }
    if (avr->pc == 0) {
      if (!first) printf("RESET %llu\n", now_us());
    }
    first = 0;
    if (st == cpu_Done || st == cpu_Crashed) { printf("DONE %d %llu\n", st, now_us()); return -1; }
  }
  return 0;
}

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: harness sketch.elf\n"); return 2; }
  elf_firmware_t f;
  memset(&f, 0, sizeof f);
  if (elf_read_firmware(argv[1], &f) != 0) { fprintf(stderr, "cannot read %s\n", argv[1]); return 2; }
  strcpy(f.mmcu, "atmega328p");
  f.frequency = F_CPU_HZ;

  avr = avr_make_mcu_by_name("atmega328p");
  if (!avr) { fprintf(stderr, "no such mcu\n"); return 2; }
  avr_init(avr);
  avr->vcc = avr->avcc = avr->aref = 5000;
  avr_load_firmware(avr, &f);
  avr->log = 0;                        /* silence simavr's own chatter */

  uart_in  = avr_io_getirq(avr, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_INPUT);
  uart_out = avr_io_getirq(avr, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_OUTPUT);
  avr_irq_register_notify(uart_out, uart_out_cb, NULL);
  { uint32_t flags = 0; avr_ioctl(avr, AVR_IOCTL_UART_GET_FLAGS('0'), &flags);
    flags &= ~AVR_UART_FLAG_STDIO; flags |= AVR_UART_FLAG_POLL_SLEEP; /* no stdio echo */
    avr_ioctl(avr, AVR_IOCTL_UART_SET_FLAGS('0'), &flags); }

  const char ports[3] = {'B', 'C', 'D'};
  for (int p = 0; p < 3; p++)
    for (int b = 0; b < 8; b++)
      pin_irq[p][b] = avr_io_getirq(avr, AVR_IOCTL_IOPORT_GETIRQ(ports[p]), IOPORT_IRQ_PIN0 + b);
  for (int c = 0; c < 8; c++) adc_irq[c] = avr_io_getirq(avr, AVR_IOCTL_ADC_GETIRQ, ADC_IRQ_ADC0 + c);

  avr_irq_register_notify(pin_irq[0][5], trig_cb, NULL);   /* D13 = TRIG */

  memset(qmi_mem, 0, sizeof qmi_mem);
  qmi_mem[0x00] = 0x05;                                     /* WHO_AM_I of QMI8658C */
  { const char *names[] = {"qmi.in", "qmi.out"};
    qmi_irq = avr_alloc_irq(&avr->irq_pool, 0, 2, names);
    avr_irq_register_notify(qmi_irq + TWI_IRQ_INPUT, qmi_hook, NULL);
    uint32_t base = AVR_IOCTL_TWI_GETIRQ(0);
    avr_connect_irq(avr_io_getirq(avr, base, TWI_IRQ_OUTPUT), qmi_irq + TWI_IRQ_INPUT);
    avr_connect_irq(qmi_irq + TWI_IRQ_OUTPUT, avr_io_getirq(avr, base, TWI_IRQ_INPUT)); }

  idle_levels();
  setvbuf(stdout, NULL, _IOLBF, 0);
  printf("READY\n");
  fflush(stdout);

  char line[512];
  while (fgets(line, sizeof line, stdin)) {
    char cmd[32] = {0};
    sscanf(line, "%31s", cmd);
    if (!strcmp(cmd, "RUN")) {
      double ms = 0; sscanf(line, "RUN %lf", &ms);
      uint64_t target = avr->cycle + (uint64_t)(ms * (F_CPU_HZ / 1000.0));
      int r = run_until(target);
      printf("T %llu\n", now_us());
      fflush(stdout);
      if (r) break;
    } else if (!strcmp(cmd, "TX")) {
      char hex[1024] = {0}; sscanf(line, "TX %1023s", hex);
      for (size_t i = 0; hex[i] && hex[i + 1]; i += 2) {
        unsigned v; sscanf(hex + i, "%2x", &v);
        txq[txt++ & 0xFFFF] = (uint8_t)v;
      }
    } else if (!strcmp(cmd, "SONAR")) {
      sscanf(line, "SONAR %d", &sonar_cm);
    } else if (!strcmp(cmd, "ADC")) {
      int ch, mv; if (sscanf(line, "ADC %d %d", &ch, &mv) == 2 && ch >= 0 && ch < 8) { avr_raise_irq(adc_irq[ch], mv); if (ch == 3) batt_mv = mv; }
    } else if (!strcmp(cmd, "GYRO")) {
      int raw; if (sscanf(line, "GYRO %d", &raw) == 1) { qmi_mem[0x3F] = raw & 0xFF; qmi_mem[0x40] = (raw >> 8) & 0xFF; }
    } else if (!strcmp(cmd, "GYROID")) {
      int id; if (sscanf(line, "GYROID %d", &id) == 1) { qmi_present = (id != 0); qmi_mem[0x00] = (uint8_t)id; }
    } else if (!strcmp(cmd, "PIN")) {
      char pn[8] = {0}; int lv;
      if (sscanf(line, "PIN %7s %d", pn, &lv) == 2) {
        int pi = port_idx(pn[0]), b = pn[1] - '0';
        if (pi >= 0 && b >= 0 && b < 8) avr_raise_irq(pin_irq[pi][b], lv);
      }
    } else if (!strcmp(cmd, "WATCH")) {
      char pn[8] = {0};
      if (sscanf(line, "WATCH %7s", pn) == 1) {
        int pi = port_idx(pn[0]), b = pn[1] - '0';
        if (pi >= 0 && b >= 0 && b < 8) avr_irq_register_notify(pin_irq[pi][b], pin_cb, (void *)(intptr_t)((pi << 4) | b));
      }
    } else if (!strcmp(cmd, "REGS")) {
      uint8_t *d = avr->data;
      printf("REGS portb=%u ddrb=%u portd=%u ddrd=%u pinb=%u tccr0a=%u ocr0a=%u ocr0b=%u ocr1a=%u ocr1b=%u sp=%u minsp=%u minsp_pc=%u t=%llu\n",
             d[0x25], d[0x24], d[0x2B], d[0x2A], d[0x23], d[0x44], d[0x47], d[0x48],
             d[0x88] | (d[0x89] << 8), d[0x8A] | (d[0x8B] << 8),
             d[0x5D] | (d[0x5E] << 8), min_sp, min_sp_pc, now_us());
      fflush(stdout);
    } else if (!strcmp(cmd, "IR")) {
      unsigned v = 0; if (sscanf(line, "IR %x", &v) == 1) {
        ir_n = 0;
        ir_add(1, 9000 + 60); ir_add(0, 4500 - 60);
        for (int b = 31; b >= 0; b--) {
          ir_add(1, 560 + 60);
          ir_add(0, ((v >> b) & 1) ? 1690 - 60 : 560 - 60);
        }
        ir_add(1, 560 + 60); ir_add(0, 100000);
        ir_play();
      }
    } else if (!strcmp(cmd, "IRREP")) {
      ir_n = 0; ir_add(1, 9000 + 60); ir_add(0, 2250 - 60); ir_add(1, 560 + 60); ir_add(0, 100000); ir_play();
    } else if (!strcmp(cmd, "EEGET")) {
      unsigned off = 0, len = 0;
      if (sscanf(line, "EEGET %u %u", &off, &len) == 2 && off + len <= 1024) {
        avr_eeprom_desc_t ee = { .ee = NULL, .offset = (uint16_t)off, .size = len };
        avr_ioctl(avr, AVR_IOCTL_EEPROM_GET, &ee);
        printf("EE ");
        for (unsigned i = 0; i < len; i++) printf("%02x", ee.ee ? ee.ee[i] : 0);
        printf("\n");
        fflush(stdout);
      }
    } else if (!strcmp(cmd, "EESET")) {
      unsigned off = 0; char hex[2100] = {0};
      if (sscanf(line, "EESET %u %2099s", &off, hex) == 2) {
        uint8_t buf[1024]; unsigned n = 0;
        for (size_t i = 0; hex[i] && hex[i + 1] && n < sizeof buf; i += 2) { unsigned v; sscanf(hex + i, "%2x", &v); buf[n++] = (uint8_t)v; }
        if (off + n <= 1024) {
          avr_eeprom_desc_t ee = { .ee = buf, .offset = (uint16_t)off, .size = n };
          avr_ioctl(avr, AVR_IOCTL_EEPROM_SET, &ee);
        }
      }
    } else if (!strcmp(cmd, "RESET")) {
      avr_reset(avr);
      reassert_inputs();
      txh = txt;                               /* drop bytes that were still on the wire */
    } else if (!strcmp(cmd, "SPRESET")) {
      min_sp = 0xFFFF;
    } else if (!strcmp(cmd, "QUIT")) {
      break;
    }
  }
  return 0;
}
