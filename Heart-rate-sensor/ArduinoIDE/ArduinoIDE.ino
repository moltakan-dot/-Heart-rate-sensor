#include <Wire.h>
#include "MAX30105.h"
#include "heartRate.h"
#include <LiquidCrystal_I2C.h>
#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClientSecureBearSSL.h>

// ================= ตั้งค่า Wi-Fi และ Google Sheets =================
const char* ssid = "Kob";             // รองรับเฉพาะ Wi-Fi คลื่น 2.4GHz
const char* password = "12345678";
String webAppUrl = "https://script.google.com/macros/s/AKfycbyUxypHIpBPMn9VL32-Yoemv824TIi0S2umFbslqKHgMN-QV4ilEJtysMFiS7MYbGM9/exec";
// =================================================================

// กำหนด Address ของจอ LCD I2C (ปกติคือ 0x27 หากตัวอักษรไม่ขึ้นให้เปลี่ยนเป็น 0x3F)
LiquidCrystal_I2C lcd(0x27, 16, 2);
MAX30105 particleSensor;

// ตั้งค่าเวลา
const unsigned long STABILIZE_TIME = 2000;  // รอสัญญาณนิ่ง 2 วินาทีก่อนเริ่มนับ
const unsigned long MEASURE_TIME   = 60000; // วัดอัตราการเต้นของหัวใจ 1 นาที (60,000 ms)

// ตัวแปรจัดการสถานะ
enum State { IDLE, STABILIZING, MEASURING, FINISHED };
State currentState = IDLE;

unsigned long stateStartTime = 0;
unsigned long lastDisplayTime = 0;
unsigned long noFingerTime = 0;
unsigned long lastBeatTime = 0;

int beatCount = 0;

// ฟังก์ชันแปลงข้อความให้ปลอดภัยสำหรับส่งผ่าน URL
String urlEncode(String str) {
  String encoded = "";
  char c;
  char code0;
  char code1;
  for (unsigned int i = 0; i < str.length(); i++) {
    c = str.charAt(i);
    if (c == ' ') {
      encoded += "%20";
    } else if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      encoded += c;
    } else {
      code1 = (c & 0xf) + '0';
      if ((c & 0xf) > 9) code1 = (c & 0xf) - 10 + 'A';
      c = (c >> 4) & 0xf;
      code0 = c + '0';
      if (c > 9) code0 = c - 10 + 'A';
      encoded += '%';
      encoded += code0;
      encoded += code1;
    }
  }
  return encoded;
}

// ฟังก์ชันส่งข้อมูลเข้า Google Sheets
bool sendToGoogleSheet(int bpm, String statusText) {
  // หาก Wi-Fi หลุดระหว่างวัด ให้ลองเชื่อมต่อใหม่อัตโนมัติ 5 วินาที
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.reconnect();
    int retry = 0;
    while (WiFi.status() != WL_CONNECTED && retry < 10) {
      delay(500);
      retry++;
    }
  }

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi Disconnected! Cannot upload.");
    return false;
  }

  std::unique_ptr<BearSSL::WiFiClientSecure> client(new BearSSL::WiFiClientSecure);
  client->setInsecure();               // ข้ามการตรวจสอบ SSL Certificate
  client->setBufferSizes(1024, 1024);  // ลดการใช้หน่วยความจำ RAM ป้องกันการเชื่อมต่อล้มเหลว

  HTTPClient https;
  https.setTimeout(15000);
#if defined(HTTPC_STRICT_FOLLOW_REDIRECTS)
  https.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
#endif

  String cleanStatus = statusText;
  cleanStatus.trim();
  String url = webAppUrl + "?bpm=" + String(bpm) + "&status=" + urlEncode(cleanStatus);

  Serial.println("Sending data to Google Sheets...");
  if (https.begin(*client, url)) {
    int httpCode = https.GET();
    Serial.print("HTTP Response Code: ");
    Serial.println(httpCode);
    https.end();
    // Google Apps Script จะบันทึกข้อมูลทันทีและตอบกลับเป็นรหัส 200 หรือ 302
    return (httpCode == 200 || httpCode == 302);
  } else {
    Serial.println("HTTPS Connection Failed!");
    return false;
  }
}

