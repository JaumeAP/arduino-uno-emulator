// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Measurements that conformance_test.cpp compares with a real UNO, printed as
// "name value". It also runs on a board; the PWM lines and the watchdog period
// are measured from outside, and pins 2, 4, 8, 10, 11, 12 and 13 are wired to
// what the test says at each mark.
#include <Arduino.h>
#include <EEPROM.h>
#include <Wire.h>
#include <avr/eeprom.h>
#include <avr/sleep.h>
#include <avr/wdt.h>

static uint8_t resetCause __attribute__((section(".noinit")));
static volatile uint8_t pinChanges, watchdogs, conversions, edges, ready;
static volatile uint16_t entered;

void readResetCause() __attribute__((naked, used, section(".init3")));
void readResetCause()
{
    resetCause = MCUSR;
    MCUSR = 0;
    wdt_disable();
}

ISR(PCINT0_vect) { pinChanges++; }
ISR(WDT_vect) { watchdogs++; }
static volatile uint8_t timer2Overflows = 0;
ISR(TIMER2_OVF_vect) { timer2Overflows++; }
ISR(ADC_vect) { conversions++; }
ISR(INT0_vect) { edges++; }
ISR(EE_READY_vect)
{
    if (++ready == 3) EECR &= ~_BV(EERIE);
}

// Reads the counter before anything else.
ISR(TIMER1_COMPB_vect, ISR_NAKED)
{
    __asm__ __volatile__("push r24\n"
                         "lds r24, %0\nsts %1, r24\n"
                         "lds r24, %0+1\nsts %1+1, r24\n"
                         "pop r24\nreti\n" :: "n"(_SFR_MEM_ADDR(TCNT1)), "i"(&entered));
}

static void report(const char *name, long value)
{
    Serial.print(name);
    Serial.print(' ');
    Serial.println(value);
    Serial.flush();
}

// The same, with the name kept in flash: there is no room left in RAM.
static void report(const __FlashStringHelper *name, long value)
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

// What the datasheet says of the timers beyond the PWM of analogWrite().
static void timers()
{
    cli();
    TCCR1A = 0;
    TCCR1B = 0;
    TCNT1 = 1000;
    TCCR1B = 1;
    TCCR1B = 0;
    delayMicroseconds(10);
    const uint16_t stopped = TCNT1;

    // Clear on compare match: the counter never gets to the overflow.
    OCR1A = 99;
    TCNT1 = 0;
    TCCR1B = _BV(WGM12) | _BV(CS10);
    TIFR1 = 0xFF;
    delayMicroseconds(100);
    const uint8_t compare = TIFR1;

    // Fast PWM takes a new compare value at the bottom: 20 is not seen in the
    // period it is written in, nor 200 yet.
    TCCR1B = 0;
    OCR1B = 200;
    TCNT1 = 0;
    TCCR1A = _BV(WGM10);
    TCCR1B = _BV(WGM12) | _BV(CS12) | _BV(CS10);
    OCR1B = 20;
    TIFR1 = 0xFF;
    delayMicroseconds(3000);
    const uint8_t buffered = TIFR1;

    // Up and down: 510 ticks of 4 us.
    TCCR2A = _BV(WGM20);
    TCCR2B = _BV(CS22);
    TCNT2 = 0;
    TIFR2 = _BV(TOV2);
    while (!(TIFR2 & _BV(TOV2))) {}
    TIFR2 = _BV(TOV2);
    TCCR1B = 0;
    TCCR1A = 0;
    TCNT1 = 0;
    TCCR1B = _BV(CS11);
    while (!(TIFR2 & _BV(TOV2))) {}
    const uint16_t period = TCNT1;

    TCCR1B = 0;
    sei();

    report("timer_stopped_keeps_count", stopped);
    report("timer_ctc_flags", compare & (_BV(TOV1) | _BV(OCF1A)));
    report("timer_compare_buffered", (buffered >> OCF1B) & 1);
    report("timer2_phase_correct_half_us", period);
}

// From the write to the end of the byte, by polling.
static uint16_t spiCycles(uint8_t control, uint8_t status, uint8_t data)
{
    SPCR = control;
    SPSR = status;
    cli();
    TCNT1 = 0;
    SPDR = data;
    while (!(SPSR & _BV(SPIF))) {}
    const uint16_t cycles = TCNT1;
    sei();
    return cycles;
}

