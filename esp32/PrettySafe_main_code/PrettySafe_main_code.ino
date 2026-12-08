
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <TinyGPS++.h>
#include <string>

// BLE service and characteristic UUIDs
#define SERVICE_UUID        "19b10000-e8f2-537e-4f6c-d104768a1214"
#define CHARACTERISTIC_UUID "19b10001-e8f2-537e-4f6c-d104768a1214"
#define MESSAGE_UUID "19b10002-e8f2-537e-4f6c-d104768a1214"

BLECharacteristic* messageCharacteristic = nullptr;

// BLE
BLECharacteristic* switchCharacteristic = nullptr;
BLEServer* bleServer = nullptr;

volatile bool deviceConnected = false;

// Command received from Android
int pendingCommand = -1;
bool commandReceived = false;

// Protect shared command data between BLE callback and loop
portMUX_TYPE commandMux = portMUX_INITIALIZER_UNLOCKED;

// Button and LED pins
static const int buttonPin = 27;
static const int LEDPin = 32;

int buttonState = 0;
int case_state = 0;

static const unsigned long debounceTime = 35;
static const unsigned long longPressTime = 5000;
static const unsigned long tapWindow = 2000;
static const unsigned long blinkInterval = 250;

//button State
bool buttonStableState = LOW;
bool buttonLastReading = LOW;

unsigned long lastDebounceTime = 0;
unsigned long pressStartTime = 0;
unsigned long lastTapTime = 0;

//tap detection
int tapCount = 0;
bool longPressTriggered = false;

//Alert states
bool silentAlertActive = false;
bool deterrentMode = false;

//LED blinking
bool ledState = false;
unsigned long lastBlinkTime = 0;



// ------------------------------------
// BLE characteristic callbacks
// ------------------------------------

class SwitchCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* characteristic) override {
    std::string value = characteristic->getValue();

    if (value.length() > 0) {
      int receivedCommand = (uint8_t)value[0];

      portENTER_CRITICAL(&commandMux);
      pendingCommand = receivedCommand;
      commandReceived = true;
      portEXIT_CRITICAL(&commandMux);

      Serial.print("BLE command received: ");
      Serial.println(receivedCommand);
    }
  }
};

// ------------------------------------
// BLE connection callbacks
// ------------------------------------

class ServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer* server) override {
    deviceConnected = true;
    Serial.println("Android connected!");
  }

  void onDisconnect(BLEServer* server) override {
    deviceConnected = false;
    Serial.println("Android disconnected!");

    // Allow Android to find the ESP32 again
    BLEDevice::startAdvertising();
    Serial.println("BLE advertising restarted");
  }
};

// ------------------------------------
// Setup
// ------------------------------------

void setup() {
  Serial.begin(115200);
  Serial.println("PrettySafe started");

  // Pin setup
  pinMode(buttonPin, INPUT_PULLDOWN);
  pinMode(LEDPin, OUTPUT);
  digitalWrite(LEDPin, LOW);

  // Initialize BLE
  BLEDevice::init("Pretty Safe");

  bleServer = BLEDevice::createServer();
  bleServer->setCallbacks(new ServerCallbacks());
  BLEService* ledService = bleServer->createService(SERVICE_UUID);

  // Characteristic 1: Android -> ESP32
  switchCharacteristic = ledService->createCharacteristic(
      CHARACTERISTIC_UUID,
      BLECharacteristic::PROPERTY_READ |
      BLECharacteristic::PROPERTY_WRITE
  );

  switchCharacteristic->setCallbacks(new SwitchCallbacks());
  switchCharacteristic->setValue("0");

  // Characteristic 2: ESP32 -> Android
  messageCharacteristic = ledService->createCharacteristic(
      MESSAGE_UUID,
      BLECharacteristic::PROPERTY_READ |
      BLECharacteristic::PROPERTY_NOTIFY
  );

  messageCharacteristic->setValue("0");

  // Start service AFTER creating both characteristics
  ledService->start();

  // Start advertising AFTER starting service
  BLEAdvertising* advertising = BLEDevice::getAdvertising();

  advertising->addServiceUUID(SERVICE_UUID);
  advertising->setScanResponse(true);
  advertising->start();

 

  Serial.println("BLE initialized");
  Serial.println("Device name: Pretty Safe");
  Serial.println("Waiting for Android connection...");

  Serial.println();
}

// ------------------------------------
// Main loop
// ------------------------------------
int button_pressed = 0;
//debugging
int message_deb_sent = 0;

