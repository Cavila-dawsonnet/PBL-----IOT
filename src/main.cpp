// ==================================================================================
// PBL --- IoT: Smart Study Room Station - Access, Comfort and Data
// ==================================================================================

// ========================= LIBRARIES =========================
#include <Arduino.h>
#include <Wire.h>                  // I2C communication
#include <SPI.h>                   // shared SPI bus ( RFID, OLED, SD card)
#include <MFRC522.h>               // MFRC522 RFID reader
#include <SD.h>                    // Micro SD card logging
#include <Adafruit_Sensor.h>       // Unified sensor driver
#include <Adafruit_BME280.h>       // BME280 temp. sensor
#include <Adafruit_GFX.h>          // OLED graphics library
#include <Adafruit_SSD1306.h>      // OLED display driver
#include <WiFi.h>                  // ESP32 Wi-Fi Access Point 
#include <WebServer.h>             // ESP32 Web Server 
#include <ArduinoJson.h>

// ================== HARDWARE PIN DEFINITIONS ==================

/////// rfid
#define RFID_SS 5                   // chip select (SDA) for RFID
#define RFID_RST 27                 // Reset pin 

////// OLED display
#define SCREEN_WIDTH 128            
#define SCREEN_HEIGHT 64
#define OLED_DC 2                    // Data / command pin
#define OLED_CS 15                   // Chip Select for OLED
#define OLED_RST 4                   // Reset pin 
////// buttons 
#define BUTTON_B 32
////// POTs
#define POT_PIN 34 // pot
////// LEDs
#define GREEN_LED 25                 // ON = Room Occupied OFF = Room Free
#define RED_LED 26                   // Flashes for 1 second when Unknown Card
#define BLUE_LED 27 
////// SD Card 
const int chipSelect = 16;                 // SD card chip select pin

// ====================== GLOBAL VARIABLES + OBJECTS ======================

///// system status byte (8-bit bitmask)
// Bit 0 (0x01) = Occupied   |   Bit 1 (0x02) = Too Hot   |   Bit 2 (0x04) = Help Requested
uint8_t statusByte = 0; 
#define BIT_OCCUPIED (1 << 0)         //Bitmask for bit 0 (binary 00000001)

///// BME280 + Array
Adafruit_BME280 bme;                  
const int NUM_SAMPLES = 10;                 // keeps last 10 readings
float tempSamples[NUM_SAMPLES];             // circular buffer array
int sampleIndex = 0;                        // current write position (0 to 9)                  
int sampleCount = 0;                        // tracks how many samples taken (up to 10)
float avgTemp = 0.0;                        // calculated average temp.
unsigned long lastTempTime = 0;             // timestamp of last reading (for millis() timer)
const unsigned long TEMP_INTERVAL = 2000;   // read every 2 seconds

///// display object 
// passes &SPI so the OLED uses the ESP32's hardware SPI bus shared with RFID
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &SPI, OLED_DC, OLED_RST, OLED_CS);

///// RFID + Access Control
MFRC522 rfid(RFID_SS, RFID_RST);
const int maxCards = 5;
String authorizedUIDs[maxCards] = {"02 43 4F 05"};     // allowed student cards (authorized UIDs)
int numAuthorized = 1;                                 // number of allowed cards
unsigned long lastScanTime = 0;                        // prevents accidental double-taps
String lastUID = "";                                   // stores the last scanned UID to prevent double-taps

///// master card 
String masterUID = "";                                 // global so it persists between scans
bool masterMode = false;
unsigned long masterModeStart = 0;                      // timestamp for master mode timeout

///// RED LED / Alert Timer
unsigned long indicatorStart = 0;
unsigned long indicatorTime = 0;
bool indicatorON = false;

///// SD card Wi-Fi 
unsigned long timeSeconds = millis() / 1000; // time in seconds since program start
File dataFile;

const char* ssid = "SmartStudyRoom";
const char* password = "IoT_PBL1";

// web server
WebServer server(80);

//Json file
void handleRoot()
{
  JsonDocument data;
  data["Room Status"] = (statusByte & BIT_OCCUPIED) ? "Occupied" : "Free";
  data["Average Temperature"] = avgTemp;
  //data["Fan Level"] = 
  data["Status Byte"] = statusByte;

  String output;
  serializeJson(data, output);
  server.send(200, "application/json", output);
}

// ============================ MASTER CARD FUNCTIONS ============================
bool addCard(String newUID){
  
  if (numAuthorized>= maxCards) {   //checks if add can be added
    return false;
  }
  
  for(int i = 0; i  < numAuthorized; i++) {   //checks to see if the card already exists
    
    if(authorizedUIDs[i] == newUID) {
      return false;
    }
  }

  authorizedUIDs[numAuthorized] = newUID;
  numAuthorized++;
  return true;
}

// ===================== SENSOR AND DISPLAY FUNCTIONS =====================

