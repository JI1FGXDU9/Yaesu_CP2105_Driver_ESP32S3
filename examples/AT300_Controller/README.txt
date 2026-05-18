# YAESU AT-300 Controller (ESP32-S3)

## Overview

This software is designed to automatically control
the Kenwood AT-300 automatic antenna tuner
using an ESP32-S3 as a USB host.

The system communicates with YAESU transceivers
via CAT control and performs automatic tuning operations.

It operates as a fully standalone solution
without requiring a PC.

---

## Operation Flow

1. Retrieve the current mode and output power
   of the transceiver
2. Change the mode to AM
3. Set the output power to low power
   (example: 10W)
4. Start transmission (TX1)
5. Monitor the TT signal and perform tuning
6. Stop transmission after tuning completes (TX0)
7. Restore the original mode and power settings

---

## File Structure

### `AT300_Controller.cpp`

Main application (`app_main`)

* Initialization
* Main loop
* Calls `state_machine`

---

### `state_machine.cpp`

Core tuning control logic

* State transitions
  (`IDLE / REQUEST / TUNING / HOLD / ERROR`)
* SW / TT signal handling
* Timer management
* LCD display control

### `state_machine.h`

Function declarations for `state_machine`

---

### `Yaesu_CP2105_driver_Ver0.0.2.cpp`

YAESU CAT communication driver

* USB Host control
* CP2105 control (custom driver)
* CAT command send/receive
* Rig status acquisition (`MODE / POWER`)

---

### `board_pins.h / board_pins.cpp / board_pins.c`

Hardware configuration

* GPIO pin definitions
* SW / TT / TS / DISP signal assignments

---

### `lcd.c / lcd.h`

LCD display control

* I2C LCD support (example: 1602 LCD)
* Status display (`READY / TUNE / ERROR`)

---

### `CMakeLists.txt`

ESP-IDF build configuration

### `idf_component.yml`

Component configuration file

---

## Development Environment

* ESP-IDF v5.5.x
* ESP32-S3
* Windows / Linux

---

## Build & Flash

Run the following command
in the project directory:

```bash
idf.py -p COM18 flash monitor
```

---

## Command Description

### `idf.py`

ESP-IDF build tool

### `-p COM18`

Specifies the serial port  
(Change according to your environment)

### `flash`

Compile and flash firmware

### `monitor`

Start serial monitor  
(Display logs for debugging)

---

## Notes

* Enable CAT control on the transceiver
* Ensure baud rate settings match
  (example: 38400 bps)
* USB communication is performed via CP2105
* Tuning is always executed at low power

---

## Supported Models (Tested)

* YAESU FT-891
* YAESU FTDX3000
  (with built-in USB HUB support)

---

## Additional Information

This software is a fully standalone control system
operating solely on ESP32-S3.

It combines:

* USB Host functionality
* CP2105 communication
* YAESU CAT control
* State machine-based control logic

---

## License

This project is licensed under the MIT License.  
See the LICENSE file for details.

---

## Author

JI1FGX / DU9  
Kouichi Ueno
