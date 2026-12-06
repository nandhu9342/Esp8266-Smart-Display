# ESP8266 TFT Advertisement Display

A Wi-Fi controlled advertisement display built using ESP8266 NodeMCU and a 2.4-inch ILI9341 TFT display.

Control the display wirelessly using a responsive web dashboard hosted directly on the ESP8266. No external server or internet connection is required.

<p align="center">
   <img src="esp8266_display_images/image1.jpeg" width= 350 />  
</p>

## Features

- Wireless message updates through a web dashboard
- Custom text and background colors
- Adjustable font size (1–10)
- Adjustable scrolling speed
- Left, right and static text directions
- Continuous, bounce, blink, fade and static effects
- Left, center and right alignment
- Bold text option
- Portrait and landscape display modes
- EEPROM settings storage
- Mobile-friendly web interface
- Partial TFT screen updates for improved rendering performance

## Hardware

- ESP8266 NodeMCU 1.0 (ESP-12E)
- 2.4-inch ILI9341 TFT display (240 × 320)
- USB cable and connecting wires

## Wiring

| TFT Pin | ESP8266 |
|---|---|
| VCC | 3.3V |
| GND | GND |
| CS | D2 (GPIO4) |
| RESET | D0 (GPIO16) |
| DC | D1 (GPIO5) |
| MOSI | D7 (GPIO13) |
| SCK | D5 (GPIO14) |
| MISO | Not connected |
| LED | 3.3V (if supported) |

The XPT2046 touch controller is not used.

## Required Libraries

- ESP8266 Arduino Core
- Adafruit GFX Library
- Adafruit ILI9341

ESP8266WiFi, ESP8266WebServer, SPI and EEPROM are included with the ESP8266 core.

## Installation

1. Install the ESP8266 board package in Arduino IDE.
2. Install Adafruit GFX and Adafruit ILI9341 libraries.
3. Open `ESP8266_Display.ino`.
4. Select ESP8266 NodeMCU.
5. Select the correct COM port.
6. Upload the code.

## Wi-Fi Setup

Connect to the ESP8266 hotspot:

- SSID: ESP8266-BOARD
- Password: 12345678

Open your browser and visit:

`http://192.168.4.1`
Use the dashboard to customize your display.
(if it is not working, open your serial monitor, you can see correct IP adress there)

## Performance

The project uses a 1-bit off-screen canvas and partial RGB565 updates to reduce unnecessary TFT redraws. Scrolling is time-based to help maintain consistent movement while the web server handles requests.

<p align="center">
   <img src="esp8266_display_images/image2.jpeg" width= 350 />  
</p>

## Project Configuration

- Controller: ESP8266 NodeMCU
- Display: ILI9341
- Resolution: 240 × 320
- Programming environment: Arduino IDE
- Interface: Embedded HTML, CSS and JavaScript

## License

MIT License

## Author

@TechbyNandhu