static void spi()
{
    TCCR1A = 0;
    TCCR1B = 1;
    TIMSK1 = 0;
    pinMode(10, OUTPUT);
    digitalWrite(10, HIGH);
    pinMode(11, OUTPUT);
    pinMode(13, OUTPUT);
    const uint8_t MASTER = _BV(SPE) | _BV(MSTR);
    report("spi_f2_cycles", spiCycles(MASTER, _BV(SPI2X), 0x55));
    report("spi_f16_cycles", spiCycles(MASTER | _BV(SPR0), 0, 0x55));
    report("spi_f128_cycles", spiCycles(MASTER | _BV(SPR1) | _BV(SPR0), 0, 0x55));

    uint8_t right = 0;
    mark("LOOP"); // 11 to 12
    for (uint8_t mode = 0; mode < 8; mode++)
    {
        spiCycles(MASTER | _BV(SPR0) | mode << CPHA, 0, 0x35 + mode);
        right += SPDR == 0x35 + mode;
    }
    report("spi_loop_all_modes", right);

    SPCR = MASTER | _BV(SPR1);
    SPDR = 1;
    SPDR = 2;
    delayMicroseconds(100);
    report("spi_collision", (SPSR >> WCOL) & 1);
    report("spi_first_byte_stays", SPDR);

    // Without its clock it stays where it was, and its registers are closed.
    SPDR = 0x77;
    PRR = _BV(PRSPI);
    delayMicroseconds(200);
    SPCR = 0;
    PRR = 0;
    report("spi_stopped_by_prr", (SPSR >> SPIF) & 1);
    report("spi_register_closed", SPCR == (MASTER | _BV(SPR1)));
    delayMicroseconds(100);
    report("spi_goes_on", (SPSR >> SPIF) & 1);
    report("spi_goes_on_data", SPDR);

    // Another master takes the bus.
    SPCR = MASTER;
    pinMode(10, INPUT);
    mark("SELECT");
    delay(5);
    report("spi_loses_the_bus", (SPSR & _BV(SPIF)) && !(SPCR & _BV(MSTR)));
    SPDR;

    pinMode(13, INPUT);
    pinMode(11, INPUT);
    pinMode(12, OUTPUT);
    SPCR = _BV(SPE);
    SPDR = 0xA6;
    mark("SLAVE");
    delay(5);
    report("spi_slave_receives", SPSR & _BV(SPIF) ? SPDR : -1);
    SPCR = 0;
    pinMode(12, INPUT);
}

static void triggers()
{
    // Timer0 overflows 976.6 times in a second.
    ADMUX = _BV(REFS0);
    ADCSRB = _BV(ADTS2);
    ADCSRA = _BV(ADEN) | _BV(ADATE) | _BV(ADIE) | 7;
    delay(5);
    conversions = 0;
    delay(200);
    report("adc_by_timer0_in_200ms", conversions);

    // From the match of Timer1 to the result: 13.5 clocks of 128 cycles.
    ADCSRA = _BV(ADEN) | _BV(ADATE) | 7;
    ADCSRB = 0;
    TCCR1B = 0;
    TCCR1A = 0;
    TCNT1 = 0;
    OCR1B = 1000;
    TIFR1 = 0xFF;
    ADCSRB = _BV(ADTS2) | _BV(ADTS0);
    while (ADCSRA & _BV(ADSC)) {}
    ADCSRA |= _BV(ADIF);
    cli();
    TCCR1B = 1;
    while (!(ADCSRA & _BV(ADIF))) {}
    const uint16_t took = TCNT1 - 1000;
    sei();
    report("adc_by_timer1_cycles", took);

    // An edge on pin 2, with its interrupt off.
    EICRA = _BV(ISC01);
    EIFR = _BV(INTF0);
    ADCSRB = _BV(ADTS1);
    ADCSRA |= _BV(ADIE);
    conversions = 0;
    mark("PIN2");
    delay(10);
    report("adc_by_pin_2", conversions);
    EIFR = _BV(INTF0);

    // An interrupt enabled with its flag already up comes at once.
    mark("PIN2");
    delay(10);
    EIMSK = _BV(INT0);
    __asm__ __volatile__("nop\nnop");
    EIMSK = 0;
    report("late_enable_interrupts", edges);
    edges = 0;

    // Without its clock a conversion waits.
    ADCSRA = _BV(ADEN) | 7;
    ADCSRA |= _BV(ADSC);
    PRR = _BV(PRADC);
    delayMicroseconds(500);
    PRR = 0;
    report("adc_stopped_by_prr", (ADCSRA >> ADSC) & 1);
    delayMicroseconds(250);
    report("adc_goes_on", (ADCSRA >> ADIF) & 1);
    ADCSRB = 0;
}

