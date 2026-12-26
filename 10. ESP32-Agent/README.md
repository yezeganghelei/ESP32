# esp32-agent

Natural-language ESP32 agent MVP: unified chip facts, pin validation, Arduino / ESP-IDF / ESPHome / MicroPython, code generation. Hardware differences are already handled, so generated code can be compiled and run directly after download.


## ESP32 Agent Coding

https://github.com/user-attachments/assets/6f0c3883-0673-43ae-923d-7939587bcc04

https://esp32agent-ai.com/

## Capabilities

Describe the feature you want in natural language; the agent plans the project,
generates code, builds it, flashes the board, and reports test/diagnostic results.
You do not write code or remember toolchain commands.

### Natural language in, working firmware out

| You say | What happens |
|---|---|
| "Using an ESP32-S3 board, generate an ESPHome camera project, then build, flash and debug it." | ESPHome project + `esphome config/compile/upload` + boot/log triage |
| "Using an ESP32-S3 board, light up the LCD." | Display project (pins, driver, init) + build/flash + display checks |
| "Using an ESP32-S3 board, generate a light-sensor project." | Sensor project (ADC/GPIO/I2C) + build/flash + read-back verification |
| "Generate a temperature/humidity sensor feature and show the readings on the screen, GPIO4." | Temp/humidity sensor driver + display on GPIO4 + build/flash + read-back verification |
| "Fetch local weather and show it on a 0.96-inch screen; ESP32-S3, GPIO5/GPIO6." | Wi-Fi HTTP client + 0.96-inch I2C OLED on GPIO5/6 + build/flash + display checks |
| "Fetch current stock quotes and show them on the screen." | Wi-Fi stock API client + display + build/flash + display checks |
| "Show a button and some text with LVGL." | LVGL UI project (display, optional touch) + build/flash |
| "Generate a project that reads a motion sensor and shows it on the screen; ESP32-S3, GPIO6." | Motion/IMU sensor driver + GPIO6 wiring + display + build/flash + read-back |
| "Generate an ESPHome project to light a WS2812 LED on GPIO6 and connect it to Home Assistant." | ESPHome YAML + WS2812 + native API/OTA + upload + HA integration |
| "Add a webcam feature so I can view the camera stream on my phone; ESP32-Camera board." | Camera project + SoftAP/HTTP MJPEG server + build/flash + stream check |



### Multiple frameworks

One shared spec generates projects for all four targets:

- **ESP-IDF** - native ESP32 project (`CMakeLists.txt` + `sdkconfig.defaults`)
- **Arduino** - Arduino CLI / PlatformIO
- **ESPHome** - YAML
- **MicroPython** - `main.py` (+ `lib/`)

### Hardware knowledge built in

Board profiles, chip facts, reserved/strapping pins and interface capabilities
(I2C / SPI / UART / PWM / ADC / I2S, etc.) are internalized in the repo. The agent
already knows each board's usable pins and constraints, so you do **not** need to
read the hardware manual - just describe the functional requirement.

Supported board profiles live in `src/esp32_agent/facts/boards/` (each folder has a
`board.json` with pins, reserved/strapping pins and interfaces). 

Chip facts live in `src/esp32_agent/facts/chips/`.

### Ready-made examples

**94** standalone example projects ship in `examples/`, each buildable on its own:

| Framework | Examples |
|---|---:|
| ESP-IDF | 33 |
| Arduino | 31 |
| MicroPython | 18 |
| ESPHome | 12 |
| **Total** | **94** |


