// ESP32-DIV V2 interface for M5Launcher.
//
// Differences from the closely-related Marauder-v4-OG target:
//   - Buttons live behind a PCF8574 I²C expander, not real GPIOs. We poll the
//     expander each tick in InputHandler() and translate to the launcher's
//     PrevPress / NextPress / UpPress / DownPress / SelPress / EscPress globals.
//   - Both UP/DOWN+LEFT/RIGHT buttons AND a tap on the touchscreen drive the
//     same input globals, so the user can navigate the launcher list either
//     with the D-pad or by tapping the row.
//   - LEFT + RIGHT pressed together → EscPress (matches the Marauder
//     convention for "back").

#include "powerSave.h"
#include <interface.h>

#include "idf/launcher_platform.h"
#include <CYD28_TouchscreenR.h>
#include <Wire.h>
#include <SPI.h>
#include <PCF8574.h>

CYD28_TouchR touch(320, 240);

static PCF8574 s_pcf(DIV_PCF_ADDR);
static bool    s_pcfReady = false;

static void ensurePcf() {
    if (s_pcfReady) return;
    // ESP32-S3 Arduino-core default Wire pins (SDA=8, SCL=9).
    Wire.begin();
    s_pcf.pinMode(DIV_PCF_BTN_UP,     INPUT_PULLUP);
    s_pcf.pinMode(DIV_PCF_BTN_DOWN,   INPUT_PULLUP);
    s_pcf.pinMode(DIV_PCF_BTN_LEFT,   INPUT_PULLUP);
    s_pcf.pinMode(DIV_PCF_BTN_RIGHT,  INPUT_PULLUP);
    s_pcf.pinMode(DIV_PCF_BTN_SELECT, INPUT_PULLUP);
    s_pcf.begin();
    s_pcfReady = true;
}

/***************************************************************************************
** Function name: _setup_gpio()
** Location: main.cpp
** Description:   initial setup for the device
***************************************************************************************/
void _setup_gpio() {
    ensurePcf();

    // Bind the global SPI to our display pins BEFORE Arduino_GFX gets to
    // call SPI.begin() with its defaults. On ESP32-S3 the default mapping
    // doesn't reach our SCK=36/MOSI=35/MISO=37, so without this the
    // display gets no data and we see a solid white backlight.
    SPI.begin(TFT_SCLK, TFT_MISO, TFT_MOSI);
}

/***************************************************************************************
** Function name: _post_setup_gpio()
** Location: main.cpp
** Description:   second stage gpio setup to make a few functions work
***************************************************************************************/
void _post_setup_gpio() {
    if (!touch.begin(&SPI)) {
        launcherConsolePrintf("%s\n", String("Touch IC not Started").c_str());
        log_i("Touch IC not Started");
    } else {
        launcherConsolePrintf("%s\n", String("Touch IC Started").c_str());
    }

    pinMode(TFT_BL, OUTPUT);
    ledcAttach(TFT_BL, TFT_BRIGHT_FREQ, TFT_BRIGHT_Bits);
    ledcWrite(TFT_BL, bright);
}

/*********************************************************************
** Function: setBrightness
** location: settings.cpp
** set brightness value
**********************************************************************/
void _setBrightness(uint8_t brightval) {
    int dutyCycle;
    if      (brightval == 100) dutyCycle = 250;
    else if (brightval == 75)  dutyCycle = 130;
    else if (brightval == 50)  dutyCycle = 70;
    else if (brightval == 25)  dutyCycle = 20;
    else if (brightval == 0)   dutyCycle = 0;
    else                       dutyCycle = ((brightval * 250) / 100);

    log_i("dutyCycle for bright 0-255: %d", dutyCycle);
    if (!ledcWrite(TFT_BL, dutyCycle)) {
        launcherConsolePrintf("%s\n", String("Failed to set brightness").c_str());
        ledcDetach(TFT_BL);
        ledcAttach(TFT_BL, TFT_BRIGHT_FREQ, TFT_BRIGHT_Bits);
        ledcWrite(TFT_BL, dutyCycle);
    }
}

/*********************************************************************
** Function: InputHandler
** Handles PrevPress / NextPress / UpPress / DownPress / SelPress /
** AnyKeyPress / EscPress from BOTH the PCF8574 buttons and the touch panel.
**********************************************************************/
void InputHandler(void) {
    static unsigned long tm = 0;
    bool throttled = !(launcherMillis() - tm > 200 || LongPress);

    // ───────── Touchscreen ─────────
    if (!throttled) {
        if (touch.touched()) {
            auto t  = touch.getPointScaled();
            auto t2 = touch.getPointRaw();
            launcherConsolePrintf("\nRAW: Touch Pressed on x=%d, y=%d, rot: %d", t2.x, t2.y, rotation);
            launcherConsolePrintf("\nBEF: Touch Pressed on x=%d, y=%d, rot: %d", t.x, t.y, rotation);
            if (rotation == 3) {
                t.y = (tftHeight + 20) - t.y;
                t.x = tftWidth - t.x;
            }
            if (rotation == 0) {
                int tmp = t.x;
                t.x = tftWidth - t.y;
                t.y = tmp;
            }
            if (rotation == 2) {
                int tmp = t.x;
                t.x = t.y;
                t.y = (tftHeight + 20) - tmp;
            }
            launcherConsolePrintf("\nAFT: Touch Pressed on x=%d, y=%d, rot: %d\n", t.x, t.y, rotation);
            tm = launcherMillis();
            if (!wakeUpScreen()) AnyKeyPress = true;
            else return;
            touchPoint.x = t.x;
            touchPoint.y = t.y;
            touchPoint.pressed = true;
            touchHeatMap(touchPoint);
        } else {
            touchPoint.pressed = false;
        }
    }

    // ───────── PCF8574 buttons ─────────
    ensurePcf();
    bool u = s_pcf.digitalRead(DIV_PCF_BTN_UP)     == LOW;
    bool d = s_pcf.digitalRead(DIV_PCF_BTN_DOWN)   == LOW;
    bool l = s_pcf.digitalRead(DIV_PCF_BTN_LEFT)   == LOW;
    bool r = s_pcf.digitalRead(DIV_PCF_BTN_RIGHT)  == LOW;
    bool s = s_pcf.digitalRead(DIV_PCF_BTN_SELECT) == LOW;

    if (u || d || l || r || s) {
        if (!wakeUpScreen()) AnyKeyPress = true;
        else return;
    }

    // LEFT + RIGHT together = Esc / back.
    if (l && r) { EscPress = true; tm = launcherMillis(); return; }

    if (throttled) return;

    if (l) { PrevPress = true; tm = launcherMillis(); }
    if (r) { NextPress = true; tm = launcherMillis(); }
    if (u) { UpPress   = true; tm = launcherMillis(); }
    if (d) { DownPress = true; tm = launcherMillis(); }
    if (s) { SelPress  = true; tm = launcherMillis(); }
}

/*********************************************************************
** Function: powerOff
** location: mykeyboard.cpp
** Turns off the device (or try to)
**********************************************************************/
void powerOff() {
    displayRedStripe("Not Available");
    launcherDelayMs(2000);
}
