#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <Firebase_ESP_Client.h>
#include <DHT.h>
#include "addons/TokenHelper.h"
#include "addons/RTDBHelper.h"
#include <time.h>

// ====== CONFIG WIFI ======
#define WIFI_SSID "JOEL"
#define WIFI_PASSWORD "carbajal25"

// ====== CONFIG FIREBASE ======
#define API_KEY "AIzaSyCqRzGN4jMrz0rZXwWBDpasvh1zddedStc"
#define DATABASE_URL "https://fieldsmartapp-659ad-default-rtdb.firebaseio.com"

// ====== CONFIG ESP ======
#define RELAY_PIN 5  
#define DHTPIN 2     
#define DHTTYPE DHT11
DHT dht(DHTPIN, DHTTYPE);

FirebaseData fbdo;
FirebaseAuth auth;
FirebaseConfig config;

// ====== VARIABLES ======
bool bomba = false;
bool modoAutomatico = true;
int umbralMin = 40;
int umbralMax = 50;
int tiempoRiego = 10;   
int tiempoEspera = 20;  

unsigned long ultimaAccion = 0;
bool enEspera = false;
int tiempoRestanteEspera = 0;

// ====== FUNCIONES ======
String getFechaHora() {
  time_t now = time(nullptr);
  struct tm timeinfo;
  localtime_r(&now, &timeinfo);

  char buffer[25];
  strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &timeinfo);
  return String(buffer);
}

void setup() {
  Serial.begin(115200);
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, LOW);
  dht.begin();

  // ====== WIFI ======
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Conectando a WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\n✅ Conectado a WiFi");
  Serial.print("📡 IP asignada: ");
  Serial.println(WiFi.localIP());

  // ====== HORA======
  const long gmtOffset_sec = -5 * 3600; 
  configTime(gmtOffset_sec, 0, "pool.ntp.org", "time.nist.gov");
  Serial.println("⏳ Sincronizando hora NTP...");
  delay(2000);

  // ====== FIREBASE ======
  config.api_key = API_KEY;
  config.database_url = DATABASE_URL;
  if (Firebase.signUp(&config, &auth, "", "")) {
    Serial.println("✅ Login anónimo exitoso!");
  } else {
    Serial.printf("❌ Error login: %s\n", config.signer.signupError.message.c_str());
  }
  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);

  // ====== CREAR BASE DE DATOS POR DEFECTO ======
  if (!Firebase.RTDB.getJSON(&fbdo, "/config")) {
    FirebaseJson configInit;
    configInit.set("modoAutomatico", true);
    configInit.set("bombaManual", false);
    configInit.set("umbralMin", 40);
    configInit.set("umbralMax", 50);
    configInit.set("tiempoRiego", 10);
    configInit.set("tiempoEspera", 20);
    Firebase.RTDB.setJSON(&fbdo, "/config", &configInit);
    Serial.println("📦 Configuración inicial creada en Firebase");
  }

  if (!Firebase.RTDB.getJSON(&fbdo, "/sensores")) {
    FirebaseJson sensoresInit;
    sensoresInit.set("humedadAmbiental", 0);
    sensoresInit.set("temperatura", 0);
    sensoresInit.set("humedadSuelo", 0);
    sensoresInit.set("bomba", false);
    sensoresInit.set("modoAutomatico", true);
    sensoresInit.set("enEspera", false);
    sensoresInit.set("tiempoRestanteEspera", 0);
    sensoresInit.set("ultimoRiego", 0);
    sensoresInit.set("ip", WiFi.localIP().toString());
    sensoresInit.set("tiempoUso", 0);
    Firebase.RTDB.setJSON(&fbdo, "/sensores", &sensoresInit);
    Serial.println("📦 Sensores iniciales creados en Firebase");
  }
}

