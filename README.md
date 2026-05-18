# Yaesu_CP2105_Driver_ESP32S3

## Language

* English (this page)
* [日本語 README](README_JP.md)

Custom CP2105 USB Host Driver for ESP32-S3
for YAESU CAT Communication

A standalone YAESU CAT communication system
for ESP32-S3 using a custom CP2105 USB Host driver.

## Overview

This project provides a custom CP2105 USB Host driver
for ESP32-S3.

It enables direct CAT communication between ESP32-S3
and YAESU transceivers using USB,
without requiring Linux, Raspberry Pi, or a PC.

The driver was developed specifically for YAESU transceivers
that use Silicon Labs CP2105 USB-UART bridge devices.

This project also supports transceivers with
an internal USB HUB configuration,
such as the YAESU FTDX3000.

The system operates as a fully standalone solution
using only ESP32-S3.

---

## Features

* ESP32-S3 USB Host support
* Custom CP2105 driver implementation
* YAESU CAT communication
* Built-in USB HUB support (FTDX3000 compatible)
* Standalone operation without PC
* ESP-IDF based implementation
* Real-time CAT command processing

---

## Supported Models (Tested)

* YAESU FT-891
* YAESU FTDX3000
  (internal USB HUB supported)

---

## Example Application

### YAESU AT-300 Controller (ESP32-S3)

This repository also includes
an example application for controlling
the Kenwood AT-300 automatic antenna tuner.

The AT-300 controller operates entirely on ESP32-S3
and performs automatic tuning via YAESU CAT control.

### AT-300 Operation Flow

1. Retrieve the current mode and output power
2. Change the mode to AM
3. Set low power output (example: 10W)
4. Start transmission (TX1)
5. Monitor the TT signal and perform tuning
6. Stop transmission after tuning completes (TX0)
7. Restore original mode and power settings

---

## File Structure

### Core Driver

`Yaesu_CP2105_driver_Ver0.0.2.cpp`

* USB Host control
* CP2105 control
* CAT command send/receive
* Rig status acquisition
* HUB device support

---

### Linux Kernel Reference Source

`linux_kernel_reference/`

Reference source files used during development:

* `cp210x.c`
* `hub.c`

These files were used for studying
Linux USB Host and CP210x driver behavior
during the ESP32-S3 driver implementation.

---

## ESP-IDF Managed Components

This project uses ESP-IDF managed components,
including USB Host related libraries provided by Espressif.

The managed_components directory is not included
in this repository because the components can be
automatically downloaded by ESP-IDF.

Some components were studied during
the CP2105 driver implementation.

---

### Example Application

`AT300_Controller.cpp`

Main application

* Initialization
* Main loop
* State machine control

`state_machine.cpp`

Core tuning logic

* State transitions
* SW / TT signal handling
* Timer management
* LCD control

`lcd.c / lcd.h`

LCD display control

* I2C LCD support
* READY / TUNE / ERROR display

`board_pins.h / board_pins.cpp`

Hardware configuration

* GPIO assignment
* Control signal mapping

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

## Notes

* Enable CAT control on the transceiver
* Ensure baud rate settings match
* USB communication uses CP2105
* Tuning is always performed at low power

---

## Additional Information

This project was developed
to achieve fully standalone YAESU CAT control
on ESP32-S3 without using Linux systems.

The CP2105 driver was implemented specifically
for ESP32-S3 USB Host operation.

---

## Reference Web Page

https://ji1fgx.com/en/260408.php


---

## License

This project is licensed under the MIT License.
See the LICENSE file for details.

---

## Author

JI1FGX/DU9
Kouichi Ueno