static void latency()
{
    TCCR1B = 0;
    TCCR1A = 0;
    TCNT1 = 0;
    OCR1B = 100;
    TIFR1 = 0xFF;
    TIMSK1 = _BV(OCIE1B);
    TIMSK0 = 0;
    TCCR1B = 1;
    __asm__ __volatile__(".rept 200\nnop\n.endr");
    TIMSK0 = _BV(TOIE0);
    TIMSK1 = 0;
    report("interrupt_response", entered - 100);

    // The one of the EEPROM lasts for as long as there is nothing to write.
    ready = 0;
    EECR |= _BV(EERIE);
    delayMicroseconds(50);
    report("eeprom_ready_interrupts", ready);

    // Phase correct, with the top moved below the counter: no match, so it goes
    // on up.
    TCCR1B = 0;
    TCCR1A = _BV(WGM11);
    ICR1 = 5000;
    TCNT1 = 4000;
    TCCR1B = _BV(WGM13) | 1;
    ICR1 = 1000;
    delayMicroseconds(200);
    report("top_below_the_counter", TCNT1 > 6000);

    pinMode(4, INPUT);
    mark("PULSE");
    delay(2);
    // The longest of ten: the interrupt of Timer0 shortens some.
    unsigned long pulse = 0;
    for (uint8_t i = 0; i < 10; i++) pulse = max(pulse, pulseIn(4, HIGH, 20000));
    report("pulse_in_us", pulse);
    mark("PULSEEND");

    // 11 bits of 10 us: start, the address, its answer and stop.
    Wire.begin();
    unsigned long t = micros();
    Wire.beginTransmission(0x50);
    Wire.endTransmission();
    report("twi_address_us", micros() - t);

    // A device at 0x42 gives back what is written to it, plus 1.
    Wire.beginTransmission(0x42);
    Wire.write(10);
    Wire.write(20);
    t = micros();
    const uint8_t error = Wire.endTransmission();
    report("twi_two_bytes_us", micros() - t);
    report("twi_error", error);
    t = micros();
    const uint8_t got = Wire.requestFrom(0x42, 2);
    report("twi_read_us", micros() - t);
    const int first = Wire.read(), second = Wire.read();
    report("twi_device", got == 2 ? first * 100 + second : -1);

    // A master that takes its time after the START: SCL waits for it.
    const auto step = [](uint8_t control) {
        TWCR = control | _BV(TWINT) | _BV(TWEN);
        const unsigned long start = millis();
        while (!(TWCR & _BV(TWINT)) && millis() - start < 5) {}
        delayMicroseconds(20);
        return TWCR & _BV(TWINT) ? TWSR & 0xF8 : -1;
    };
    report("twi_slow_start", step(_BV(TWSTA)));
    TWDR = 0x42 << 1;
    report("twi_slow_address", step(0));
    TWDR = 7;
    report("twi_slow_data", step(0));
    TWCR = _BV(TWINT) | _BV(TWEN) | _BV(TWSTO);
    delay(1);
    Wire.end();

    // A device on the SPI bus answers each byte with the next number.
    mark("SPIDEVICE");
    DDRB |= _BV(2) | _BV(3) | _BV(5);
    SPCR = _BV(SPE) | _BV(MSTR);
    SPDR = 0x41;
    while (!(SPSR & _BV(SPIF))) {}
    report("spi_device", SPDR);
    SPCR = 0;
    DDRB &= ~(_BV(2) | _BV(3) | _BV(5));

    // An edge on pin 2 wakes it from a power-down.
    EICRA = _BV(ISC01);
    EIFR = _BV(INTF0);
    EIMSK = _BV(INT0);
    mark("WAKE");
    set_sleep_mode(SLEEP_MODE_PWR_DOWN);
    sleep_mode();
    report("woken_by_edge", edges);
    EIMSK = 0;
}

// The test is the master: it writes to 0x33, reads from it and calls all.
static void twiSlave()
{
    TWAR = 0x33 << 1 | _BV(TWGCE);
    TWCR = _BV(TWEA) | _BV(TWEN);
    mark("MASTER");
    uint8_t statuses[8] = {0}, got = 0, count = 0;
    const unsigned long start = millis();
    while (count < 8 && millis() - start < 30)
    {
        if (!(TWCR & _BV(TWINT))) continue;
        const uint8_t status = TWSR & 0xF8;
        statuses[count++] = status;
        if (status == 0x80 || status == 0x90) got += TWDR;
        if (status == 0xA8) TWDR = 0x5A;
        // A slow routine: the master has to wait for TWINT to be cleared.
        if (status == 0xA0) delayMicroseconds(200);
        TWCR = _BV(TWINT) | _BV(TWEA) | _BV(TWEN);
    }
    delay(2);
    TWCR = 0;
    char name[] = "twi_slave_1";
    for (uint8_t i = 0; i < 8; i++, name[10]++) report(name, statuses[i]);
    report("twi_slave_got", got);

    // Another one holds SDA low while this one sends a 1.
    TWCR = _BV(TWINT) | _BV(TWSTA) | _BV(TWEN);
    while (!(TWCR & _BV(TWINT))) {}
    mark("FIGHT");
    delay(2);
    TWDR = 0xA0;
    TWCR = _BV(TWINT) | _BV(TWEN);
    delay(2);
    report("twi_arbitration_lost", TWCR & _BV(TWINT) ? TWSR & 0xF8 : -1);
    TWCR = _BV(TWINT) | _BV(TWEN);
    delay(5);
    TWCR = 0;
}