void loop() {
  // Detect button patterns
  updateButton();

  // Update LED
  updateDeterrentMode();

  // ------------------------------------
  // Check BLE commands
  // ------------------------------------

  int receivedCommand = -1;
  bool newCommand = false;

  portENTER_CRITICAL(&commandMux);

  if (commandReceived) {
    receivedCommand = pendingCommand;
    commandReceived = false;
    newCommand = true;
  }

  portEXIT_CRITICAL(&commandMux);

  // Process command outside the BLE callback
  
  if (newCommand) {
    switch (receivedCommand) {
      case 0:
        digitalWrite(LEDPin, LOW);
        Serial.println("LED OFF");
        break;

      case 1:
        digitalWrite(LEDPin, HIGH);
        Serial.println("LED ON");
        break;

      case 2:
        deterrentMode = !deterrentMode;
        Serial.print("Deterrent mode: ");
        Serial.println(deterrentMode ? "ON" : "OFF");
        // Reset timers when activating
        lastBlinkTime = millis();
        break;

      case 3:
        // Cancel everything
        silentAlertActive = false;
        deterrentMode = false;
        tapCount = 0;
        digitalWrite(LEDPin, LOW);
        Serial.println("Alert cancelled");
        // Message 5 = Alert cancelled
        send_message(5);
        break;
      default:
        Serial.println("Unknown BLE command");
        break;
    }
  }
} 


void activateSilentAlert() {
  // Prevent duplicate activation
  if (silentAlertActive) {
    return;
  }
  silentAlertActive = true;
  Serial.println("SILENT ALERT ACTIVATED!");
  // Message 4 = Silent alert
  send_message(4);
}


// ------------------------------------
// Existing button functions
// ------------------------------------
int evaluation_ongoing = 0;
int started = 0;
int presses = 0;
long starting_time = 0;
long lastPresstime = 0;

static long timepassed(long current_time) {

  if ((button_pressed == 1 ) && (started == 0)) {
    starting_time = millis();
    lastPresstime = millis();

    started = 1;
    presses++;
    Serial.print("presses:");
    Serial.println(presses);
    Serial.println("started counting time");

  } else if  ((button_pressed == 0) && (started == 1)){
    started = 0;
    evaluation_ongoing = 1;
    Serial.println("finished counting time");
    return current_time - starting_time;

  }

  return millis();
}

long passed_time = 0;


void updateButton() {
  unsigned long currentTime = millis();

  // Read physical button
  bool reading = digitalRead(buttonPin);

  // Debouncing
  if(reading != buttonLastReading) {
    lastDebounceTime = currentTime;
    }

  if ((currentTime - lastDebounceTime) >= debounceTime) {
    // Button state changed
    if (reading != buttonStableState) {
      buttonStableState = reading;

      // Button pressed
      if (buttonStableState == HIGH) {
        pressStartTime = currentTime;
        longPressTriggered = false;
        Serial.println("Button pressed");
      } else {
        unsigned long pressDuration = currentTime - pressStartTime;

        Serial.println("Button released");

        // Only count short presses
        if (!longPressTriggered && pressDuration < longPressTime)
            // Reset tap sequence if too much time passed
            if (currentTime - lastTapTime > tapWindow) {
              tapCount = 0;
              tapCount++;
              lastTapTime = currentTime;
              Serial.print("Tap count: ");
              Serial.println(tapCount);
              // Five quick presses
              if (tapCount >= 5) {
                activateSilentAlert();
                tapCount = 0;
              }
          }
        }
      }
    }

    buttonLastReading = reading;

    // Long press detection
    if (buttonStableState == HIGH && !longPressTriggered) {
        if (currentTime - pressStartTime >= longPressTime) {
            longPressTriggered = true;
            Serial.println("5-second long press detected");
            activateSilentAlert();
            // Prevent the same press from counting as a tap
            tapCount = 0;
        }
    }

    // Expire incomplete tap sequences
    if (tapCount > 0 && currentTime - lastTapTime > tapWindow) {
      tapCount = 0;
    }
}


void updateDeterrentMode() {
  unsigned long currentTime = millis();
  // Deterrent mode disabled
  if (!deterrentMode) {
    digitalWrite(LEDPin, LOW);

    ledState = false;
    return;
  }

    // LED flashing
  if (currentTime - lastBlinkTime >= blinkInterval) {
    lastBlinkTime = currentTime;

    ledState = !ledState;
    digitalWrite(LEDPin, ledState);
  }
}



static void send_message(int value) {
  if (!deviceConnected) {
    Serial.println("No BLE client connected");

    return;
  }

  messageCharacteristic->setValue(
    std::to_string(value)
  );

  messageCharacteristic->notify();

  Serial.print("BLE message sent: ");
  Serial.println(value);
}


static void LED_state(int state) {
  switch (state) {
    case 1:
      digitalWrite(LEDPin, LOW);
      break;
 
    case 2:
      // LED blinking logic can be added later.
      break;
  }
}
