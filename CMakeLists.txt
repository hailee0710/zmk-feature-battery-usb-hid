if(CONFIG_ZMK_BATTERY_USB_HID)
  zephyr_library()
  zephyr_library_sources(src/battery_usb_hid.c)
endif()
