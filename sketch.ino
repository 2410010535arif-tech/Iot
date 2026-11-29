#include <WiFi.h>
#include <PubSubClient.h>
#include <DHT.h>
#include <ESP32Servo.h>

// ====== GANTI NIM ANDA ======
#define NIM "2410010098"

#define PIN_DHT    15
#define PIN_LED    2
#define PIN_BUZZER 4
#define PIN_SERVO  13
#define DHTTYPE    DHT22
#define TEMP_LIMIT 35.0

const char* MQTT_SERVER = "broker.emqx.io";
const int   MQTT_PORT   = 1883;

const char* T_SUHU       = "iot/" NIM "/sensor/suhu";
const char* T_LED_CMD    = "iot/" NIM "/aktuator/led";
const char* T_LED_STATUS = "iot/" NIM "/status/led";
const char* T_PWM_CMD    = "iot/" NIM "/aktuator/pwm";
const char* T_ALARM      = "iot/" NIM "/alarm/suhu";
const char* T_MODE_CMD   = "iot/" NIM "/mode";
const char* T_MODE_ST    = "iot/" NIM "/status/mode";
const char* T_BUZ_CMD    = "iot/" NIM "/aktuator/buzzer";
const char* T_BUZ_ST     = "iot/" NIM "/status/buzzer";
const char* T_SERVO_CMD  = "iot/" NIM "/aktuator/servo";
const char* T_SERVO_ST   = "iot/" NIM "/status/servo";

#if ESP_ARDUINO_VERSION_MAJOR >= 3
  #define LED_SETUP()  ledcAttach(PIN_LED, 5000, 8)
  #define LED_WRITE(v) ledcWrite(PIN_LED, v)
#else
  #define LED_SETUP()  do { ledcSetup(0, 5000, 8); ledcAttachPin(PIN_LED, 0); } while (0)
  #define LED_WRITE(v) ledcWrite(0, v)
#endif

WiFiClient espClient;
PubSubClient client(espClient);
DHT dht(PIN_DHT, DHTTYPE);
Servo servo;

bool  ledOn = false;
int   brightness = 255;
bool  autoMode = false;       // default MANUAL
bool  buzzerOn = false;
int   servoAngle = 0;
bool  alarmActive = false;
float lastTemp = 0;
unsigned long lastPublish = 0;
unsigned long lastToggle = 0;
bool  buzzerLevel = false;

// ---------- helper publish ----------
void pub(const char* topic, const String& v) {
  client.publish(topic, v.c_str());
  Serial.printf("[PUB] %s -> %s\n", topic, v.c_str());
}
void publishAllStatus() {
  pub(T_LED_STATUS, ledOn ? "ON" : "OFF");
  pub(T_MODE_ST, autoMode ? "AUTO" : "MANUAL");
  pub(T_BUZ_ST, buzzerOn ? "ON" : "OFF");
  pub(T_SERVO_ST, String(servoAngle));
}

// ---------- aktuator ----------
void applyLed() { LED_WRITE(ledOn ? brightness : 0); }

void setBuzzer(bool on) {
  buzzerOn = on;
  if (!on) digitalWrite(PIN_BUZZER, LOW);
  pub(T_BUZ_ST, on ? "ON" : "OFF");
}
void setServo(int a) {
  servoAngle = constrain(a, 0, 180);
  servo.write(servoAngle);
  pub(T_SERVO_ST, String(servoAngle));
}

// ---------- logika AUTO ----------
void runAuto(float t) {
  bool hot = t > TEMP_LIMIT;
  if (buzzerOn != hot) setBuzzer(hot);
  int target = hot ? 90 : 0;
  if (servoAngle != target) setServo(target);
}

// ---------- callback MQTT ----------
void callback(char* topic, byte* payload, unsigned int length) {
  String msg;
  for (unsigned int i = 0; i < length; i++) msg += (char)payload[i];
  msg.trim();
  String t = String(topic);
  Serial.printf("[SUB] %s <- %s\n", topic, msg.c_str());

  if (t == T_LED_CMD) {
    if (msg == "ON")       { ledOn = true; if (brightness == 0) brightness = 255; }
    else if (msg == "OFF") { ledOn = false; }
    else return;
    applyLed();
    pub(T_LED_STATUS, ledOn ? "ON" : "OFF");

  } else if (t == T_PWM_CMD) {
    brightness = constrain(msg.toInt(), 0, 255);
    ledOn = (brightness > 0);
    applyLed();
    pub(T_LED_STATUS, ledOn ? "ON" : "OFF");

  } else if (t == T_MODE_CMD) {
    if (msg == "AUTO")        autoMode = true;
    else if (msg == "MANUAL") autoMode = false;
    else return;
    pub(T_MODE_ST, autoMode ? "AUTO" : "MANUAL");
    if (autoMode) runAuto(lastTemp);

  } else if (t == T_BUZ_CMD) {
    if (autoMode) { pub(T_BUZ_ST, buzzerOn ? "ON" : "OFF"); return; } // ditolak saat AUTO
    if (msg == "ON") setBuzzer(true);
    else if (msg == "OFF") setBuzzer(false);

  } else if (t == T_SERVO_CMD) {
    if (autoMode) { pub(T_SERVO_ST, String(servoAngle)); return; }    // ditolak saat AUTO
    setServo(msg.toInt());
  }
}

// ---------- koneksi ----------
void connectWiFi() {
  Serial.print("Connecting WiFi");
  WiFi.begin("Wokwi-GUEST", "", 6);
  while (WiFi.status() != WL_CONNECTED) { delay(250); Serial.print("."); }
  Serial.println(" connected");
}

void reconnectMQTT() {
  while (!client.connected()) {
    String cid = "esp32-" + String(NIM) + "-" + String((uint32_t)esp_random(), HEX);
    Serial.print("Connecting MQTT...");
    if (client.connect(cid.c_str())) {
      Serial.println(" connected");
      client.subscribe(T_LED_CMD);
      client.subscribe(T_PWM_CMD);
      client.subscribe(T_MODE_CMD);
      client.subscribe(T_BUZ_CMD);
      client.subscribe(T_SERVO_CMD);
      publishAllStatus();
    } else {
      Serial.printf(" failed rc=%d, retry 2s\n", client.state());
      delay(2000);
    }
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW);
  LED_SETUP();
  applyLed();
  servo.setPeriodHertz(50);
  servo.attach(PIN_SERVO, 500, 2400);
  servo.write(0);
  dht.begin();
  connectWiFi();
  client.setServer(MQTT_SERVER, MQTT_PORT);
  client.setKeepAlive(60);
  client.setCallback(callback);
}

void loop() {
  if (!client.connected()) reconnectMQTT();
  client.loop();

  // Bunyi buzzer ~1 kHz tanpa tone() agar kompatibel semua versi core
  if (buzzerOn) {
    if (micros() - lastToggle >= 500) {
      lastToggle = micros();
      buzzerLevel = !buzzerLevel;
      digitalWrite(PIN_BUZZER, buzzerLevel);
    }
  }

  if (millis() - lastPublish >= 5000) {
    lastPublish = millis();
    float t = dht.readTemperature();
    if (isnan(t)) { Serial.println("Gagal baca DHT22"); return; }
    lastTemp = t;
    pub(T_SUHU, String(t, 1));

    if (t > TEMP_LIMIT) {
      pub(T_ALARM, "ALARM: suhu " + String(t, 1) + " C > 35 C");
      alarmActive = true;
    } else if (alarmActive) {
      pub(T_ALARM, "NORMAL");
      alarmActive = false;
    }

    if (autoMode) runAuto(t);
  }
}
