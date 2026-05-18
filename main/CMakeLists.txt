idf_component_register(
    SRCS "Yaesu_CP2105_driver_Ver0.0.2.cpp"
         "lcd.c"
         "AT300_Controller.cpp"
         "board_pins.cpp"
         "state_machine.cpp" 
    INCLUDE_DIRS "."
    REQUIRES usb driver
)