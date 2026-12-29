// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Measurements that conformance_test.cpp compares with a real UNO, printed as
// "name value". It also runs on a board; the PWM lines and the watchdog period
// are measured from outside.
#include <Arduino.h>
#include <EEPROM.h>
#include <Wire.h>
#include <avr/eeprom.h>
#include <avr/sleep.h>
#include <avr/wdt.h>

static uint8_t resetCause __attribute__((section(".noinit")));
static volatile uint8_t pinChanges, watchdogs;

void readResetCause() __attribute__((naked, used, section(".init3")));
void readResetCause()
{
    resetCause = MCUSR;
    MCUSR = 0;
    wdt_disable();
}

ISR(PCINT0_vect) { pinChanges++; }
ISR(WDT_vect) { watchdogs++; }

static void report(const char *name, long value)
{
    Serial.print(name);
    Serial.print(' ');
    Serial.println(value);
    Serial.flush();
}

static void mark(const char *word)
{
    Serial.println(word);
    Serial.flush();
}

// The cycles of `code`, less those of reading the counter.
#define CYCLES(name, code)                                       \
    do                                                           \
    {                                                            \
        cli();                                                   \
        TCCR1A = 0;                                              \
        TCCR1B = 1;                                              \
        uint16_t a = TCNT1;                                      \
        uint16_t b = TCNT1;                                      \
        uint16_t c = TCNT1;                                      \
        __asm__ __volatile__(code ::: "r0", "r1", "r24");        \
        uint16_t d = TCNT1;                                      \
        sei();                                                   \
        report(name, (long)(d - c) - (long)(b - a));             \
    } while (0)

static uint16_t adc(uint8_t mux)
{
    ADMUX = mux;
    delay(5);
    for (uint8_t i = 0; i < 2; i++)
    {
        ADCSRA |= _BV(ADSC);
        while (ADCSRA & _BV(ADSC)) {}
    }
    return ADC;
}

void setup()
{
    Serial.begin(115200);
    if (resetCause & _BV(WDRF))
    {
        report("reset_cause_after_watchdog", resetCause);
        report("eeprom_after_watchdog", EEPROM.read(100));
        mark("DONE");
        return;
    }
    report("reset_cause_at_power_on", resetCause);

    CYCLES("cycles_10_nop", "nop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\nnop");
    CYCLES("cycles_rcall_ret", "rcall 1f\nrjmp 2f\n1: ret\n2:");
    CYCLES("cycles_mul", "mul r24,r24\nclr r1");
    CYCLES("cycles_lds_sts", "lds r24,0x0100\nsts 0x0100,r24");
    CYCLES("cycles_push_pop", "push r0\npop r0");
    CYCLES("cycles_lpm", "lpm r24,Z");

    pinMode(8, OUTPUT);
    PINB = _BV(0);
    report("toggle_by_pin_register", PORTB & 1);

    report("adc_1v_avcc", adc(0x40));
    report("adc_0v55_internal", adc(0xC1));
    report("adc_bandgap", adc(0x4E));
    report("adc_ground", adc(0x4F));
    report("adc_temperature", adc(0xC8));
    analogReference(DEFAULT);
    unsigned long t = micros();
    for (uint8_t i = 0; i < 100; i++) analogRead(A0);
    report("adc_100_reads_us", micros() - t);

    t = micros();
    for (uint8_t i = 0; i < 10; i++) eeprom_write_byte((uint8_t *)(int)i, i);
    eeprom_busy_wait();
    report("eeprom_10_writes_us", micros() - t);
    EEPROM.write(100, 77);

    Serial.begin(9600);
    t = micros();
    for (uint8_t i = 0; i < 200; i++) Serial.write('.');
    Serial.flush();
    unsigned long us = micros() - t;
    Serial.println();
    Serial.flush();
    Serial.begin(115200);
    report("uart_200_bytes_9600_us", us);

    Wire.begin();
    Wire.setWireTimeout(20000, true);
    Wire.beginTransmission(0x50);
    report("twi_nobody_answers", Wire.endTransmission());
    Wire.end();

    // Pin 8 is moved from outside: pin change and input capture.
    pinMode(8, INPUT);
    TCCR1A = 0;
    TCCR1B = _BV(ICES1) | 1;
    TIFR1 = _BV(ICF1);
    PCICR = _BV(PCIE0);
    PCMSK0 = _BV(PCINT0);
    mark("EDGE");
    delay(20);
    report("pin_change_interrupts", pinChanges);
    report("input_capture_flag", (TIFR1 >> ICF1) & 1);
    PCICR = 0;
    TCCR1A = _BV(WGM10); // Timer1 as the core leaves it
    TCCR1B = _BV(CS11) | _BV(CS10);

    const uint8_t pwm[] = {3, 5, 6, 9, 10, 11};
    for (uint8_t pin : pwm) analogWrite(pin, 64);
    delay(10);
    mark("PWM");
    delay(100);
    mark("PWMEND");
    for (uint8_t pin : pwm) digitalWrite(pin, LOW);

    PRR = _BV(PRTIM0);
    t = millis();
    delayMicroseconds(16000);
    delayMicroseconds(16000);
    unsigned long counted = millis() - t;
    PRR = 0;
    report("millis_with_timer0_off", counted);

    // Only the watchdog can wake a power-down.
    cli();
    wdt_reset();
    WDTCSR = _BV(WDCE) | _BV(WDE);
    WDTCSR = _BV(WDIE) | _BV(WDP2) | _BV(WDP0);
    sei();
    watchdogs = 0;
    set_sleep_mode(SLEEP_MODE_PWR_DOWN);
    sleep_mode();
    uint8_t woke = watchdogs;
    wdt_disable();
    report("power_down_woken_by_watchdog", woke);

    mark("WDT");
    wdt_enable(WDTO_250MS);
    for (;;) {}
}

void loop() {}
