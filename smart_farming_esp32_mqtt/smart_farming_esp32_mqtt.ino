/*
 * ============================================================
 * SMART FARMING - Sistem Penyiraman Otomatis
 * Mikrokontroler : ESP32
 * Protokol       : MQTT
 * Versi          : 4.1 (Restored Serial Logs - Relay 3.3V Active LOW)
 * ============================================================
 */
#define ARDUINO_USB_CDC_ON_BOOT 0

#include <WiFi.h>
#include <PubSubClient.h>
#include "soc/rtc_cntl_reg.h"

// ============================================================
//  KONFIGURASI WiFi & MQTT
// ============================================================
#define WIFI_SSID     "Redmi Note 14 Pro 5G"
#define WIFI_PASSWORD "Kembar2023"

#define MQTT_SERVER   "10.229.236.53"
#define MQTT_PORT     1883
#define MQTT_CLIENT   "ESP32-SmartFarm"

#define TOPIC_SENSOR  "smartfarm/sensor"
#define TOPIC_POMPA   "smartfarm/pompa"
#define TOPIC_KONTROL "smartfarm/kontrol"
#define TOPIC_STATUS  "smartfarm/status"

// ============================================================
//  PIN KONFIGURASI
// ============================================================
#define PIN_SOIL_SENSOR   34
#define PIN_RELAY         26
#define PIN_LED_PUMP       2

// ============================================================
//  PARAMETER SISTEM
// ============================================================
#define THRESHOLD_KERING  2000  
#define THRESHOLD_BASAH    800  
#define DURASI_SIRAM      5000  
#define INTERVAL_BACA     5000  
#define INTERVAL_KIRIM   10000  

WiFiClient espClient;
PubSubClient mqttClient(espClient);

int   nilaiSensor      = 0;
float persenKelembapan = 0.0;
bool  pompaMenyala     = false;
bool  sensorOk         = true;
unsigned long lastBaca  = 0;
unsigned long lastKirim = 0;
unsigned long lastSiram = 0;

void setup() {
  // PRIORITAS PERTAMA: Pastikan pompa mati saat baru dinyalakan
  pinMode(PIN_RELAY, OUTPUT);
  digitalWrite(PIN_RELAY, HIGH); // Logika Aktif LOW: HIGH = MATI
  delay(200);

  WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0);

  Serial.begin(115200);
  delay(500);

  Serial.println("===========================================");
  Serial.println("  SMART FARMING - Versi 4.1 (Log Restored)");
  Serial.println("  Relay 3.3V Active LOW");
  Serial.println("===========================================");

  pinMode(PIN_LED_PUMP, OUTPUT);
  digitalWrite(PIN_LED_PUMP, LOW);

  WiFi.setTxPower(WIFI_POWER_8_5dBm);
  
  // Memulai Koneksi WiFi
  connectWiFi();

  mqttClient.setServer(MQTT_SERVER, MQTT_PORT);
  mqttClient.setCallback(callbackMQTT);
  
  // Memulai Koneksi MQTT Broker
  connectMQTT();

  Serial.println("===========================================");
  Serial.println("  Sistem siap dijalankan!");
  Serial.println("===========================================");
}

void loop() {
  if (pompaMenyala) {
    mqttClient.loop();
    if (millis() - lastSiram >= DURASI_SIRAM) {
      matikanPompa("Durasi siram selesai");
    }
    return;
  }

  if (!mqttClient.connected()) {
    connectMQTT();
  }
  mqttClient.loop();

  unsigned long sekarang = millis();

  if (sekarang - lastBaca >= INTERVAL_BACA) {
    lastBaca = sekarang;
    bacaSensor();
    tampilkanStatus();
    if (sensorOk) {
      kontrolPompa();
    }
  }

  if (sekarang - lastKirim >= INTERVAL_KIRIM) {
    lastKirim = sekarang;
    kirimDataMQTT();
  }
}

void bacaSensor() {
  long total = 0;
  for (int i = 0; i < 10; i++) {
    total += analogRead(PIN_SOIL_SENSOR);
    delay(10);
  }
  nilaiSensor = total / 10;

  if (nilaiSensor >= 4090) {
    sensorOk = false;
    nilaiSensor = 2048;
    persenKelembapan = 50.0;
    return;
  }

  sensorOk = true;
  persenKelembapan = map(nilaiSensor, 4095, 0, 0, 100);
  persenKelembapan = constrain(persenKelembapan, 0, 100);
}