void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.println("\n--- System Starting ---");

  // กำหนดขาเชื่อมต่อ I2C: SDA = D2, SCL = D1
  Wire.begin(D2, D1);

  // เริ่มต้นการทำงานจอ LCD
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("Connecting WiFi ");
  lcd.setCursor(0, 1);
  lcd.print("Please wait...  ");

  // เชื่อมต่อ Wi-Fi
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);
  Serial.print("Connecting to WiFi");
  int retryCount = 0;
  while (WiFi.status() != WL_CONNECTED && retryCount < 30) {
    delay(500);
    Serial.print(".");
    retryCount++;
  }

  lcd.clear();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWiFi Connected!");
    Serial.print("IP Address: ");
    Serial.println(WiFi.localIP());
    lcd.setCursor(0, 0);
    lcd.print("WiFi Connected! ");
  } else {
    Serial.println("\nWiFi Failed! Offline mode.");
    lcd.setCursor(0, 0);
    lcd.print("WiFi Failed!    ");
  }
  delay(1000);

  // เริ่มต้นการทำงานเซนเซอร์ MAX30102
  if (!particleSensor.begin(Wire, I2C_SPEED_FAST)) {
    Serial.println("ERROR: MAX30102 not found!");
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("MAX30102 Error! ");
    lcd.setCursor(0, 1);
    lcd.print("Check Wiring    ");
    while (1) {
      delay(100);
    }
  }

  // ตั้งค่าการทำงานของ LED บนเซนเซอร์
  particleSensor.setup();
  particleSensor.setPulseAmplitudeRed(0x1F); // เปิดไฟสีแดงระดับปานกลาง
  particleSensor.setPulseAmplitudeGreen(0);  // ปิดไฟสีเขียว

  delay(1000);
  lcd.clear();
  Serial.println("Ready. Place finger on sensor.");
}

void loop() {
  long irValue = particleSensor.getIR();

  // ตรวจสอบว่ามีการวางนิ้วบนเซนเซอร์หรือไม่ (ค่า IR < 50000 = ไม่มีนิ้ว)
  if (irValue < 50000) {
    if (noFingerTime == 0) {
      noFingerTime = millis();
    }

    // หากยกนิ้วออกเกิน 1.5 วินาที ให้รีเซ็ตกลับสู่หน้าจอเริ่มต้น
    if (millis() - noFingerTime >= 1500) {
      if (currentState != IDLE) {
        currentState = IDLE;
        beatCount = 0;
        lastBeatTime = 0;
        lcd.clear();
        Serial.println("Finger removed. Resetting...");
      }

      if (millis() - lastDisplayTime >= 400) {
        lastDisplayTime = millis();
        lcd.setCursor(0, 0);
        lcd.print("Place Finger on ");
        lcd.setCursor(0, 1);
        lcd.print("Sensor...       ");
      }
    }
    return;
  }

  // พบนิ้ววางบนเซนเซอร์
  noFingerTime = 0;

  switch (currentState) {
    case IDLE:
      currentState = STABILIZING;
      stateStartTime = millis();
      lcd.clear();
      lcd.setCursor(0, 0);
      lcd.print("Finger Detected ");
      lcd.setCursor(0, 1);
      lcd.print("Hold Still...   ");
      Serial.println("Finger detected. Stabilizing...");
      break;

    case STABILIZING:
      if (millis() - stateStartTime >= STABILIZE_TIME) {
        currentState = MEASURING;
        stateStartTime = millis();
        beatCount = 0;
        lastBeatTime = 0;
        lcd.clear();
        Serial.println("Measuring started (60s)...");
      }
      break;

    case MEASURING: {
      unsigned long elapsed = millis() - stateStartTime;

      if (elapsed < MEASURE_TIME) {
        if (checkForBeat(irValue) == true) {
          long delta = millis() - lastBeatTime;
          if (lastBeatTime == 0 || delta > 300) {
            lastBeatTime = millis();
            beatCount++;
          }
        }

        if (millis() - lastDisplayTime >= 1000) {
          lastDisplayTime = millis();
          int remainingSec = (MEASURE_TIME - elapsed + 999) / 1000;

          lcd.setCursor(0, 0);
          lcd.print("Time Left: ");
          if (remainingSec < 10) lcd.print(" ");
          lcd.print(remainingSec);
          lcd.print("s  ");

          lcd.setCursor(0, 1);
          lcd.print("Beats: ");
          lcd.print(beatCount);
          lcd.print("        ");

          Serial.print("Time Left: ");
          Serial.print(remainingSec);
          Serial.print("s | Beats: ");
          Serial.println(beatCount);
        }
      } else {
        currentState = FINISHED;
        int finalBPM = beatCount;

        String standardStatus;
        if (finalBPM < 60) {
          standardStatus = "Low (<60 BPM)   ";
        } else if (finalBPM <= 100) {
          standardStatus = "Normal (60-100) ";
        } else {
          standardStatus = "High (>100 BPM) ";
        }

        lcd.clear();
        lcd.setCursor(0, 0);
        lcd.print("HR: ");
        lcd.print(finalBPM);
        lcd.print(" BPM");
        lcd.setCursor(0, 1);
        lcd.print("Sending Sheet...");

        bool uploaded = sendToGoogleSheet(finalBPM, standardStatus);

        lcd.setCursor(0, 1);
        if (uploaded) {
          lcd.print("Saved to Sheet! ");
        } else {
          lcd.print("Upload Failed!  ");
        }
        delay(1500);

        lcd.setCursor(0, 1);
        lcd.print(standardStatus);

        Serial.println("=== Measurement Complete ===");
        Serial.print("Final BPM: ");
        Serial.println(finalBPM);
        Serial.print("Status: ");
        Serial.println(standardStatus);
      }
      break;
    }

    case FINISHED:
      break;
  }
}