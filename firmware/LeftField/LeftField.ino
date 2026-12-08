// Left-Field | ESP32-S3 USB shortcut controller
// Nine MPR121 electrodes, an I2C OLED, and an optional rotary encoder.
// USB-OTG provides a keyboard interface and a serial configuration port.

#include <Arduino.h>
#include <Wire.h>
#include <Preferences.h>
#include <Adafruit_MPR121.h>
#include <Adafruit_SSD1306.h>
#include <USB.h>
#include <USBCDC.h>
#include <USBHIDKeyboard.h>

constexpr uint8_t PadCount = 9;
constexpr uint8_t ControlCount = 12;
constexpr uint8_t Clockwise = 9;
constexpr uint8_t Counterclockwise = 10;
constexpr uint8_t KnobPress = 11;
constexpr int SdaPin = 8;
constexpr int SclPin = 6;  // Matches the HappyJarz OLED wiring.
constexpr int EncoderA = 15;
constexpr int EncoderB = 16;
constexpr int EncoderSwitch = 17;
constexpr bool UseEncoder = true;
constexpr int EncoderTransitions = 4;  // Check the actual encoder's detent spacing.

struct Shortcut {
  uint8_t modifiers;
  uint8_t key;
};

USBCDC configPort;
USBHIDKeyboard keyboard;
Preferences storage;
Adafruit_MPR121 touch;
Adafruit_SSD1306 display(128, 64, &Wire, -1, 400000, 400000);

Shortcut shortcuts[ControlCount] = {};
bool storageReady;
bool touchReady;
uint8_t displayAddress;
bool muted;
bool displayDirty = true;
bool flashRequested;
bool displayInverted;
uint32_t flashStarted;
uint32_t encoderMoved;
int lastControl = -1;

void activate(uint8_t control) {
  lastControl = control;
  displayDirty = true;
  flashRequested = true;
  const Shortcut &shortcut = shortcuts[control];
  if (configPort) {
    configPort.printf("INPUT %u\nCHORD %u %02X%02X\n",
                      unsigned(control + 1), unsigned(control + 1),
                      unsigned(shortcut.modifiers), unsigned(shortcut.key));
  }
  if (muted || !shortcut.key) return;

  // Send the chord as a single report, then release all its keys together.
  KeyReport report = {};
  report.modifiers = shortcut.modifiers;
  report.keys[0] = shortcut.key;
  keyboard.sendReport(&report);
  delay(12);
  keyboard.releaseAll();
}

bool validShortcut(const Shortcut &shortcut) {
  return shortcut.modifiers <= 0x0F &&
    ((shortcut.key == 0 && shortcut.modifiers == 0) ||
      (shortcut.key >= 0x04 && shortcut.key <= 0x65));
}

int hexDigit(char digit) {
  if (digit >= '0' && digit <= '9') return digit - '0';
  if (digit >= 'A' && digit <= 'F') return digit - 'A' + 10;
  return -1;
}

bool decodeMap(const char *encoded, Shortcut *incoming) {
  if (strlen(encoded) != ControlCount * 4) return false;
  for (uint8_t i = 0; i < ControlCount; ++i) {
    uint8_t fields[2] = {};
    for (uint8_t j = 0; j < 2; ++j) {
      const int high = hexDigit(*encoded++);
      const int low = hexDigit(*encoded++);
      if (high < 0 || low < 0) return false;
      fields[j] = (high << 4) | low;
    }
    incoming[i] = {fields[0], fields[1]};
    if (!validShortcut(incoming[i])) return false;
  }
  return true;
}

void sendMap(const char *response) {
  char encoded[ControlCount * 4 + 1];
  for (uint8_t i = 0; i < ControlCount; ++i) {
    snprintf(encoded + i * 4, 5, "%02X%02X",
             unsigned(shortcuts[i].modifiers), unsigned(shortcuts[i].key));
  }
  configPort.printf("%s %s\n", response, encoded);
}

void setMuted(bool value) {
  if (muted == value) return;
  muted = value;
  displayDirty = true;
}

