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

/////// rfid    // Lab 9
#define RFID_SS 5                   // chip select (SDA) for RFID
#define RFID_RST 27                 // Reset pin 

////// OLED display   // Lab 6
#define SCREEN_WIDTH 128            
#define SCREEN_HEIGHT 64
#define OLED_DC 2                    // Data / command pin
#define OLED_CS 15                   // Chip Select for OLED
#define OLED_RST 4                   // Reset pin

////// LEDs  
#define GREEN_LED 25                 // ON = Room Occupied OFF = Room Free
#define RED_LED 26                   // Flashes for 1 second when Unknown Card
#define BLUE_LED 29

////// buttons 
#define BUTTON_B 32

////// POTs
#define POT_PIN 34

////// SD Card    // Lab 5
const int chipSelect = 16;                 // SD card chip select pin

// ====================== GLOBAL VARIABLES + OBJECTS ======================

///// system status byte (8-bit bitmask)    // Lab 2
// Bit 0 (0x01) = Occupied   |   Bit 1 (0x02) = Too Hot   |   Bit 2 (0x04) = Help Requested
uint8_t statusByte = 0; 
#define BIT_OCCUPIED (1 << 0)         //Bitmask for bit 0 (binary 00000001)
#define BIT_HELP (1 << 3)             //Bitmask for bit 3 (binary 00000100)

///// BME280 + Array    // Lab 6 & 11
Adafruit_BME280 bme;                  
const int NUM_SAMPLES = 10;                 // keeps last 10 readings
float tempSamples[NUM_SAMPLES];             // circular buffer array
int sampleIndex = 0;                        // current write position (0 to 9)                  
int sampleCount = 0;                        // tracks how many samples taken (up to 10)
float avgTemp = 0.0;                        // calculated average temp.
unsigned long lastTempTime = 0;             // timestamp of last reading (for millis() timer)
const unsigned long TEMP_INTERVAL = 2000;   // read every 2 seconds

///// display object    // Lab 6
// passes &SPI so the OLED uses the ESP32's hardware SPI bus shared with RFID
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &SPI, OLED_DC, OLED_RST, OLED_CS);

///// RFID + Access Control   // Lab 9 & 11
MFRC522 rfid(RFID_SS, RFID_RST);
const int maxCards = 5;
String authorizedUIDs[maxCards] = {"02 43 4F 05"};     // allowed student cards (authorized UIDs)
int numAuthorized = 1;                                 // number of allowed cards
unsigned long lastScanTime = 0;                        // prevents accidental double-taps
String lastUID = "";                                   // stores the last scanned UID to prevent double-taps

///// master card   // Lab 9 & 11
String masterUID = "4B 07 A7 05";                       // global so it persists between scans
bool masterMode = false;
unsigned long masterModeStart = 0;                      // timestamp for master mode timeout

///// RED LED / Alert Timer   // Lab 10
unsigned long indicatorStart = 0;
unsigned long indicatorTime = 0;
bool indicatorON = false;

///// SD card Wi-Fi   // Lab 7 & 5
unsigned long timeSeconds = millis() / 1000; // time in seconds since program start
File dataFile;

const char* ssid = "SmartStudyRoom";
const char* password = "IoT_PBL1";

// web server   // Lab 7
WebServer server(80);

//Json file   // Lab 11
void handleRoot()
{
  JsonDocument data;
  data["Room Status"] = (statusByte & BIT_OCCUPIED) ? "Occupied" : "Free";
  data["Average Temperature"] = avgTemp;
  //data["Fan Level"] = fanlevel;
  data["Status Byte"] = statusByte;

  String output;
  serializeJson(data, output);
  server.send(200, "application/json", output);
}