static uint8_t exchange(uint8_t data, uint16_t *cycles)
{
    cli();
    TCNT1 = 0;
    UDR0 = data;
    while (!(UCSR0A & _BV(RXC0))) {}
    const uint16_t took = TCNT1;
    sei();
    if (cycles) *cycles = took;
    return UDR0;
}

// The synchronous modes, with XCK on pin 4. Pin 1 is wired to pin 0.
static void uartModes()
{
    mark("UARTLOOP");
    delay(2);
    Serial.end();
    TCCR1A = 0;
    TCCR1B = 1;
    DDRD |= _BV(4);
    uint16_t spiCycles, syncCycles;

    UBRR0 = 0;
    UCSR0C = _BV(UMSEL01) | _BV(UMSEL00);
    UCSR0B = _BV(RXEN0) | _BV(TXEN0);
    UBRR0 = 7;
    const uint8_t spi = exchange(0xC3, &spiCycles);
    UCSR0B = 0;

    UCSR0C = _BV(UMSEL00) | _BV(UCSZ01) | _BV(UCSZ00);
    UCSR0B = _BV(RXEN0) | _BV(TXEN0);
    delayMicroseconds(20);
    const uint8_t sync = exchange(0x5B, &syncCycles);
    delayMicroseconds(20);
    UCSR0B = 0;

    Serial.begin(115200);
    delay(1);
    Serial.println();
    mark("XCK");
    Serial.end();
    DDRD &= ~_BV(4);
    UCSR0C = _BV(UMSEL00) | _BV(UCSZ01) | _BV(UCSZ00);
    UCSR0B = _BV(RXEN0) | _BV(TXEN0);
    delay(3);
    while (UCSR0A & _BV(RXC0)) UDR0;
    const uint8_t slave = exchange(0x96, 0);
    delayMicroseconds(100);
    UCSR0B = 0;

    Serial.begin(115200);
    delay(1);
    Serial.println();
    mark("UARTEND");
    report("uart_spi_cycles", spiCycles);
    report("uart_spi_byte", spi);
    report("uart_sync_cycles", syncCycles);
    report("uart_sync_byte", sync);
    report("uart_sync_slave_byte", slave);
}

// What is of the whole chip: the clock prescaler, MCUCR, the digital inputs,
// the modes of the EEPROM and the sequence of the watchdog.
static void chip()
{
    cli();
    CLKPR = 3; // without CLKPCE first, nothing
    const uint8_t ignored = CLKPR;
    CLKPR = _BV(CLKPCE);
    CLKPR = 3; // divided by 8
    const uint8_t taken = CLKPR;
    sei();
    // The EEPROM keeps its own time: in one eighth of the cycles.
    unsigned long t = micros();
    eeprom_write_byte((uint8_t *)101, 1);
    eeprom_busy_wait();
    const unsigned long slow = micros() - t;
    cli();
    CLKPR = _BV(CLKPCE);
    CLKPR = 0;
    sei();
    report(F("prescaler_without_enable"), ignored);
    report(F("prescaler_divide_by_8"), taken);
    report(F("prescaler_eeprom_write_us"), slow);

    DDRD |= _BV(7); // pin 7 low, then an input with its pull-up turned off
    PORTD &= ~_BV(7);
    MCUCR = _BV(PUD);
    DDRD &= ~_BV(7);
    PORTD |= _BV(7);
    delayMicroseconds(4);
    report(F("pull_ups_off"), (PIND >> 7) & 1);
    MCUCR = 0;
    delayMicroseconds(4);
    report(F("pull_ups_on"), (PIND >> 7) & 1);
    PORTD &= ~_BV(7);

    DDRC |= _BV(0);
    PORTC |= _BV(0);
    delayMicroseconds(4);
    DIDR0 = _BV(ADC0D);
    report(F("disabled_digital_input"), PINC & 1);
    DIDR0 = 0;
    report(F("enabled_digital_input"), PINC & 1);
    PORTC &= ~_BV(0);
    DDRC &= ~_BV(0);

    // Erase only, and write only, which turns no 0 into a 1.
    EEPROM.write(102, 0xF0);
    eeprom_busy_wait();
    cli();
    EEAR = 102;
    EEDR = 0x3C;
    EECR = _BV(EEPM1);
    EECR |= _BV(EEMPE);
    EECR |= _BV(EEPE);
    sei();
    t = micros();
    eeprom_busy_wait();
    const unsigned long half = micros() - t;
    report(F("eeprom_write_only"), EEPROM.read(102));
    report(F("eeprom_write_only_us"), half);
    cli();
    EECR = _BV(EEPM0);
    EECR |= _BV(EEMPE);
    EECR |= _BV(EEPE);
    sei();
    eeprom_busy_wait();
    report(F("eeprom_erase_only"), EEPROM.read(102));
    EECR = 0;

    cli();
    wdt_reset();
    WDTCSR = _BV(WDCE) | _BV(WDE);
    const uint8_t armed = WDTCSR; // too slow to then turn it off within the four cycles
    wdt_disable();
    sei();
    report(F("watchdog_enable_sequence"), (armed >> WDE) & 1);

    cli();
    MCUCR = _BV(IVSEL); // without IVCE first, nothing
    const uint8_t unmoved = MCUCR;
    MCUCR = _BV(IVCE);
    MCUCR = _BV(IVSEL);
    const uint8_t moved = MCUCR;
    MCUCR = _BV(IVCE);
    MCUCR = 0;
    sei();
    report(F("vectors_without_enable"), unmoved);
    report(F("vectors_moved"), moved);
}