void handleCommand(const char *command) {
  if (strcmp(command, "HELLO") == 0) {
    configPort.println("LEFTFIELD 1");
    configPort.printf("HW %02X %u\n", unsigned(displayAddress), unsigned(touchReady));
  } else if (strcmp(command, "GET") == 0) {
    sendMap("MAP");
  } else if (strcmp(command, "TEST") == 0) {
    setMuted(true);
    configPort.println("MODE TEST");
  } else if (strcmp(command, "RUN") == 0) {
    setMuted(false);
    configPort.println("MODE RUN");
  } else if (strncmp(command, "SET ", 4) == 0) {
    Shortcut incoming[ControlCount];
    if (!decodeMap(command + 4, incoming)) {
      configPort.println("ERR Invalid map");
      return;
    }
    if (!storageReady || (memcmp(incoming, shortcuts, sizeof shortcuts) != 0 &&
        storage.putBytes("map", incoming, sizeof incoming) != sizeof incoming)) {
      configPort.println("ERR Could not save map");
      return;
    }
    memcpy(shortcuts, incoming, sizeof shortcuts);
    displayDirty = true;
    sendMap("SAVED");
  }
}

void pollConfig() {
  static char line[64];
  static size_t length = 0;
  static bool overflow = false;
  if (!configPort) {
    setMuted(false);
    length = 0;
    overflow = false;
    return;
  }
  // Limit work here so a busy serial connection cannot starve the sensors.
  for (int bytes = 0; bytes < 128 && configPort.available(); ++bytes) {
    const int next = configPort.read();
    if (next == '\n') {
      line[length] = '\0';
      if (!overflow && length) handleCommand(line);
      length = 0;
      overflow = false;
    } else if (next == '\r') {
      continue;
    } else if (next < 32 || next > 126 || length == sizeof line - 1) {
      overflow = true;
    } else if (!overflow) {
      line[length++] = next;
    }
  }
}

uint8_t encoderPhase() {
  return (digitalRead(EncoderA) << 1) | digitalRead(EncoderB);
}

void pollEncoder() {
  static constexpr int8_t steps[] = {
    0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0
  };
  static uint8_t phase = encoderPhase();
  static int position = 0;
  const uint8_t next = encoderPhase();
  if (phase != next) {
    encoderMoved = millis();
    if ((phase ^ next) == 3) position = 0;
    else position += steps[(phase << 2) | next];
    phase = next;
    if (position >= EncoderTransitions || position <= -EncoderTransitions) {
      activate(position > 0 ? Clockwise : Counterclockwise);
      position = 0;
    }
  }

  static bool reading = digitalRead(EncoderSwitch);
  static bool stable = reading;
  static uint32_t changed = millis();
  const bool sample = digitalRead(EncoderSwitch);
  if (reading != sample) {
    changed = millis();
    reading = sample;
  }
  if (stable != reading && millis() - changed >= 25) {
    stable = reading;
    if (stable == LOW) activate(KnobPress);
  }
}

void pollPads() {
  static uint32_t lastScan = 0;
  if (!touchReady || millis() - lastScan < 8) return;
  lastScan = millis();
  static uint16_t previous = touch.touched();
  const uint16_t current = touch.touched();
  const uint16_t pressed = current & ~previous;
  previous = current;
  for (uint8_t i = 0; i < PadCount; ++i) {
    if (pressed & (1 << i)) activate(i);
  }
}

void printKeyName(uint8_t key) {
  if (key >= 4 && key <= 29) {
    display.write('A' + key - 4);
  } else if (key >= 30 && key <= 39) {
    display.write(key == 39 ? '0' : '1' + key - 30);
  } else if (key >= 58 && key <= 69) {
    display.printf("F%u", unsigned(key - 57));
  } else {
    // USB keyboard usages 40–57 and 70–83, matching the mapper's key labels.
    static const char *const mainKeys[] = {
      "Enter", "Esc", "Backspace", "Tab", "Space", "Minus", "Equals",
      "LeftBracket", "RightBracket", "Backslash", nullptr, "Semicolon",
      "Quote", "Grave", "Comma", "Period", "Slash", "CapsLock"
    };
    static const char *const navKeys[] = {
      "PrintScreen", "ScrollLock", "Pause", "Insert", "Home", "PageUp",
      "Delete", "End", "PageDown", "Right", "Left", "Down", "Up", "NumLock"
    };
    const char *name = nullptr;
    if (key >= 40 && key <= 57) name = mainKeys[key - 40];
    else if (key >= 70 && key <= 83) name = navKeys[key - 70];
    else if (key == 101) name = "Menu";
    if (name) {
      if (strlen(name) > 10) display.setTextSize(1);
      display.print(name);
    } else {
      display.printf("Key %02X", unsigned(key));
    }
  }
}