// ============================ MASTER CARD FUNCTIONS ============================
bool addCard(String newUID){    // Lab 11 & 9
  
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

// ===================== SENSOR AND DISPLAY FUNCTIONS =====================   // Lab 11 & 6 & 7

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

void updateDisplay() {    // Lab 6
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

void readTemp() {   // Lab 6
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

String getUID() {    // returns the UID of the scanned card as a string       // Lab 9 & 11
  String uid = "";                                // starts with an empty text string every time a card is read

  for (int i = 0; i < rfid.uid.size; i++) {       // loops through each byte of the UID (usually 4 bytes)
    if (rfid.uid.uidByte[i] < 0x10) {             // if hex is only 1 digit (0 to F)
      uid = uid + "0";                            // adds a "0" in front so every byte is always 2 characters ( like "05")
    }
    uid = uid + String(rfid.uid.uidByte[i], HEX); // turns byte into hex text and adds it to uid
    if (i < rfid.uid.size - 1) {                  // if this isn't the very last byte
      uid = uid + " ";                            // adds a space between bytes so it matches "02 43 4F 05"
    }
  }
  uid.toUpperCase();                              // makes all hex letters capital so it matches authirized list
  return uid;                                     // sends the finished UID string back 
}

bool isAuthorized(String uid) {                     // Lab 9 & 11
  for (int i = 0; i < numAuthorized; i++){         // checks every saved card in authorizedUIDs one by one
    if (uid == authorizedUIDs[i]) {                // if the scanned card matches slot i
      return true;                                 // stop checking immediately and say "yes, authorized"
    }
  }
  return false;                                    // only reaches here if the whole loop finished with no match 
}

void startIndicatorTimer(unsigned long duration) { // Lab 9
  indicatorStart = millis();                       // saves the exact time (in ms) when the red LED turned on
  indicatorTime = duration;                        // saves how long we want it to stay on (1000 ms = 1 second)
  indicatorON = true;                              // turns on the flag so loop() knows to watch the timer 
}

void printStatusByte() {                            // Lab 2
  Serial.print("Status byte: ");                   
  Serial.println(statusByte, BIN);                 // prints statusByte in binary (0s and 1s)
}



// ======================= EVENT HANDLERS (CALLBACKS) ======================

// ============ CHECK-OUT ============  // Lab 9
void onFreeRoom() {
  Serial.println("ROOM IS FREE, YOU MAY ENTER");          // prints status to Serial Monitor
  digitalWrite(GREEN_LED, LOW);                           // green led low when room is free
  updateDisplay();                                        // updates OLED to show "Free"

  dataFile = SD.open("/data.csv", FILE_WRITE);           // opens data.csv on the SD card to add a new line at the bottom   // Lab 5
  if (dataFile) {                                       
    dataFile.print("Checked out at, ");
    dataFile.println(millis() / 1000);
    dataFile.close();
  } else {
    Serial.println("Error! Could not open data.csv");
  }
}

// ============ CHECK-IN ============   // Lab 9
void onOccupiedRoom(){
  Serial.println("ROOM IS OCCUPIED, DO NOT ENTER");       // prints status to Serial Monitor
  digitalWrite(GREEN_LED, HIGH);                          // turns green led on when room is occupied
  updateDisplay();                                        // updates OLED to show "Occupied"

  dataFile = SD.open("/data.csv", FILE_WRITE);            // Lab 5
  if (dataFile) {
    dataFile.print("Check in at, ");
    dataFile.println(millis() / 1000);
    dataFile.close();
  } else {
    Serial.println("Error! Could not open data.csv");
  }
}

// ============ UNKNOWN CARD ============   // Lab 9
void onUnknownCard() {    // Lab 9
  Serial.println("ACCESS DENIED, UNKNOWN CARD");
  digitalWrite(RED_LED, HIGH);                            // turns on red LED to alert unknown card scan
  startIndicatorTimer(1000);                              // starts 1-second timer to turn off red LED (no delay)
  updateDisplay();
}

void OnTimeExpired() {                                    // Lab 6 & 9
  digitalWrite(RED_LED, LOW);                             // turns off red led (green stays on)
  indicatorON = false;                                    // resets the flag so loop() stops checking the timer
  Serial.println("READY");
  updateDisplay();
}

void onCardScanned(String uid) {    // Lab 9
  if (uid == lastUID && millis() - lastScanTime < 2000) { // if the same card is tapped again within 2 seconds
    Serial.println("Repeat ignored");                     // ignore it so it doesn't accidentally toggle twice
    return;                                               // exists the function early
  }

  lastUID = uid;                                          // remembers this card's UID for the next tap
  lastScanTime = millis();                                // remembers the time of this tap for the 2-second debounce

  Serial.print("Card uid: ");                             
  Serial.println(uid);

  // 1. Check Master Mode timeout   // Lab 9 & 5
  if (masterMode && millis() - masterModeStart >= 5000) {
    masterMode = false;
    Serial.println("5 seconds passed. Master mode OFF.");
  }

  // 2. Check if Master Card was scanned     // Lab 9 & 5
  if (uid == masterUID) {
    masterMode = true;
    masterModeStart = millis();
    Serial.println("Master mode ON: Scan a new card within 5 seconds!");
    return;
  }

  // 3. If in Master Mode, add the scanned card and exit      // Lab 9 & 11
  if (masterMode) { 
    if (addCard(uid)) {
      Serial.println("Card added!");
    } else {
      Serial.println("Card already exists or array is full.");
    }
    masterMode = false;
    return;
  }

  // 4. Normal access control     // Lab 9 & 2
  if (isAuthorized(uid)) {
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
}

// Fan control    // Lab 12
void FC() 
{
  int potValue = analogRead(POT_PIN); 
  int duty = map(potValue, 0, 4095, 0, 255); 
  ledcWrite(BLUE_LED, duty); // duty cycle 

  Serial.print("duty = "); Serial.print(duty); 
  Serial.print(" duty cycle ="); Serial.print(duty * 100 /255); Serial.println("%"  ); 
}

//events and help   // Lab 10 
void onButtonBPressed() 
{
  pressCountB++;
  Serial.print("Button B press (interrupt). Count =")
  Serial.println(pressCountB); 
}
// interrupt services routines (ISRs)
void IRAM_ATTR buttonB_ISR()    // Lab 10 & 9
{
  // ignored presses less than 200 ms apart 
  if (millis() - lastInterruptB > 200)
  {
    lastInterruptB = millis(); // remembers the last press
    buttonBflag = true; //rise the flag 
  } 
}

void helping()    // Lab 10 & 2
{
 if (BUTTON_B == HIGH){
 statusByte = BIT_HELP; 
 }

}

// Byte status bits 
void printBinary8(byte value)   // Lab 11 & 2
{
    for(int i = 7; i >= 0; i--)
    {
        Serial.print((value >> i) & 1);
    }
}

bool flag = true    // Lab 2

room = "occupied"
status 1 |= 0x01; 
onOccupiedRoom 1 |= 0x01; 

room = "hot"
status 1 |= 0x02;
 1 |= 0x02;

room = "help"
status 1 |= 0x04; 


// =============================== SETUP =================================

void setup() {    // Lab 6 was used to write majority of the lines in void setup
    Serial.begin(115200);                   // starts Serial M. at 115200 baud
    Serial.println("Program started");

    Wire.begin();                           // starts I2C com. on default pins (SDA=21, SCL=22)
    Serial.println("I2C started");
    // sets all 3 SPI chip select pins as outputs and pulls them HIGH so none of them talk over each other during startup
    pinMode(RFID_SS, OUTPUT);
    pinMode(OLED_CS, OUTPUT);
    pinMode(chipSelect, OUTPUT);

    digitalWrite(RFID_SS, HIGH);
    digitalWrite(OLED_CS, HIGH);
    digitalWrite(chipSelect, HIGH);

    SPI.begin();                            // starts the shared SPI bus (SCK = 18, MISO = 19, MOSI = 23) for RFID, OLED AND SD card

  // ========== check if sensor is connected ========== // Lab 6
  if (!bme.begin(0x76)) {                   // checks if BME280 is connected at I2C address 0x76
    Serial.println("BME280 Not Found");
  }

  //========== OLED Display setup ==========  // Lab 6
    display.begin(SSD1306_SWITCHCAPVCC);    // powers the OLED screen and gets it ready 
    display.clearDisplay();                 // clear display 
    display.setTextSize(1);                 // set text size
    display.setTextColor(SSD1306_WHITE);    // set text color
    display.display();                      // update display
    
  //=========== RFID code =========== // Lab 9
    rfid.PCD_Init();                        // turns on and initializes RFID
    delay(10);                              // tiny pause so RFID finishes waking up
    rfid.PCD_DumpVersionToSerial();         // prints the firmware version
    Serial.println("Tap your student library card");      

  //=========== LED code ===========
    pinMode(GREEN_LED, OUTPUT);             // sets green led pin as output
    pinMode(RED_LED, OUTPUT);               // sets red LED pin as an output
    digitalWrite(GREEN_LED, LOW);           // makes sure green led starts OFF (room free)
    digitalWrite(RED_LED, LOW);             // makes sure LED starts OFF (no alert)

  // ========== data logging code ===========  // Lab 5
    Serial.println("Looking for SD card...");

    if(SD.begin(chipSelect)) {
      Serial.println("SD card found");
    } else {
      Serial.println("File not found");
    }

  // first temp reading   // Lab 6
    readTemp();
    lastTempTime = millis();

  // ========== Wi-Fi code ===========  // Lab 7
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
  // ========== webserver =========== // Lab 7
  server.handleClient();

  // ========== RFID code =========== // Lab 9
    if (rfid.PICC_IsNewCardPresent() == true  && rfid.PICC_ReadCardSerial() == true) {      // checks if card is near the reader AND we can read its ID
      String uid = getUID();    // converts the raw card bytes into a readable string like "02 43 4F 05"
      onCardScanned(uid);       // runs our main access check (master card, allow list, LEDs, OLED, SD log)
      rfid.PICC_HaltA();        // tells card to stop talking so it doesn't spam reads while held there
      rfid.PCD_StopCrypto1();   // ends the encryption session clearly so the reader is ready for the next card
    }

  // ========== red LED timer ===========   // Lab 10
    if (indicatorON && millis() - indicatorStart >= indicatorTime) {    // if the red led alert is on AND 1 second has passed 
      OnTimeExpired();    // turns off the red led and clears the alert from the OLED
    }

  // ========== temperature and OLED timer ===========  // Lab 6
    if (millis() - lastTempTime >= TEMP_INTERVAL) {     // if 2 seconds have passed since the last temp reading
      lastTempTime = millis();                          // take a new reading, update the 10 sample avg, and refresh OLED
      readTemp();
    }
}
