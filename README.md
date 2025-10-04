# Linux kernel module LED driver

## Build instructions
Set your *target architecture*, *toolchain* and *kernel directory* in the provided *Makefile*.

**Run:** <br>
`make`

## Set up your device tree
Add the appropriate LED device into your device tree.
The device must have one GPIO pin and it's *compatible string* needs to be ***led-device***

## Usage
Insert with `insmod led-driver.ko`

`echo <state> <blink-on-time> <blink-off-time> > /dev/led<n>`

Where:


`<state>` - "on" or "off". <br>
`<blink-on-time>` - time in milliseconds the led spends on during a blink cycle. <br>
`<blink-off-time>` - time in milliseconds the led spends off during a blink cycle. <br>


## Examples
Configure /dev/led0 to stay on for 200 ms and then stay off for 400 ms before repeating: <br>
`echo on 200 400 > /dev/led0`

Turn /dev/led0 off: <br>
`echo off 200 400 > /dev/led0`

Turn /dev/led0 on without blinking: <br>
`echo off 0 0 > /dev/led0`

## Demo
[](https://github.com/user-attachments/assets/8a8ae5f7-eb6c-4d08-b38d-6f8b0fded094)
