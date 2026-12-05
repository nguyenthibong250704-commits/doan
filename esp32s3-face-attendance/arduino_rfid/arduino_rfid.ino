/*
  Arduino side of the attendance system (Arduino Uno/Nano + RC522 + ESP32-S3).

  ESP32-S3 -> Arduino : F,<name>,<similarity 0-100>     (face recognised)
  Arduino  -> ESP32-S3: R,OK,<name>,<FACE|RFID|FACE+RFID>,<card UID or empty>   (attendance granted)
                        R,DENY,<reason>                      (refused)

  DUAL_AUTH = true : attendance is granted only if the face AND the RFID card
                     belong to the same person (scanned within WINDOW_MS).
  DUAL_AUTH = false: either a recognised face or a valid card is enough.

  Wiring (Uno):
    RC522  SDA/SS -> D10, SCK -> D13, MOSI -> D11, MISO -> D12, RST -> D9,
           3.3V -> 3V3 (NOT 5V), GND -> GND
    Link   Arduino D2 (RX) <- ESP32-S3 TX pin   (3.3V -> 5V logic is fine)
           Arduino D3 (TX) -> ESP32-S3 RX pin   (use a voltage divider 1k/2k: 5V -> 3.3V)
           common GND between both boards
    LED green D6, LED red D7 (each with 220 ohm), buzzer D8
  Library: "MFRC522" by GithubCommunity (Library Manager).
*/
#include <MFRC522.h>
#include <SPI.h>
#include <SoftwareSerial.h>

// ---------------------------------------------------------------- settings
const bool DUAL_AUTH = true;
const unsigned long WINDOW_MS = 10000;   // time allowed between face and card
const unsigned long COOLDOWN_MS = 10000; // ignore the same person again for a while

// Registered cards. Scan a card once: its UID is printed, copy it here.
// The name must match the name used with the ESP32 'enroll' command.
struct Card {
  const char *uid;
  const char *name;
};
const Card CARDS[] = {  
    {"93EAFB33", "Le_Trung_Hieu"},
};
const int NUM_CARDS = sizeof(CARDS) / sizeof(CARDS[0]);

// -------------------------------------------------------------------- pins
const byte SS_PIN = 10, RST_PIN = 9;
const byte LINK_RX = 2, LINK_TX = 3;
const byte LED_OK = 6, LED_BAD = 7, BUZZER = 8;

MFRC522 rfid(SS_PIN, RST_PIN);
SoftwareSerial esp(LINK_RX, LINK_TX);

String faceName = "";
unsigned long faceAt = 0;
unsigned long lastGrant[NUM_CARDS + 8];
String grantedNames[NUM_CARDS + 8];

void beep(int times, int ms) {
  for (int i = 0; i < times; i++) {
    digitalWrite(BUZZER, HIGH);
    delay(ms);
    digitalWrite(BUZZER, LOW);
    delay(ms);
  }
}

bool recentlyGranted(const String &name) {
  for (int i = 0; i < NUM_CARDS + 8; i++) {
    if (grantedNames[i] == name && millis() - lastGrant[i] < COOLDOWN_MS) return true;
  }
  return false;
}

void rememberGrant(const String &name) {
  int slot = 0;
  for (int i = 0; i < NUM_CARDS + 8; i++) {
    if (grantedNames[i] == name || grantedNames[i] == "") { slot = i; break; }
    if (lastGrant[i] < lastGrant[slot]) slot = i;
  }
  grantedNames[slot] = name;
  lastGrant[slot] = millis();
}

void grant(const String &name, const char *how, const String &uid = "") {
  if (recentlyGranted(name)) return;
  rememberGrant(name);
  Serial.print(F("[DIEM DANH] "));
  Serial.print(name);
  Serial.print(F(" ("));
  Serial.print(how);
  Serial.println(F(")"));
  esp.print(F("R,OK,"));
  esp.print(name);
  esp.print(F(","));
  esp.print(how);
  esp.print(F(","));
  esp.println(uid);
  digitalWrite(LED_OK, HIGH);
  beep(1, 150);
  delay(500);
  digitalWrite(LED_OK, LOW);
}

void deny(const char *reason) {
  Serial.print(F("[TU CHOI] "));
  Serial.println(reason);
  esp.print(F("R,DENY,"));
  esp.println(reason);
  digitalWrite(LED_BAD, HIGH);
  beep(3, 80);
  delay(300);
  digitalWrite(LED_BAD, LOW);
}

// ------------------------------------------------------------ face message
void onFace(const String &name) {
  Serial.print(F("Face: "));
  Serial.println(name);
  if (!DUAL_AUTH) {
    grant(name, "FACE");
    return;
  }
  faceName = name;
  faceAt = millis();
  Serial.println(F("  -> now scan the RFID card"));
}

void handleLine(String line) {
  line.trim();
  if (!line.startsWith("F,")) return;
  int c2 = line.indexOf(',', 2);
  String name = (c2 > 0) ? line.substring(2, c2) : line.substring(2);
  if (name.length() > 0) onFace(name);
}

// ---------------------------------------------------------------- RFID side
String uidToString() {
  String s = "";
  for (byte i = 0; i < rfid.uid.size; i++) {
    if (rfid.uid.uidByte[i] < 0x10) s += "0";
    s += String(rfid.uid.uidByte[i], HEX);
  }
  s.toUpperCase();
  return s;
}

void onCard(const String &uid) {
  const char *cardName = nullptr;
  for (int i = 0; i < NUM_CARDS; i++) {
    if (uid == CARDS[i].uid) { cardName = CARDS[i].name; break; }
  }
  if (!cardName) {
    Serial.print(F("UID khong hop le: "));
    Serial.println(uid);
    deny("UID_KHONG_HOP_LE");
    return;
  }
  Serial.print(F("UID hop le: "));
  Serial.print(uid);
  Serial.print(F(" -> "));
  Serial.println(cardName);

  if (!DUAL_AUTH) {
    grant(cardName, "RFID", uid);
    return;
  }
  if (faceName.length() == 0 || millis() - faceAt > WINDOW_MS) {
    deny("CHUA_NHAN_DIEN_MAT");
    return;
  }
  if (faceName != cardName) {
    deny("MAT_VA_THE_KHONG_KHOP");
    return;
  }
  grant(faceName, "FACE+RFID", uid);
  faceName = "";
}

void setup() {
  Serial.begin(9600);
  esp.begin(9600);
  pinMode(LED_OK, OUTPUT);
  pinMode(LED_BAD, OUTPUT);
  pinMode(BUZZER, OUTPUT);
  SPI.begin();
  rfid.PCD_Init();
  Serial.println(DUAL_AUTH ? F("San sang (mat + the)") : F("San sang (mat hoac the)"));
}

void loop() {
  static String buf = "";
  while (esp.available()) {
    char c = esp.read();
    if (c == '\n') {
      handleLine(buf);
      buf = "";
    } else if (c != '\r' && buf.length() < 80) {
      buf += c;
    }
  }

  if (rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial()) {
    onCard(uidToString());
    rfid.PICC_HaltA();
    rfid.PCD_StopCrypto1();
  }
}