float getAverage() {
  if(sampleCount == 0) {
    return 0.0;
  } // checks there's at least one sample, to avoid *sum / 0*.

  float sum = 0.0;    // sum starting at 0.0 every time getAverage is called.

  for (int i = 0; i < sampleCount; i++) {   // i starts at 0 and counts up by 1 each pass (i++)
      sum = sum + tempSamples[i];   // adds each saved temperature sample to the running total (up to 10 samples)
    } 
    return sum / sampleCount;   // once the loop finishes, it divides the total sum by sampleCount to get the average.
}

void updateDisplay() {
  display.clearDisplay();   // wipes screen memeory so new test doesn't write over old text
  display.setCursor(0, 0);    // puts typiong cursor back at the top-left of screen 

  // DISPLAY ROOM STATUS
  display.println("Room Status: ");
  if (statusByte & BIT_OCCUPIED) {    // checks if bit 0 of statusByte is 1 (occupied) using bitwise AND (&)
    display.println("Occupied");      // if bit 0 is 1, displays "Occupied"
  } else {
    display.println("Free");          // if bit 0 is 0, display "Free"
  }

  // show alert if unknown card is scanned
  if (indicatorON) {                            // only true during the 1-second timer after an unknown card is tapped
    display.println("ALERT: Access Denied");    // warning on screen
    display.println("UNKNOWN CARD!!!!");
  }

  // DISPLAY AVERAGE TEMP
  display.println();
  display.print("Avg Temp: ");
  display.print(avgTemp, 1);    // prints avg temp with 1 decimal place
  display.println(" C");

  display.display();    // pushes everything we just wrote to the actual OLED screen
}

void readTemp() {
  float currentTemp = bme.readTemperature();        // asks sensor for current temp

  // store readings in array
  tempSamples[sampleIndex] = currentTemp;           // saves this new temp into current slot of array
  sampleIndex = (sampleIndex + 1) % NUM_SAMPLES;    // moves to next slot, once at 10, % brings back to 0 to overwrite the oldest reading
  if (sampleCount < NUM_SAMPLES) {                  // if 10 reading aren't collected yet...
    sampleCount++;                                  // it adds 1 more sampleCount (stops at 10 once the array is full)
  }

  avgTemp = getAverage();                           // recalculates avg with updated array

  Serial.print("Temperature: ");
  Serial.print(currentTemp);
  Serial.print(" C | Avg (");
  Serial.print(sampleCount);                        // shows how many samples are currently in the average (1 to 10)
  Serial.print("): ");
  Serial.print(avgTemp, 1);
  Serial.println(" C");

  updateDisplay();                                   // refreshes OLED so the new average is displayed.
}

// ====================== RFID AND LED FUNCTIONS ===========================

String getUID() {    // returns the UID of the scanned card as a string
  String uid = "";

  for (int i = 0; i < rfid.uid.size; i++) {
    if (rfid.uid.uidByte[i] < 0x10) {
      uid = uid + "0";
    }
    uid = uid + String(rfid.uid.uidByte[i], HEX);
    if (i < rfid.uid.size - 1) {
      uid = uid + " ";
    }
  }
  uid.toUpperCase();
  return uid;
}

bool isAuthorized(String uid) {
  for (int i = 0; i < numAuthorized; i++){
    if (uid == authorizedUIDs[i]) {
      return true;
    }
  }
  return false;
}

void startIndicatorTimer(unsigned long duration) {
  indicatorStart = millis();
  indicatorTime = duration;
  indicatorON = true;
}

void printStatusByte() {
  Serial.print("Status byte: ");
  Serial.println(statusByte, BIN);
}



// ======================= EVENT HANDLERS (CALLBACKS) ======================

// ============ CHECK-OUT ============
void onFreeRoom() {
  Serial.println("ROOM IS FREE, YOU MAY ENTER");
  digitalWrite(GREEN_LED, LOW);
  updateDisplay();

  dataFile = SD.open("/data.csv", FILE_APPEND);
  if (dataFile) {
    dataFile.print("Checked out at, ");
    dataFile.println(millis() / 1000);
    dataFile.close();
  } else {
    Serial.println("Error! Could not open data.csv");
  }
}

// ============ CHECK-IN ============
void onOccupiedRoom(){
  Serial.println("ROOM IS OCCUPIED, DO NOT ENTER");
  digitalWrite(GREEN_LED, HIGH);
  updateDisplay();

  dataFile = SD.open("/data.csv", FILE_APPEND);
  if (dataFile) {
    dataFile.print("Check in at, ");
    dataFile.println(millis() / 1000);
    dataFile.close();
  } else {
    Serial.println("Error! Could not open data.csv");
  }
}

// ============ UNKNOWN CARD ============
void onUnknownCard() {
  Serial.println("ACCESS DENIED, UNKNOWN CARD");
  digitalWrite(RED_LED, HIGH);
  startIndicatorTimer(1000);
  updateDisplay();
}

void OnTimeExpired() {
  digitalWrite(RED_LED, LOW);
  indicatorON = false;
  Serial.println("READY");
  updateDisplay();
}