void drawShortcut() {
  const Shortcut &shortcut = shortcuts[lastControl];
  display.setTextSize(1);
  display.setCursor(0, 15);
  if (lastControl < PadCount) display.printf("PAD %d", lastControl + 1);
  else if (lastControl == Clockwise) display.print("KNOB CW");
  else if (lastControl == Counterclockwise) display.print("KNOB CCW");
  else display.print("KNOB PRESS");

  if (shortcut.modifiers) {
    static const char *const labels[] = {"Ctrl", "Shift", "Alt", "Win"};
    display.setCursor(0, 29);
    for (uint8_t i = 0; i < 4; ++i) {
      if (shortcut.modifiers & (1 << i)) {
        if (display.getCursorX()) display.print('+');
        display.print(labels[i]);
      }
    }
    display.print('+');
  }
  display.setCursor(0, 43);
  display.setTextSize(2);
  if (shortcut.key) printKeyName(shortcut.key);
  else display.print("UNASSIGNED");
}

void refreshDisplay() {
  if (!displayAddress) return;
  const uint32_t now = millis();
  if (displayInverted && now - flashStarted >= 125) {
    display.invertDisplay(false);
    displayInverted = false;
  }
  static uint32_t lastRefresh = 0;
  if (!displayDirty || now - lastRefresh < 45 ||
      (UseEncoder && now - encoderMoved < 45)) return;
  lastRefresh = now;
  displayDirty = false;
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print(muted ? "LEFT-FIELD   TEST" : "LEFT-FIELD   KEYS");
  if (lastControl < 0) {
    display.setCursor(0, 23);
    display.setTextSize(2);
    display.print(touchReady ? "READY" : "NO TOUCH");
    if (!touchReady) {
      display.setCursor(0, 49);
      display.setTextSize(1);
      display.print("Check MPR121 wiring");
    }
  } else {
    drawShortcut();
  }
  display.display();
  if (flashRequested) {
    flashRequested = false;
    if (!displayInverted) display.invertDisplay(true);
    displayInverted = true;
    flashStarted = millis();
  }
}

void beginDisplay() {
  // Probe first because begin() can succeed even when no display ACKs on I2C.
  const uint8_t addresses[] = {0x3C, 0x3D};
  for (uint8_t address : addresses) {
    Wire.beginTransmission(address);
    if (Wire.endTransmission() == 0 &&
        display.begin(SSD1306_SWITCHCAPVCC, address, false, false)) {
      displayAddress = address;
      return;
    }
  }
}

void setup() {
  storageReady = storage.begin("left-field", false);
  if (storageReady &&
      storage.getBytesLength("map") == sizeof shortcuts &&
      storage.getBytes("map", shortcuts, sizeof shortcuts) == sizeof shortcuts) {
    for (const Shortcut &shortcut : shortcuts) {
      if (!validShortcut(shortcut)) {
        memset(shortcuts, 0, sizeof shortcuts);
        break;
      }
    }
  }
  if (UseEncoder) {
    pinMode(EncoderA, INPUT_PULLUP);
    pinMode(EncoderB, INPUT_PULLUP);
    pinMode(EncoderSwitch, INPUT_PULLUP);
  }
  Wire.begin(SdaPin, SclPin, 400000);
  touchReady = touch.begin(0x5A, &Wire);
  beginDisplay();

  USB.productName("Left-Field");
  keyboard.begin();
  configPort.begin(115200);
  configPort.enableReboot(false);
  configPort.setTxTimeoutMs(25);
  USB.begin();
}

void loop() {
  pollConfig();
  if (UseEncoder) pollEncoder();
  pollPads();
  refreshDisplay();
  delay(1);
}
