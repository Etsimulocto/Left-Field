# Left-Field

Left-hand USB shortcut controller in a HappyJarz-style stand. The prototype uses nine copper-wire touch pads, a small OLED and an optional push encoder. The PC mapper assigns one keyboard key with any combination of Ctrl, Shift, Alt and Win to each control.

## Stand layout

The mapper follows the sketch's hand-rest shape. Pads 1–6 follow the finger arc and pads 7–9 sit on the angled thumb wing. The OLED sits at the upper right and the encoder is near the inside of the thumb wing. Leave the middle of the rest clear so the palm does not trigger a pad. Lay out the nine touch centers on a cardboard or balsa mockup and check left-hand reach before drilling.

Use nine separate smooth copper loops or short bent strips, recessed flush with the top. Each pad has its own insulated lead. Keep the leads short, separated from one another and clear of the USB wiring. Keep each electrode isolated from metalwork and from neighboring electrodes. Leave room underneath for strain relief and a removable electronics cover.

The drawing establishes placement only. Measure the actual OLED board, active display area, encoder bushing, shaft height and USB connector before sizing any cutout. If using an HW-040 encoder board, measure its PCB outline and mounting holes separately from the shaft opening. Verify the pin labels on the actual module.

## Prototype wiring

Assumes an ESP32-S3 development board with native USB exposed, an MPR121 breakout, a 3.3 V-compatible 128×64 SSD1306 I²C OLED at `0x3C` or `0x3D`, and an optional passive push encoder such as an HW-040. Confirm that the development board exposes the GPIOs below and their board markings match the GPIO numbers. The I²C pins match the HappyJarz OLED wiring. Connect with USB unplugged.

| Part | Pin | ESP32-S3 connection |
| --- | --- | --- |
| MPR121 and OLED | SDA | GPIO 8 |
| MPR121 and OLED | SCL | GPIO 6 |
| MPR121 and OLED | 3.3 V-compatible supply input and GND | 3V3 and GND |
| MPR121 | ADDR | Default low, `0x5A` |
| MPR121 | E0 through E8 | Copper pads 1 through 9 in order |
| Encoder | CLK / A and DT / B | GPIO 15 and GPIO 16 |
| Encoder | SW | GPIO 17 |
| Encoder | Common / GND | GND |
| Encoder module with VCC / + | Supply for pull-ups, if present | 3V3 |

Use 3.3 V I²C pull-ups. Most breakouts already provide them. On an Adafruit MPR121 breakout, connect 3V3 to **VIN**, since **3Vo** is a regulator output. The sketch polls the touch board, so IRQ stays open. Set `UseEncoder` to `false` if you leave the knob off. If the direction is reversed, swap CLK and DT. If a full click takes two detents to register, check the module's transitions per detent and adjust `EncoderTransitions`.

## Flash the prototype

1. Install the Espressif Arduino ESP32 3.x board package and select the matching ESP32-S3 board. Install **Adafruit MPR121**, **Adafruit SSD1306**, and their dependencies through Library Manager.
2. Open [LeftField.ino](firmware/LeftField/LeftField.ino). Select **USB Mode → USB-OTG (TinyUSB)** and **USB CDC On Boot → Disabled**. The sketch creates its own CDC port alongside the HID keyboard.
3. Upload through the board's USB-to-UART port if it has one, or enter download mode manually with BOOT and RESET. This sketch disables reboot via CDC signaling. After upload, connect the PC to the board's **native USB** connector. A CP210x port alone cannot present the keyboard interface.
4. Start the unit with your hand clear of the electrodes. The OLED briefly inverts on each input and shows the saved shortcut, or `UNASSIGNED`. The mapper mirrors that feedback and reports whether the OLED and touch sensor respond on I²C. If the OLED responds but stays blank, verify that the panel uses the SSD1306 controller. If it shows `NO TOUCH`, check the MPR121 address, power and I²C lines.

## Map the controls

### Windows auto-open

Extract the Windows mapper package and run **Install Auto-Open.cmd** with Left-Field connected over native USB and running normally. If Windows does not expose the USB product name, enter the COM port that works in the mapper. Setup registers a per-user startup shortcut and starts watching for the selected USB serial interface. Plugging that board in opens or focuses the mapper in a resizable Edge window centered on the monitor containing the pointer. Re-run the installer to replace an earlier watcher. Click **Connect USB** to grant browser access and start editing. If Windows gives the device a different identity after moving it to another socket, rerun setup for that port.

Run **Disable Auto-Open.cmd** to turn off the startup watcher.

### Browser setup

From this checkout, run the mapper locally and open [http://localhost:8080](http://localhost:8080) in desktop Edge or Chrome.

```powershell
py -m http.server 8080 --bind 127.0.0.1 --directory app
```

1. Click **Connect USB** and select the controller's native USB serial port.
2. Select a pad or encoder action and enter a shortcut such as `Ctrl+Shift+S`, `Alt+Left` or `Space`. Use **Clear** to leave a control unassigned. A fresh device starts with empty shortcuts.
3. Click **Save changes**. All bindings are saved together on the ESP32-S3.
4. **Test mode** pauses keyboard output while you check which control lights up in the mapper. Once you have confirmed the touch inputs, turn off test mode or disconnect the mapper to use the saved shortcuts. In normal use the controller works as a USB keyboard with the mapper closed.

## References

- [Espressif Arduino USB device API](https://docs.espressif.com/projects/arduino-esp32/en/latest/libraries/usb.html)
- [Adafruit MPR121 breakout pinout](https://learn.adafruit.com/adafruit-mpr121-12-key-capacitive-touch-sensor-breakout-tutorial/pinouts)
- [Web Serial requirements](https://developer.mozilla.org/en-US/docs/Web/API/Web_Serial_API)
