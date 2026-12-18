## SMA-yasdi-ESP (pre-release)

ESP32 firmware that replaces a PC/Docker-based YASDI gateway for **older SMA inverters** (SMAData1 / SMA-Net over RS485). It polls all devices on the bus and publishes the values via MQTT, with automatic discovery for Home Assistant. Works with any device that speaks the YASDI protocol; nothing is hard-coded for specific models.

Test build, not yet verified on all boards. Feedback welcome.

### Changes since 0.3.0-beta11
- **Fix:** channel names containing dots (e.g. `A.Ms.Vol`) are now published with underscores (`A_Ms_Vol`). Home Assistant rejects dots in discovery object IDs, and ioBroker turns them into nested folders, so these channels were missing. Old retained discovery topics for dotted names can be deleted from the broker.

### Features
- **Automatic device discovery.** Finds all devices on the bus, assigns unique network addresses (devices keep a valid address; unaddressed or duplicate ones get a free one) and re-scans periodically (default 30 min, configurable, 0 = manual only). No device count to configure.
- **Generic channel handling.** Reads each device type's channel list directly from the device and decodes all spot values (analog, counter, status). The list is cached in flash. Channel level selectable: user level only (default), user + installer, or all spot values.
- **MQTT.** Retained per-value topics `<prefix>/<serial>/<channel>`, availability per device and for the gateway (last will), and Home Assistant MQTT discovery with units, device classes and state classes. Additional values appear as "diagnostic" entities.
- **Web interface** (access point `192.168.4.1` without password on first start, WLAN scan): status, devices with all current values, settings, firmware, log.
- **Configurable RS485 setup.** RX, TX and DE/RE pins, baud rate (1200 default, 2400, 4800, 9600, 19200), polling interval.
- **Firmware updates from GitHub.** The Firmware tab checks for new releases automatically (after start, daily, and when the tab is opened) and installs on button press. Pre-releases are only offered if "include test versions (beta)" is ticked. Update status is also published via MQTT and as a Home Assistant update entity. Manual upload of a `.bin` is possible too.
- **Log** with levels Error, Warning, Info, Debug (+ decoded frames) and Trace (+ raw bus data), live view, download and browser recording.
- **Sniffer firmware** (separate file): listens passively on the bus and records everything, for analysis and protocol work.

### Supported hardware
- ESP32 DevKit (ESP-WROOM-32), ESP32-C3 SuperMini, WT32-ETH01 (Ethernet)
- RS485 transceiver module with automatic direction control (RX/TX only), or with a DE/RE pin
- Wiring defaults: module RX → GPIO16, module TX → GPIO4 (ESP32 DevKit); see the README for the other boards

### ⚠️ Notes
- Only **one master** may be on the bus. Disconnect any other master (e.g. a PC with a USB RS485 adapter running a YASDI gateway) while this firmware runs.
- Termination (120 Ω) belongs only at the two ends of the bus. Some cheap modules have no bias resistors; if far-away devices are missing, check termination, bias and the common ground.
- Flash this version **via USB** the first time (custom partition table for TLS). Later versions can be installed from the Firmware tab.

### Downloads
`firmware-<board>.bin` for `esp32dev`, `esp32c3-supermini` and `wt32-eth01`, plus `firmware-esp32dev-sniffer.bin` (sniffer only).