// Rules of the data sheet for single registers. All on pins that nothing
// outside drives.
static void rules()
{
    cli();
    // The 16-bit registers of Timer1 share one TEMP for their high bytes.
    TCCR1A = 0;
    TCCR1B = 0;
    TCNT1 = 0x1234;
    TCNT1H = 0xAB; // alone, it goes no further than TEMP
    const uint16_t alone = TCNT1;
    OCR1AH = 0x56;
    TCNT1L = 0x78; // takes the high byte that OCR1AH left
    const uint16_t shared = TCNT1;
    OCR1A = 0x1111;
    OCR1AH = 0x22;
    const uint16_t compare = OCR1A;
    ICR1 = 0;
    TCCR1B = _BV(WGM13) | _BV(WGM12); // ICR1 is the top: it can be written
    ICR1 = 0x0456;
    TCCR1B = 0;
    ICR1 = 0x0123; // and now it cannot
    const uint16_t capture = ICR1;

    // A forced compare moves the pin and raises no flag.
    DDRD |= _BV(6);
    PORTD &= ~_BV(6);
    TCCR0B = 0;
    TCCR0A = _BV(COM0A0);
    TIFR0 = _BV(OCF0A);
    TCCR0B = _BV(FOC0A);
    delayMicroseconds(1);
    const uint8_t forced = (PIND >> 6) & 1;
    const uint8_t forcedFlag = (TIFR0 >> OCF0A) & 1;
    TCCR0A = 0;
    DDRD &= ~_BV(6);

    // Writing TCNT0 blocks the compare match of the next timer clock.
    OCR0A = 10;
    TCNT0 = 10;
    TIFR0 = _BV(OCF0A);
    TCCR0B = _BV(CS00);
    __asm__ __volatile__("nop\nnop\nnop\nnop");
    TCCR0B = 0;
    const uint8_t blocked = (TIFR0 >> OCF0A) & 1;

    // TSM holds the prescaler in reset, and the timer with it.
    TCNT0 = 0;
    GTCCR = _BV(TSM) | _BV(PSRSYNC);
    TCCR0B = _BV(CS01);
    delayMicroseconds(50);
    const uint8_t held = TCNT0;
    GTCCR = 0;
    delayMicroseconds(50);
    const uint8_t released = TCNT0 != 0;
    TCCR0B = _BV(CS01) | _BV(CS00); // as the core leaves it
    TCCR0A = _BV(WGM01) | _BV(WGM00);

    // Pin change and INT1 on pins that the program drives itself.
    DDRC |= _BV(2);
    PCICR = 0;
    PCMSK1 = _BV(PCINT10);
    PCIFR = _BV(PCIF1);
    PINC = _BV(2);
    delayMicroseconds(1);
    const uint8_t changed = (PCIFR >> PCIF1) & 1;
    PCMSK1 = 0;
    PCIFR = _BV(PCIF1);
    DDRC &= ~_BV(2);
    PORTC &= ~_BV(2);

    DDRD |= _BV(3);
    PORTD &= ~_BV(3);
    EIMSK = 0;
    EICRA = _BV(ISC11) | _BV(ISC10); // rising
    EIFR = _BV(INTF1);
    PORTD |= _BV(3);
    delayMicroseconds(1);
    const uint8_t rose = (EIFR >> INTF1) & 1;
    EIFR = _BV(INTF1);
    PORTD &= ~_BV(3);
    delayMicroseconds(1);
    const uint8_t fell = (EIFR >> INTF1) & 1;
    EICRA = 0;
    DDRD &= ~_BV(3);

    // Without the sequence, WDE is not cleared and the period does not change.
    wdt_reset();
    WDTCSR = _BV(WDCE) | _BV(WDE);
    WDTCSR = _BV(WDE) | _BV(WDP3);
    WDTCSR = 0;
    const uint8_t kept = WDTCSR;
    wdt_reset();
    wdt_disable();
    sei();

    ADMUX = _BV(REFS0) | _BV(ADLAR) | 0x0E; // the bandgap, left adjusted
    ADCSRA = _BV(ADEN) | _BV(ADPS2) | _BV(ADPS1) | _BV(ADPS0);
    delay(2);
    ADCSRA |= _BV(ADSC);
    loop_until_bit_is_clear(ADCSRA, ADSC);
    const uint8_t left = ADCH;
    const uint8_t done = (ADCSRA >> ADIF) & 1;
    ADCSRA |= _BV(ADIF);
    const uint8_t cleared = (ADCSRA >> ADIF) & 1;
    ADMUX = _BV(REFS0);

    report(F("temp_high_byte_alone"), alone);
    report(F("temp_shared"), shared);
    report(F("temp_compare_read"), compare);
    report(F("icr1_write_without_top"), capture);
    report(F("forced_compare_pin"), forced);
    report(F("forced_compare_flag"), forcedFlag);
    report(F("compare_blocked_by_write"), blocked);
    report(F("tsm_holds_timer"), held);
    report(F("tsm_released"), released);
    report(F("pin_change_on_output"), changed);
    report(F("int1_rising"), rose);
    report(F("int1_not_falling"), fell);
    report(F("watchdog_without_sequence"), kept);
    report(F("adc_left_adjusted"), left);
    report(F("adc_flag"), done);
    report(F("adc_flag_cleared"), cleared);
}

