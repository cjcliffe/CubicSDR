// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include <string>
#include <vector>

#include "doctest.h"
#include "SerialPorts.h"

TEST_SUITE("SerialPorts") {
    TEST_CASE("natural sort orders port numbers numerically") {
        CHECK(SerialPorts::naturalLess("COM2", "COM10"));
        CHECK_FALSE(SerialPorts::naturalLess("COM10", "COM2"));
        CHECK(SerialPorts::naturalLess("/dev/ttyUSB0", "/dev/ttyUSB10"));
        CHECK_FALSE(SerialPorts::naturalLess("/dev/ttyUSB10", "/dev/ttyUSB0"));
        CHECK_FALSE(SerialPorts::naturalLess("COM3", "COM3"));
        CHECK(SerialPorts::naturalLess("COM3", "COM4"));
        CHECK(SerialPorts::naturalLess("cu.a", "cu.b"));
    }

    TEST_CASE("com ports parse from friendly names") {
        CHECK(SerialPorts::parseComPort("USB Serial Port (COM3)") == "COM3");
        CHECK(SerialPorts::parseComPort("Communications Port (COM12)") == "COM12");
        CHECK(SerialPorts::parseComPort("Foo (Bar) (COM4)") == "COM4");
        CHECK(SerialPorts::parseComPort("no port here").empty());
        CHECK(SerialPorts::parseComPort("USB Serial Port (COM)").empty());
        CHECK(SerialPorts::parseComPort("USB Serial Port COM5").empty());
    }

    TEST_CASE("by-id names prettify") {
        CHECK(SerialPorts::prettifyByIdName("usb-FTDI_FT232R_USB_UART_A50285BI-if00-port0")
            == "FTDI FT232R USB UART A50285BI-if00-port0");
        CHECK(SerialPorts::prettifyByIdName("pci-0000_00_14.0-usb-0_1_1.0") == "pci-0000 00 14.0-usb-0 1 1.0");
    }

    TEST_CASE("display labels combine description and path") {
        SerialPort full;
        full.path = "COM3";
        full.description = "USB Serial Port";
        CHECK(SerialPorts::displayLabel(full) == "USB Serial Port (COM3)");

        SerialPort bare;
        bare.path = "/dev/ttyUSB0";
        CHECK(SerialPorts::displayLabel(bare) == "/dev/ttyUSB0");

        SerialPort unusable;
        unusable.description = "PL2303HXA PHASED OUT SINCE 2012. PLEASE CONTACT YOUR SUPPLIER.";
        CHECK(SerialPorts::displayLabel(unusable) == unusable.description);
    }
}
