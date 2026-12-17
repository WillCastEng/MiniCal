# MiniCal

A Google Calendar display for the Waveshare ESP32-S3-LCD-3.16, by Will Cast.

[Setup and controls](https://willcasteng.github.io/MiniCal/)

Open `CalCode/CalCode.ino` in Arduino IDE to build the firmware. Run `setup_minical.py` once over USB to authorize the recipient’s own Google Calendar account. After setup the board syncs directly with Google over Wi-Fi.

The repository contains firmware and setup instructions. Keep OAuth client JSON, refresh tokens, and Wi-Fi credentials out of source control.