static void moreRules()
{
    cli();
    // A forced compare of Timer1 moves the pin, and in CTC does not clear it.
    DDRB |= _BV(1);
    PORTB &= ~_BV(1);
    TCCR1B = 0;
    TCCR1A = _BV(COM1A0);
    TCCR1B = _BV(WGM12);
    TCNT1 = 100;
    TCCR1C = _BV(FOC1A);
    delayMicroseconds(1);
    const uint8_t forced = (PINB >> 1) & 1;
    const uint16_t kept = TCNT1;
    TCCR1A = 0;
    TCCR1B = 0;
    DDRB &= ~_BV(1);

    // The CPU is halted while the EEPROM is read, and while a write starts.
    eeprom_busy_wait();
    TCCR1B = _BV(CS10);
    uint16_t a = TCNT1, b = TCNT1;
    const uint16_t nothing = b - a;
    EEAR = 0;
    a = TCNT1;
    EECR |= _BV(EERE);
    b = TCNT1;
    const uint16_t reading = b - a - nothing;
    EEAR = 103;
    EEDR = 1;
    a = TCNT1;
    EECR |= _BV(EEMPE); // the write has to start within four cycles of this
    EECR |= _BV(EEPE);
    b = TCNT1;
    const uint16_t writing = b - a - nothing;
    TCCR1B = 0;
    eeprom_busy_wait();

    // In interrupt and reset mode, the first time-out clears WDIE.
    wdt_reset();
    WDTCSR = _BV(WDCE) | _BV(WDE);
    WDTCSR = _BV(WDIE) | _BV(WDE); // 16 ms
    watchdogs = 0;
    sei();
    while (!watchdogs) {}
    cli();
    const uint8_t after = WDTCSR & (_BV(WDIE) | _BV(WDE));
    wdt_reset();
    wdt_disable();
    sei();

    // ADLAR changes what is read of the last result, at once.
    ADMUX = _BV(REFS0) | 0x0E;
    delay(2);
    ADCSRA |= _BV(ADSC);
    loop_until_bit_is_clear(ADCSRA, ADSC);
    const uint16_t right = ADC;
    ADMUX |= _BV(ADLAR);
    const uint16_t moved = ADC;
    ADMUX = _BV(REFS0);

    Serial.flush();
    const uint8_t done = (UCSR0A >> TXC0) & 1;
    UCSR0A |= _BV(TXC0);
    const uint8_t cleared = (UCSR0A >> TXC0) & 1;

    report(F("forced_compare_1_pin"), forced);
    report(F("forced_compare_1_count"), kept);
    report(F("eeprom_read_halt"), reading);
    report(F("eeprom_write_halt"), writing);
    report(F("watchdog_interrupt_clears_wdie"), after);
    report(F("adlar_at_once"), moved == (uint16_t)(right << 6));
    report(F("uart_complete"), done);
    report(F("uart_complete_cleared"), cleared);
}

