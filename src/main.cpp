// libraries
#include <Arduino.h>
#include <Wire.h>
#include <SPI.h>
#include <MFRC522.h>
#include <SD.h>
#include <Adafruit_Sensor.h>
#include <Adafruit_BME280.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// ---------- Pin numbers ----------
#define BUTTON_B 33 // interrupt button 
#define RFID_SS 5 
#define RFID_RST 22 
#define BIT_OCCUPIED (1 << 0)
#define GREEN_LED 25 
#define RED_LED 26 
#define BLUE_LED 27
#define OLED_MOSI 11
#define OLED_CLK 13
#define OLED_DC 9
#define OLED_CS 10
#define OLED_RST 8
#define POT_PIN 34 
// ========== global variables ==========

unsigned long timeSeconds = millis() /1000; // time in seconds
String authorizedUIDs[] = {"02 43 4F 05"};     // authorized UIDs (add more UIDs as needed)
int numAuthorized = 1; // number of authorized UIDs
MFRC522 rfid(RFID_SS, RFID_RST);

uint8_t statusByte = 0;
unsigned long indicatorStart = 0;
unsigned long indicatorTime = 0;
bool indicatorON = false;
String lastUID = "";
unsigned long lastScanTime = 0;

const int chipSelect = 10;
File dataFile;

Adafruit_BME280 bme;
const int NUM_SAMPLES = 10;
float tempSamples[NUM_SAMPLES];
int sampleIndex = 0;
int sampleCount = 0;
float avgTemp = 0.0;
unsigned long lastTempTime = 0;
const unsigned long TEMP_INTERVAL = 2000; // 2 seconds
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64


Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, OLED_MOSI, OLED_CLK, OLED_DC, OLED_RST, OLED_CS);
// fan control 
const int PWM_FREQ 500; 
const int PWM_RES 8; // 8 bits duty 0-255 
// help request button 
int pressCountB = 0;  
// Callbacks 
typedef void (*Callback)(); 
Callback buttonBCallback; // help requesting interuppt



// ========== functions ==========
    // check-in = OnOccupiedRoom
    // check-out = OnFreeRoom

String getUID(){    // returns the UID of the scanned card as a string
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
status 1 |= 0x01; 

room = "hot"
status 1 |= 0x02;

room = "help"
status 1 |= 0x04; 



// care keys 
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

// ============ CHECK-OUT ============
void onFreeRoom() {
  Serial.println("ROOM IS FREE, YOU MAY ENTER");
  digitalWrite(GREEN_LED, LOW);
}

// ============ CHECK-IN ============
void onOccupiedRoom(){
  Serial.println("ROOM IS OCCUPIED, DO NOT ENTER");
  digitalWrite(GREEN_LED, HIGH);
}

void onUnknownCard() {
  Serial.println("ACCESS DENIED, UNKNOWN CARD");
  digitalWrite(RED_LED, HIGH);
  startIndicatorTimer(1000);
}

void OnTimeExpired() {
  digitalWrite(RED_LED, LOW);
  indicatorON = false;
  Serial.println("READY");
}

void onCardScanned(String uid) {    // called when a card is scanned
  if (uid == lastUID && millis() - lastScanTime <2000) {
    Serial.println("Repeat ignored");
    return;
  }

  lastUID = uid;
  lastScanTime = millis();

  Serial.print("Card UID: ");
  Serial.println(uid);

  if (isAuthorized(uid) == true) {    // check if the card is authorized
    if ((statusByte & BIT_OCCUPIED) == 0) {
      statusByte |= BIT_OCCUPIED;
      onOccupiedRoom();
    } else {
      statusByte &= ~BIT_OCCUPIED;
      onFreeRoom();
    }
  } else {
    onUnknownCard();
  }
}

void setup() {
    Serial.begin(115200);
    Serial.println("Program started");
    Wire.begin();
    Serial.println("I2C started");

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
    SPI.begin();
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

  // Help request button 
  // Button b: inputs internal resisence
  pinMode(BUTTON_B, INPUT_PULLUP); 
  
  //
  buttonBCallback = 
}



void loop() {
  // ========== RFID code ===========
  if (rfid.PICC_IsNewCardPresent() == true && rfid.PICC_ReadCardSerial() == true){
    String uid = getUID();
    onCardScanned(uid);
    rfid.PICC_HaltA();
    rfid.PCD_StopCrypto1();
  } 

  // ========== timer code ===========
  if (indicatorON == true && millis() - indicatorStart >= indicatorTime) {
    OnTimeExpired();
  }

  // ========== TEMP READING ===========
    temperature = bme.readTemperature();
    Serial.print("Temperature: ");
    Serial.print(temperature);
    Serial.println(" °C");
    delay(2000); // wait 2 seconds before next reading

  // ========== OLED Display code ===========
    display.clearDisplay();
    display.setCursor(0, 0);

  // ========== Display temperature ===========
    display.print("Temp: ");
    display.print(temperature);
    display.println(" °C");
  
  // ========== Display room status ===========
    display.println("Room Status: ");
    if (statusByte & BIT_OCCUPIED) {
      display.println("Occupied");
    } else {
      display.println("Free");
    }
    display.display();

   if (buttonBFlag == true)
   {
      buttonBflag = false;
      buttonBCAllback(); // calling handler 
   }  

  // ========== data logging code ===========
    if(onOccupiedRoom || onFreeRoom)
    {
      dataFile = SD.open("data.csv", FILE_WRITE);

      if(dataFile)
      {
        if(onOccupiedRoom)
        {
          dataFile.print("Check in at, ");
          dataFile.println(timeSeconds);
        }
        if(onFreeRoom)
        {
          dataFile.print("Checked out at, ");
          dataFile.println(timeSeconds);
        }
        dataFile.close();
      }
      else
      {
        Serial.println("Error! Could not find data.csv");
      }
    }
    //needs help requests
}