void tampilkanStatus() {
  Serial.println("-------------------------------------------");
  if (!sensorOk) {
    Serial.println("STATUS     : ⚠️  SENSOR TIDAK TERPASANG!");
  }
  Serial.printf("Nilai ADC    : %d / 4095\n", nilaiSensor);
  Serial.printf("Kelembapan   : %.1f%%\n", persenKelembapan);
  Serial.printf("Status Pompa : %s\n", pompaMenyala ? "MENYALA" : "MATI");
  Serial.println("-------------------------------------------");
}

void kontrolPompa() {
  if (nilaiSensor > THRESHOLD_KERING && !pompaMenyala) {
    nyalakanPompa("Tanah kering terdeteksi");
  } else if (nilaiSensor < THRESHOLD_BASAH && pompaMenyala) {
    matikanPompa("Tanah sudah cukup basah");
  }
}

void nyalakanPompa(String alasan) {
  WiFi.setTxPower(WIFI_POWER_2dBm);
  delay(100);

  pompaMenyala = true;
  lastSiram    = millis();
  
  digitalWrite(PIN_RELAY, LOW);    // LOW = Pompa NYALA
  digitalWrite(PIN_LED_PUMP, HIGH);
  
  Serial.printf("POMPA ON  - %s\n", alasan.c_str());
  mqttClient.publish(TOPIC_POMPA, "{\"status\":\"ON\"}");
}

void matikanPompa(String alasan) {
  pompaMenyala = false;
  
  digitalWrite(PIN_RELAY, HIGH);   // HIGH = Pompa MATI
  digitalWrite(PIN_LED_PUMP, LOW);
  delay(100);

  WiFi.setTxPower(WIFI_POWER_8_5dBm);
  Serial.printf("POMPA OFF - %s\n", alasan.c_str());
  mqttClient.publish(TOPIC_POMPA, "{\"status\":\"OFF\"}");
}

void kirimDataMQTT() {
  char payload[200];
  snprintf(payload, sizeof(payload),
    "{\"nilai_adc\":%d,\"kelembapan\":%.1f,\"pompa\":%d,\"sensor_ok\":%d}",
    nilaiSensor, persenKelembapan, pompaMenyala ? 1 : 0, sensorOk ? 1 : 0
  );
  
  Serial.print("Publish MQTT: ");
  Serial.println(payload);
  
  if (mqttClient.publish(TOPIC_SENSOR, payload)) {
    Serial.println("-> Berhasil dikirim!");
  } else {
    Serial.println("-> Gagal kirim, cek broker MQTT.");
  }
}

void callbackMQTT(char* topic, byte* message, unsigned int length) {
  String pesan = "";
  for (int i = 0; i < length; i++) {
    pesan += (char)message[i];
  }
  Serial.printf("Pesan masuk [%s]: %s\n", topic, pesan.c_str());
  if (String(topic) == TOPIC_KONTROL) {
    if (pesan == "ON")  nyalakanPompa("Perintah manual");
    if (pesan == "OFF") matikanPompa("Perintah manual");
  }
}

void connectWiFi() {
  Serial.printf("Menghubungkan ke WiFi: %s", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  
  int timeout = 0;
  while (WiFi.status() != WL_CONNECTED && timeout < 30) {
    delay(500);
    Serial.print(".");
    timeout++;
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n[SUCCESS] WiFi Terhubung!");
    Serial.printf("IP Address : %s\n", WiFi.localIP().toString().c_str());
  } else {
    Serial.println("\n[ERROR] Gagal terhubung ke WiFi! Periksa SSID/Password.");
  }
}

void connectMQTT() {
  int percobaan = 0;
  while (!mqttClient.connected() && percobaan < 5) {
    Serial.print("Menghubungkan ke MQTT Broker...");
    if (mqttClient.connect(MQTT_CLIENT, TOPIC_STATUS, 0, true, "offline")) {
      Serial.println(" [SUCCESS] Terhubung!");
      mqttClient.subscribe(TOPIC_KONTROL);
      mqttClient.publish(TOPIC_STATUS, "online", true);
    } else {
      Serial.printf(" [FAILED] (rc=%d), mencoba lagi dalam 5 detik...\n", mqttClient.state());
      percobaan++;
      delay(5000);
    }
  }
}