void loop() {
  // ==== Leer sensores ====
  float hA = dht.readHumidity();
  float t = dht.readTemperature();

  // === VALORES MEDIR ===
  int raw = analogRead(A0);
  int seco = 620;    
  int mojado = 420;  

  int hS = map(raw, seco, mojado, 0, 100);
  hS = constrain(hS, 0, 100);


  // ==== Leer configuración desde Firebase ====
  if (Firebase.RTDB.getJSON(&fbdo, "/config")) {
    FirebaseJsonData data;
    if (fbdo.jsonObject().get(data, "modoAutomatico")) modoAutomatico = data.boolValue;
    if (fbdo.jsonObject().get(data, "umbralMin")) umbralMin = data.intValue;
    if (fbdo.jsonObject().get(data, "umbralMax")) umbralMax = data.intValue;
    if (fbdo.jsonObject().get(data, "tiempoRiego")) tiempoRiego = data.intValue;
    if (fbdo.jsonObject().get(data, "tiempoEspera")) tiempoEspera = data.intValue;
  }

  unsigned long ahora = millis();

  // ==== Lógica de riego  ====
  if (modoAutomatico) {
    if (enEspera) {
      int tiempoPasado = (ahora - ultimaAccion) / 1000;
      tiempoRestanteEspera = max(tiempoEspera - tiempoPasado, 0);
      if (tiempoRestanteEspera == 0) {
        enEspera = false;
      }
    }

    if (!enEspera) {
      if (hS < umbralMin && !bomba) {
        bomba = true;
        digitalWrite(RELAY_PIN, HIGH);
        ultimaAccion = ahora;
        Serial.println("💧 Riego automático iniciado");
      }
      if (bomba && (ahora - ultimaAccion >= tiempoRiego * 1000)) {
        bomba = false;
        digitalWrite(RELAY_PIN, LOW);
        enEspera = true;
        ultimaAccion = ahora;
        tiempoRestanteEspera = tiempoEspera;
        Serial.println("💤 Riego automático detenido, en espera");
      }
      if (bomba && hS >= umbralMax) {
        bomba = false;
        digitalWrite(RELAY_PIN, LOW);
        enEspera = false;
        Serial.println("✅ Suelo suficientemente húmedo, bomba apagada");
      }
    }
  } else {
    if (Firebase.RTDB.getBool(&fbdo, "/config/bombaManual")) {
      bool estadoManual = fbdo.boolData();
      bomba = estadoManual;
      digitalWrite(RELAY_PIN, bomba ? HIGH : LOW);
      enEspera = false;
    }
  }

  // ==== Subir datos sensores en un solo JSON ====
  FirebaseJson sensores;
  sensores.set("humedadAmbiental", hA);
  sensores.set("temperatura", t);
  sensores.set("humedadSuelo", hS);
  sensores.set("bomba", bomba);
  sensores.set("modoAutomatico", modoAutomatico);
  sensores.set("ip", WiFi.localIP().toString());
  sensores.set("tiempoUso", millis() / 1000);
  sensores.set("enEspera", enEspera);
  sensores.set("tiempoRestanteEspera", tiempoRestanteEspera);
  sensores.set("ultimoRiego", ahora);

  Firebase.RTDB.setJSON(&fbdo, "/sensores", &sensores);

  // ==== Guardar historial ====
  FirebaseJson historial;
  historial.set("humedadSuelo", hS);
  historial.set("humedadAmbiental", hA);
  historial.set("temperatura", t);
  historial.set("bomba", bomba);
  historial.set("fecha_epoch", time(nullptr));
  historial.set("fecha_texto", getFechaHora());

  Firebase.RTDB.pushJSON(&fbdo, "/historial", &historial);

  // ==== Debug en Serial ====
  Serial.printf("📊 T:%.1f°C | H.Amb:%.1f%% | H.Suelo:%d%% | Bomba:%s | Modo:%s | EnEspera:%s | TiempoRestante:%d | Fecha:%s\n",
                t, hA, hS, bomba ? "ON" : "OFF", modoAutomatico ? "AUTO" : "MANUAL",
                enEspera ? "Sí" : "No", tiempoRestanteEspera, getFechaHora().c_str());

  delay(500);
}