static void busRules()
{
    cli();
    // Writing SPDR during a transfer collides; reading SPSR and then SPDR
    // clears both flags.
    DDRB |= _BV(2) | _BV(3) | _BV(5);
    SPSR = 0;
    SPCR = _BV(SPE) | _BV(MSTR) | _BV(SPR1); // fosc/64: 512 cycles
    SPDR = 0x55;
    SPDR = 0xAA;
    const uint8_t collided = (SPSR >> WCOL) & 1;
    delayMicroseconds(60);
    const uint8_t flags = SPSR & (_BV(SPIF) | _BV(WCOL));
    (void)SPDR;
    const uint8_t after = SPSR & (_BV(SPIF) | _BV(WCOL));
    SPCR = 0;
    DDRB &= ~(_BV(2) | _BV(3) | _BV(5));

    // TWDR can only be written while TWINT is set.
    TWCR = _BV(TWEN);
    TWDR = 0x12;
    const uint8_t twi = (TWCR >> TWWC) & 1;
    TWCR = 0;

    // While a write runs, the address of the EEPROM does not change.
    eeprom_busy_wait();
    EEAR = 104;
    EEDR = 2;
    EECR |= _BV(EEMPE);
    EECR |= _BV(EEPE);
    EEAR = 7;
    const uint16_t address = EEAR;
    eeprom_busy_wait();
    sei();

    // Disabling the receiver throws away what it holds.
    Serial.flush();
    const uint8_t control = UCSR0B;
    UCSR0B = control & ~(_BV(RXEN0) | _BV(RXCIE0));
    UCSR0B = control;
    const uint8_t empty = (UCSR0A >> RXC0) & 1;

    report(F("spi_collision"), collided);
    report(F("spi_flags"), flags);
    report(F("spi_flags_after_read"), after);
    report(F("twi_write_collision"), twi);
    report(F("eeprom_address_while_writing"), address);
    report(F("uart_receiver_off"), empty);
}

static void sleepOnce(uint8_t mode)
{
    set_sleep_mode(mode);
    sleep_enable();
    sei();
    sleep_cpu();
    sleep_disable();
}