void onCardScanned(String uid) {    // called when a card is scanned
  if (uid == lastUID && millis() - lastScanTime < 2000) {
    Serial.println("Repeat ignored");
    return;
  }

  lastUID = uid;
  lastScanTime = millis();

  Serial.print("Card uid: ");
  Serial.println(uid);

    if (isAuthorized(uid) == true) {    // check if the card is authorized
    if ((statusByte & BIT_OCCUPIED) == 0) {
      statusByte |= BIT_OCCUPIED;
      onOccupiedRoom();
    } else {
      statusByte &= ~BIT_OCCUPIED;
      onFreeRoom();
    }
    printStatusByte();
  } else {
    onUnknownCard();
  }

  //--Master card code--

  if (masterMode && millis() - masterModeStart >= 5000){
    masterMode = false;
    Serial.println("5 seconds passed. Master mode OFF.");
  }

  if (uid == masterUID){
    masterMode = true;
    masterModeStart = millis();
    Serial.println("Master mode ON: Scan a new card within 5 seconds!");
    return;
  }

  if (masterMode) {   //adding a card
      if (addCard(uid)) {
      Serial.println("Card added!");
    } else {
      Serial.println("Card already exists or array is full.");
    }
    masterMode = false;
    return;
  }
}

// Temp 
// Fan control 
void FC() 
{
  int potValue = analogRead(POT_PIN); 
  int duty = map(potValue, 0, 4095, 0, 255); 
  ledcWrite(BLUE_LED, duty); // duty cycle 
  
  Serial.print("duty = "); Serial.print(duty); 
  Serial.print(" duty cycle ="); Serial.print(duty * 100 /255); Serial.println("%"  ); 
}

//events and help
void onButtonBPressed() 
{
  pressCountB++;
  Serial.print("Button B press (interrupt). Count =")
  Serial.println(pressCountB); 
}
// interrupt services routines (ISRs)
void IRAM_ATTR buttonB_ISR()
{
  // ignored presses less than 200 ms apart 
  if (millis() - lastInterruptB > 200)
  {
    lastInterruptB = millis(); // remembers the last press
    buttonBflag = true; //rise the flag 
  } 
}

// Byte status bits 
void printBinary8(byte value)
{
    for(int i = 7; i >= 0; i--)
    {
        Serial.print((value >> i) & 1);
    }
}

bool flag = true  

room = "occupied"
onOccupiedRoom 1 |= 0x01; 

room = "hot"
 1 |= 0x02;

room = "help"
status 1 |= 0x04; 




// =============================== SETUP =================================

void setup() {
    Serial.begin(115200);
    Serial.println("Program started");

    Wire.begin();
    Serial.println("I2C started");
    SPI.begin();

  // ========== check if sensor is connected ==========
    if (bme.begin(0x76))  {
      Serial.println("BME280 Found at 0x76");
    } else if (bme.begin(0x77)) {
      Serial.println("BME280 Found at 0x77");
    } else {
      Serial.println("BME280 Not Found");
    }

  //========== OLED Display setup ==========
    display.begin(SSD1306_SWITCHCAPVCC);
    display.clearDisplay(); // CLEAR DISPLAY
    display.setTextSize(1); // SET TEXT SIZE
    display.setTextColor(SSD1306_WHITE);  // SET TEXT COLOR
    display.display();  // UPDATE DISPLAY
    
  //=========== RFID code ===========
    rfid.PCD_Init();
    delay(10);
    rfid.PCD_DumpVersionToSerial();     // prints the firmware version
    Serial.println("Tap your student library card");

  //=========== LED code ===========
    pinMode(GREEN_LED, OUTPUT);
    pinMode(RED_LED, OUTPUT);
    digitalWrite(GREEN_LED, LOW);
    digitalWrite(RED_LED, LOW);

  // ========== data logging code ===========
    Serial.println("Looking for SD card...");

    if(SD.begin(chipSelect)) {
      Serial.println("SD card found");
    } else {
      Serial.println("File not found");
    }

  // first temp reading
  readTemp();
  lastTempTime = millis();


  WiFi.softAP(ssid, password);
  Serial.print("AP IP address: ");
  Serial.println(WiFi.softAPIP());

  server.on("/", handleRoot);
  server.on("/data", handleRoot);

  server.begin();
  Serial.println("Web server started");
}


// =============== MAIN LOOP (event-driven, no delay****) =================

void loop() {
  //webserver
  server.handleClient();

  // ========== RFID code ===========
    if (rfid.PICC_IsNewCardPresent() == true  && rfid.PICC_ReadCardSerial() == true) {
      String uid = getUID();
      onCardScanned(uid);
      rfid.PICC_HaltA();
      rfid.PCD_StopCrypto1();
    }

  // ========== red LED timer ===========
    if (indicatorON && millis() - indicatorStart >= indicatorTime) {
      OnTimeExpired();
    }

  // ========== temperature and OLED timer ===========
    if (millis() - lastTempTime >= TEMP_INTERVAL) {
      lastTempTime = millis();
      readTemp();
    }
}
