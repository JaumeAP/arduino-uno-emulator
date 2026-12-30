// Copyright (C) 2026 Jaume Puig
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Something of everything that uno_test.cpp looks at.
#include <Arduino.h>
#include <EEPROM.h>
#include <avr/sleep.h>
#include <avr/wdt.h>

static volatile uint16_t edges = 0;
static uint16_t counted = 0;

static void onEdge()
{
    edges++;
}

void setup()
{
    wdt_enable(WDTO_250MS);
    pinMode(LED_BUILTIN, OUTPUT);
    pinMode(2, INPUT_PULLUP);
    pinMode(4, INPUT_PULLUP);
    attachInterrupt(digitalPinToInterrupt(2), onEdge, CHANGE);
    Serial.begin(115200);
    Serial.println(F("ready"));
}

void loop()
{
    wdt_reset();
    digitalWrite(LED_BUILTIN, millis() / 100 % 2);

    switch (Serial.available() ? Serial.read() : -1)
    {
    case 'a': Serial.println(analogRead(A0)); break;
    case 'e': Serial.println(edges); break;
    case 'p': Serial.println(digitalRead(4)); break;
    case 'm': Serial.println(millis()); break;
    case 'c': counted++; break;
    case 'n': Serial.println(counted); break;
    case 'h': while (true) {}
    case 'r': Serial.println(MCUSR); MCUSR = 0; break;
    case 'w': EEPROM.write(7, 42); break;
    case 'k': Serial.println(EEPROM.read(7)); break;
    case 'o': Serial.println((ACSR >> ACO) & 1); break;
    case 't':
        ADMUX = _BV(REFS1) | _BV(REFS0) | 8;
        for (int i = 0; i < 2; i++)
        {
            delay(2);
            ADCSRA |= _BV(ADSC);
            while (ADCSRA & _BV(ADSC)) {}
        }
        Serial.println(ADC);
        break;
    case 's': cli(); sleep_mode(); break; // until the watchdog
    case 'x': MCUSR = 0; wdt_disable(); cli(); sleep_mode(); break;
    }
    sleep_mode(); // until the next interrupt: millis() has one each 1024 us
}