static void analogRules()
{
    // The comparator sees pins that the program drives: the bandgap against
    // AIN1, pin 7.
    cli();
    DDRD |= _BV(7);
    PORTD &= ~_BV(7);
    ADCSRB = 0;
    ACSR = _BV(ACBG);
    delayMicroseconds(100);
    const uint8_t above = (ACSR >> ACO) & 1;
    ACSR = _BV(ACBG) | _BV(ACIS1) | _BV(ACIS0) | _BV(ACI); // rising output
    PORTD |= _BV(7);
    delayMicroseconds(5);
    const uint8_t below = (ACSR >> ACO) & 1;
    const uint8_t noRise = (ACSR >> ACI) & 1;
    PORTD &= ~_BV(7);
    delayMicroseconds(5);
    const uint8_t rise = (ACSR >> ACI) & 1;
    ACSR = _BV(ACD) | _BV(ACI);
    ACSR = 0;
    DDRD &= ~_BV(7);

    // With ACME and the converter off, ADMUX chooses the negative input.
    DDRC |= _BV(3);
    PORTC |= _BV(3);
    ADCSRA &= ~_BV(ADEN);
    ADCSRB = _BV(ACME);
    ADMUX = _BV(REFS0) | 3;
    ACSR = _BV(ACBG);
    delayMicroseconds(100);
    const uint8_t multiplexed = (ACSR >> ACO) & 1;
    ACSR = 0;
    ADCSRB = 0;
    ADCSRA |= _BV(ADEN);

    // A conversion keeps the channel that it started with.
    PORTC |= _BV(3);
    ADCSRA |= _BV(ADSC);
    delayMicroseconds(20);
    ADMUX = _BV(REFS0) | 0x0F; // ground
    loop_until_bit_is_clear(ADCSRA, ADSC);
    const uint16_t locked = ADC;
    PORTC &= ~_BV(3);
    DDRC &= ~_BV(3);
    ADMUX = _BV(REFS0);
    sei();

    // SLEEP without SE does nothing.
    SMCR = _BV(SM1); // power-down, not enabled
    __asm__ __volatile__("sleep");
    const uint8_t stayed = 1;

    // ADC noise reduction starts a conversion, stops Timer0 and wakes with the
    // result.
    Serial.flush();
    ADCSRA |= _BV(ADIF);
    ADCSRA |= _BV(ADIE);
    cli();
    const uint8_t before = TCNT0;
    sleepOnce(SLEEP_MODE_ADC);
    const uint8_t passed = TCNT0 - before;
    const uint8_t converted = (ADCSRA & _BV(ADSC)) == 0;
    ADCSRA &= ~_BV(ADIE);

    // With CLKPR the start-up of the crystal stays as long: 16384 of its own
    // cycles, about 1 ms. Timer1 cannot see it, so the watchdog times it.
    report(F("comparator_above"), above);
    report(F("comparator_below"), below);
    report(F("comparator_no_falling_flag"), noRise);
    report(F("comparator_rising_flag"), rise);
    report(F("comparator_multiplexed"), multiplexed);
    report(F("adc_channel_locked"), locked);
    report(F("sleep_without_enable"), stayed);
    report(F("noise_reduction_converts"), converted);
    report(F("noise_reduction_stops_timer0"), passed < 4);

    // A pin whose digital input is off raises no pin change.
    cli();
    DDRC |= _BV(2);
    PORTC &= ~_BV(2);
    DIDR0 = _BV(ADC2D);
    PCMSK1 = _BV(PCINT10);
    PCIFR = _BV(PCIF1);
    PINC = _BV(2);
    delayMicroseconds(1);
    const uint8_t silent = (PCIFR >> PCIF1) & 1;
    PCMSK1 = 0;
    PCIFR = _BV(PCIF1);
    DIDR0 = 0;
    DDRC &= ~_BV(2);
    PORTC &= ~_BV(2);
    sei();
    report(F("pin_change_disabled_input"), silent);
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

    timers();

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
    TCNT1 = 0;                // or it would have to come down from far above its top

    spi();
    triggers();
    latency();
    twiSlave();
    uartModes();
    chip();
    rules();
    moreRules();
    busRules();
    analogRules();
    TCCR1A = _BV(WGM10);
    TCCR1B = _BV(CS11) | _BV(CS10);
    TCNT1 = 0;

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
    // SLEEP does nothing unless SE allows it, and in idle Timer0 goes on.
    t = micros();
    sleep_cpu();
    unsigned long notAsleep = micros() - t;
    set_sleep_mode(SLEEP_MODE_IDLE);
    sleep_mode();
    wdt_disable();
    report("power_down_woken_by_watchdog", woke);
    report("sleep_without_enable_us", notAsleep);

    // Timer2 goes on in power-save and in extended standby, and wakes the chip.
    // The watchdog is there if it does not.
    cli();
    TCCR2A = 0;
    TCCR2B = _BV(CS22) | _BV(CS21) | _BV(CS20);
    wdt_reset();
    WDTCSR = _BV(WDCE) | _BV(WDE);
    WDTCSR = _BV(WDIE) | _BV(WDP2) | _BV(WDP1);
    sei();
    const uint8_t modes[] = {SLEEP_MODE_PWR_SAVE, SLEEP_MODE_EXT_STANDBY};
    uint8_t woken[2];
    for (uint8_t i = 0; i < 2; i++)
    {
        TCNT2 = 0;
        TIFR2 = _BV(TOV2);
        timer2Overflows = 0;
        TIMSK2 = _BV(TOIE2);
        set_sleep_mode(modes[i]);
        sleep_mode();
        woken[i] = timer2Overflows;
        TIMSK2 = 0;
    }
    wdt_disable();
    TCCR2B = 0;
    set_sleep_mode(SLEEP_MODE_IDLE);
    report("power_save_woken_by_timer2", woken[0]);
    report("extended_standby_woken_by_timer2", woken[1]);

    // A low level asks for INT0 without raising its flag.
    cli();
    pinMode(2, OUTPUT);
    digitalWrite(2, HIGH);
    EIMSK = 0;
    EICRA = 0;
    EIFR = _BV(INTF0);
    digitalWrite(2, LOW);
    delayMicroseconds(4);
    const uint8_t flagged = EIFR & _BV(INTF0);
    pinMode(2, INPUT_PULLUP);
    sei();
    report("int0_low_level_flag", flagged);

    // Fast PWM with the compare value at the top stays high.
    pinMode(9, OUTPUT);
    TCCR1A = _BV(COM1A1) | _BV(WGM11);
    TCCR1B = _BV(WGM13) | _BV(WGM12) | _BV(CS11);
    ICR1 = 999; // only now that it is the top
    OCR1A = 999;
    delay(5);
    PCICR = 0;
    PCMSK0 = _BV(PCINT1);
    PCIFR = _BV(PCIF0);
    delay(20);
    report("fast_pwm_at_top_changes", PCIFR & _BV(PCIF0));
    PCMSK0 = 0;
    TCCR1B = 0;
    TCCR1A = 0;

    mark("WDT");
    wdt_enable(WDTO_250MS);
    for (;;) {}
}

void loop() {}
